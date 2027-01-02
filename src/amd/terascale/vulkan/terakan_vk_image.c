/*
 * Copyright © 2026 Vitaliy Triang3l Kuzmin
 *
 * Permission is hereby granted, free of charge, to any person obtaining a
 * copy of this software and associated documentation files (the "Software"),
 * to deal in the Software without restriction, including without limitation
 * the rights to use, copy, modify, merge, publish, distribute, sublicense,
 * and/or sell copies of the Software, and to permit persons to whom the
 * Software is furnished to do so, subject to the following conditions:
 *
 * The above copyright notice and this permission notice (including the next
 * paragraph) shall be included in all copies or substantial portions of the
 * Software.
 *
 * THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
 * IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
 * FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT.  IN NO EVENT SHALL
 * THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
 * LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING
 * FROM, OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS
 * IN THE SOFTWARE.
 */

#include "terakan_vk_image.h"

#include "terakan_device.h"
#include "terakan_physical_device.h"
#include "terakan_vk_device_memory.h"
#include "terakan_vk_entrypoints.h"
#include "terakan_vk_format.h"

#include "gallium/drivers/r600/evergreend.h"
#include "util/bitscan.h"
#include "util/macros.h"
#include "util/u_endian.h"
#include "util/u_math.h"
#include "vk_alloc.h"
#include "vk_enum_to_str.h"
#include "vk_format.h"
#include "vk_log.h"
#include "vk_util.h"
#include "wsi_common.h"

#include <assert.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

struct terakan_screen_rect
terakan_vk_rect_to_screen_rect(VkRect2D rect, struct terakan_screen_rect const clip_rect)
{
   /* Clamp to the right and bottom boundaries of the clip rectangle, and also prevent 32-bit
    * addition overflow for the right and the bottom coordinates of the rectangle.
    */
   rect.offset.x =
      CLAMP(rect.offset.x, -(int32_t)clip_rect.bounds[1][0], (int32_t)clip_rect.bounds[1][0]);
   rect.offset.y =
      CLAMP(rect.offset.y, -(int32_t)clip_rect.bounds[1][1], (int32_t)clip_rect.bounds[1][1]);
   rect.extent.width =
      MIN2(rect.extent.width, (uint32_t)((int32_t)clip_rect.bounds[1][0] - rect.offset.x));
   rect.extent.height =
      MIN2(rect.extent.height, (uint32_t)((int32_t)clip_rect.bounds[1][1] - rect.offset.y));

   int32_t const x1 = rect.offset.x + (int32_t)rect.extent.width;
   int32_t const y1 = rect.offset.y + (int32_t)rect.extent.height;

   /* Clamp to the left and top boundaries of the clip rectangle. */
   int32_t const x0 = MAX2(rect.offset.x, (int32_t)clip_rect.bounds[0][0]);
   int32_t const y0 = MAX2(rect.offset.y, (int32_t)clip_rect.bounds[0][1]);

   if (unlikely(x0 >= x1 || y0 >= y1)) {
      /* Empty or out of bounds (including `x0` or `y0` being the screen size,
       * `TERAKAN_IMAGE_MAX_WIDTH_HEIGHT`, if it's the right or bottom edge of the clip rectangle,
       * which is out of the range of the allowed TL register values), or the clip rectangle is
       * empty.
       */
      return (struct terakan_screen_rect){};
   }

   return (struct terakan_screen_rect){
      .bounds = {{(uint16_t)x0, (uint16_t)y0}, {(uint16_t)x1, (uint16_t)y1}},
   };
}

static struct terakan_image_extent
terakan_vk_image_extent_from_create_info(VkImageCreateInfo const * const image_create_info)
{
   bool const is_3d = image_create_info->imageType == VK_IMAGE_TYPE_3D;
   return (struct terakan_image_extent){
      .width = (uint16_t)image_create_info->extent.width,
      .height = (uint16_t)image_create_info->extent.height,
      .slices =
         (uint16_t)(is_3d ? image_create_info->extent.depth : image_create_info->arrayLayers),
      .levels = (uint8_t)image_create_info->mipLevels,
      .is_3d = is_3d,
      .cube_compatible = image_create_info->imageType == VK_IMAGE_TYPE_2D &&
                         (image_create_info->flags & VK_IMAGE_CREATE_CUBE_COMPATIBLE_BIT),
      .samples_log2 =
         (uint8_t)terakan_vk_sample_count_to_hw_log2(image_create_info->samples, false),
   };
}

/* Returns whether the surfaces were computed successfully.
 *
 * The size exceeding the device address space doesn't cause the computation to fail, because
 * `vkGetDeviceImageMemoryRequirements` doesn't return a result, and the `maintenance4` feature
 * requires that:
 *     "The size memory requirement of a buffer or image is never greater than that of another
 *     buffer or image created with a greater or equal size."
 *
 * On failure, the output is left in an undefined state.
 */
static bool
terakan_vk_image_surface_set_compute(VkImageCreateInfo const * const image_create_info,
                                     struct terakan_physical_device const * const physical_device,
                                     struct terakan_vk_image_surface_set * const surface_set_out)
{
   /* Simplify handling of missing aspects. */
   memset(surface_set_out, 0, sizeof(*surface_set_out));

   surface_set_out->size_bytes_shr8 = 0;
   surface_set_out->alignment_bytes_shr8 = 1;

   VkImageAspectFlags const aspects = vk_format_aspects(image_create_info->format);

   VkImageUsageFlags2KHR const image_usage = vk_image_usage_flags(image_create_info);

   struct wsi_image_create_info const * const wsi_info =
      vk_find_struct_const(image_create_info->pNext, WSI_IMAGE_CREATE_INFO_MESA);

   struct terakan_image_surface_compute_image_info surface_image_info = {
      .extent = terakan_vk_image_extent_from_create_info(image_create_info),

      .is_used_by_db = (image_usage & VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT) != 0,

      .is_used_by_scanout = wsi_info != NULL && wsi_info->scanout,

      /* See `terakan_image_create_srv_descriptor`. */
      .needs_separate_slices =
         (image_create_info->flags & VK_IMAGE_CREATE_BLOCK_TEXEL_VIEW_COMPATIBLE_BIT) != 0 &&
         vk_format_is_compressed(image_create_info->format) && image_create_info->arrayLayers > 1u,
   };

   if (surface_image_info.is_used_by_db &&
       !(~aspects & (VK_IMAGE_ASPECT_DEPTH_BIT | VK_IMAGE_ASPECT_STENCIL_BIT))) {
      surface_image_info.combined_depth_bytes_per_sample_for_db = terascale_format_bytes_per_block
         [terascale_format_info_r89xx[vk_format_to_pipe_format(
                                         vk_format_depth_only(image_create_info->format))]
             .format];
   }

   u_foreach_bit (aspect_bit_index, aspects) {
      VkImageAspectFlagBits const aspect =
         (VkImageAspectFlagBits)((VkImageAspectFlags)1 << aspect_bit_index);
      struct terascale_format_info aspect_format =
         terascale_format_info_r89xx[vk_format_to_pipe_format(
            vk_format_get_aspect_format(image_create_info->format, aspect))];
      if (unlikely(aspect_format.format == TERASCALE_FORMAT_INDEX_INVALID)) {
         return false;
      }
#if UTIL_ARCH_BIG_ENDIAN
      if (terakan_vk_image_is_little_endian(image_usage)) {
         aspect_format.host_endian_swap = TERASCALE_ENDIAN_SWAP_NONE;
      }
#endif

      struct terakan_image_surface * const surface =
         &surface_set_out->aspects[terakan_vk_image_aspect_surface_index(aspects, aspect)];
      /* TODO(Triang3l): For combined depth / stencil and separate depth and stencil usages,
       * possibly use the union of the two usages to determine if the tiling should be optimal
       * for texture fetch, since that must be the same for both aspects.
       */
      struct terakan_image_surface_tiling aspect_tiling;
      uint8_t const aspect_array_mode = terakan_image_surface_tiling_compute(
         image_create_info->tiling == VK_IMAGE_TILING_LINEAR, &surface_image_info,
         image_create_info->imageType == VK_IMAGE_TYPE_1D, aspect_format.format,
         (image_usage & (VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_STORAGE_BIT)) != 0,
         physical_device, &aspect_tiling);
      terakan_image_surface_compute(&surface_image_info, aspect_format, aspect_tiling,
                                    aspect_array_mode, surface_set_out->size_bytes_shr8,
                                    physical_device, surface);
      surface_set_out->size_bytes_shr8 =
         surface->offset_in_memory_bytes_shr8 + surface->size_bytes_shr8;
      surface_set_out->alignment_bytes_shr8 =
         MAX2(surface->alignment_bytes_shr8, surface_set_out->alignment_bytes_shr8);
   }

   if (surface_image_info.combined_depth_bytes_per_sample_for_db != 0u &&
       surface_image_info.extent.levels > 1) {
      struct terakan_image_surface const * const depth =
         &surface_set_out
             ->aspects[terakan_vk_image_aspect_surface_index(aspects, VK_IMAGE_ASPECT_DEPTH_BIT)];
      struct terakan_image_surface const * const stencil =
         &surface_set_out
             ->aspects[terakan_vk_image_aspect_surface_index(aspects, VK_IMAGE_ASPECT_STENCIL_BIT)];
      struct terakan_image_surface * const apart = &surface_set_out->depth_drawn_apart;
      *apart = *depth;
      apart->offset_in_memory_bytes_shr8 =
         ALIGN_POT(surface_set_out->size_bytes_shr8, (uint64_t)depth->alignment_bytes_shr8);
      unsigned const depth_bytes = terascale_format_bytes_per_block[depth->format.format];
      uint32_t const smallest_stencil_pitch =
         ((uint32_t)1 << physical_device->tiling_info.pipe_interleave_bytes_log2) / 8u;
      for (uint8_t level_index = 1; level_index < surface_image_info.extent.levels; ++level_index) {
         struct terakan_image_surface_level const * const stencil_level =
            &stencil->levels[level_index];
         if (depth->levels[level_index].aligned_extent_surfels[0] ==
             stencil_level->aligned_extent_surfels[0]) {
            continue;
         }
         /* The widths and heights of all levels but the first are powers of two here. */
         assert(stencil_level->array_mode == V_028C70_ARRAY_1D_TILED_THIN1);
         assert(stencil_level->aligned_extent_surfels[0] == smallest_stencil_pitch);
         assert(stencil_level->aligned_extent_surfels[1] <=
                stencil->levels[1].aligned_extent_surfels[1]);
         if (surface_set_out->depth_first_drawn_apart_level == 0) {
            surface_set_out->depth_first_drawn_apart_level = level_index;
         }
         struct terakan_image_surface_level * const apart_level = &apart->levels[level_index];
         *apart_level = *stencil_level;
         apart_level->offset_in_memory_bytes_shr8 = apart->offset_in_memory_bytes_shr8;
         apart_level->slice_size_bytes_shr8 = stencil_level->slice_size_bytes_shr8 * depth_bytes;
      }
      /* Space for a level as tall as the second with the smallest pitch of the stencil, even if no
       * level needs it: `maintenance4` requires that "The size memory requirement of a buffer or
       * image is never greater than that of another buffer or image created with a greater or equal
       * size". No level needed here has a larger pitch, as then the depth would have the same one.
       */
      struct terakan_image_surface_level const * const second_level = &stencil->levels[1];
      apart->size_bytes_shr8 =
         ((uint64_t)smallest_stencil_pitch * second_level->aligned_extent_surfels[1] * depth_bytes >>
          8) *
         second_level->aligned_extent_surfels[2];
      surface_set_out->size_bytes_shr8 =
         apart->offset_in_memory_bytes_shr8 + apart->size_bytes_shr8;
   }
   /* TODO(Triang3l): Attachment compression metadata. */

   return true;
}

VKAPI_ATTR void VKAPI_CALL
terakan_vk_GetDeviceImageMemoryRequirements(VkDevice const deviceHandle,
                                            VkDeviceImageMemoryRequirements const * const pInfo,
                                            VkMemoryRequirements2 * const pMemoryRequirements)
{
   struct terakan_device const * const device = terakan_device_from_handle(deviceHandle);
   struct terakan_physical_device const * const physical_device =
      terakan_device_physical_device(device);

   struct terakan_vk_image_surface_set surface_set;
   if (likely(terakan_vk_image_surface_set_compute(pInfo->pCreateInfo, physical_device,
                                                   &surface_set))) {
      pMemoryRequirements->memoryRequirements.size = (VkDeviceSize)surface_set.size_bytes_shr8 << 8;
      pMemoryRequirements->memoryRequirements.alignment =
         (VkDeviceSize)surface_set.alignment_bytes_shr8 << 8;
   } else {
      vk_loge(VK_LOG_OBJS(terakan_device_log_obj(device)),
              "Failed to compute the image surfaces, format %s is not supported possibly",
              vk_Format_to_str(pInfo->pCreateInfo->format));
      pMemoryRequirements->memoryRequirements.size = 1;
      pMemoryRequirements->memoryRequirements.alignment = 1;
   }

   pMemoryRequirements->memoryRequirements.memoryTypeBits =
      ((uint32_t)1 << physical_device->memory_properties.memoryTypeCount) - 1;

   vk_foreach_struct (sType, ext, pMemoryRequirements->pNext) {
      switch (sType) {
      case VK_STRUCTURE_TYPE_MEMORY_DEDICATED_REQUIREMENTS: {
         VkMemoryDedicatedRequirements * const dedicated_requirements =
            (VkMemoryDedicatedRequirements *)ext;
         VkExternalMemoryImageCreateInfo const * const external_memory_info =
            vk_find_struct_const(pInfo->pNext, EXTERNAL_MEMORY_IMAGE_CREATE_INFO);
         dedicated_requirements->requiresDedicatedAllocation =
            external_memory_info != NULL && external_memory_info->handleTypes != 0;
         dedicated_requirements->prefersDedicatedAllocation =
            dedicated_requirements->requiresDedicatedAllocation;
      } break;

      default:
         break;
      }
   }
}

/* Skipping the translation into the surface structure as it has already been done. */
VKAPI_ATTR void VKAPI_CALL
terakan_vk_GetImageMemoryRequirements2(VkDevice const deviceHandle,
                                       VkImageMemoryRequirementsInfo2 const * const pInfo,
                                       VkMemoryRequirements2 * const pMemoryRequirements)
{
   struct terakan_vk_image const * const image = terakan_vk_image_from_handle(pInfo->image);

   /* TODO(Triang3l): For images with tiling overridden by binding a BO with metadata, provide the
    * initial requirements rather than the one for the imported surface.
    *
    * Section 12.8. "Resource Memory Association" of the Vulkan 1.3.281 specification says:
    *
    *     "If the maintenance4 feature is enabled, then the alignment member is identical for all
    *     VkImage objects created with the same combination of values for the flags, imageType,
    *     format, extent, mipLevels, arrayLayers, samples, tiling and usage members in the
    *     VkImageCreateInfo structure passed to vkCreateImage."
    *
    *     "The size member is identical for all VkImage objects created with the same combination of
    *     creation parameters specified in VkImageCreateInfo and its pNext chain."
    */
   pMemoryRequirements->memoryRequirements.size = (VkDeviceSize)image->surface_set.size_bytes_shr8
                                                  << 8;
   pMemoryRequirements->memoryRequirements.alignment =
      (VkDeviceSize)image->surface_set.alignment_bytes_shr8 << 8;

   struct terakan_physical_device const * const physical_device =
      terakan_device_physical_device(terakan_device_from_handle(deviceHandle));
   pMemoryRequirements->memoryRequirements.memoryTypeBits =
      ((uint32_t)1 << physical_device->memory_properties.memoryTypeCount) - 1;

   vk_foreach_struct (sType, ext, pMemoryRequirements->pNext) {
      switch (sType) {
      case VK_STRUCTURE_TYPE_MEMORY_DEDICATED_REQUIREMENTS: {
         VkMemoryDedicatedRequirements * const dedicated_requirements =
            (VkMemoryDedicatedRequirements *)ext;
         dedicated_requirements->requiresDedicatedAllocation = image->vk.external_handle_types != 0;
         dedicated_requirements->prefersDedicatedAllocation =
            dedicated_requirements->requiresDedicatedAllocation;
      } break;

      default:
         break;
      }
   }
}

VKAPI_ATTR void VKAPI_CALL
terakan_vk_GetImageSubresourceLayout(UNUSED VkDevice const device, VkImage const imageHandle,
                                     VkImageSubresource const * pSubresource,
                                     VkSubresourceLayout * const pLayout)
{
   struct terakan_vk_image const * const image = terakan_vk_image_from_handle(imageHandle);

   int const surface_index =
      terakan_vk_image_aspect_surface_index(image->vk.aspects, pSubresource->aspectMask);
   if (unlikely(surface_index < 0)) {
      *pLayout = (VkSubresourceLayout){};
      return;
   }
   struct terakan_image_surface const * const surface = &image->surface_set.aspects[surface_index];
   struct terakan_image_surface_level const * const surface_level =
      &surface->levels[pSubresource->mipLevel];

   VkDeviceSize const slice_size = (VkDeviceSize)surface_level->slice_size_bytes_shr8 << 8;

   pLayout->offset = ((VkDeviceSize)surface_level->offset_in_memory_bytes_shr8 << 8) +
                     slice_size * pSubresource->arrayLayer;

   pLayout->size = slice_size;
   if (image->extent.is_3d) {
      pLayout->size *= u_minify(image->extent.slices, pSubresource->mipLevel);
   }

   pLayout->rowPitch = terascale_format_bytes_per_block[surface->format.format] *
                       (uint32_t)surface_level->aligned_extent_surfels[0];
   if (TERASCALE_FORMATS_EXPAND_3X & BITFIELD64_BIT(surface->format.format)) {
      pLayout->rowPitch /= 3u;
   }

   pLayout->arrayPitch = slice_size;
   pLayout->depthPitch = slice_size;
}

VKAPI_ATTR VkResult VKAPI_CALL
terakan_vk_BindImageMemory2(UNUSED VkDevice const device, uint32_t const bindInfoCount,
                            VkBindImageMemoryInfo const * const pBindInfos)
{
   /* TODO(Triang3l): #MemoryIntegrity. */
   for (uint32_t bind_info_index = 0; bind_info_index < bindInfoCount; ++bind_info_index) {
      VkBindImageMemoryInfo const * const bind_info = &pBindInfos[bind_info_index];
      struct terakan_vk_image * const image = terakan_vk_image_from_handle(bind_info->image);
      image->bo = terakan_vk_device_memory_from_handle(bind_info->memory)->bo;
      image->va_shr8 = (uint32_t)((image->bo->va + bind_info->memoryOffset) >> 8);
   }

   return VK_SUCCESS;
}

VKAPI_ATTR void VKAPI_CALL
terakan_vk_DestroyImage(VkDevice const deviceHandle, VkImage const imageHandle,
                        VkAllocationCallbacks const * const pAllocator)
{
   struct terakan_vk_image * const image = terakan_vk_image_from_handle(imageHandle);
   if (image == NULL) {
      return;
   }

   vk_image_finish(&image->vk);

   vk_free2(&terakan_device_from_handle(deviceHandle)->vk.alloc, pAllocator, image);
}

VKAPI_ATTR VkResult VKAPI_CALL
terakan_vk_CreateImage(VkDevice const deviceHandle, VkImageCreateInfo const * const pCreateInfo,
                       VkAllocationCallbacks const * const pAllocator, VkImage * const pImage)
{
   VkResult result;

   struct terakan_device * const device = terakan_device_from_handle(deviceHandle);
   struct terakan_physical_device * const physical_device = terakan_device_physical_device(device);

   /* #MemoryIntegrity. */
   VkImageStencilUsageCreateInfo const * const stencil_usage_info =
      vk_find_struct_const(pCreateInfo->pNext, IMAGE_STENCIL_USAGE_CREATE_INFO);
   VkImageStencilUsageCreateInfo const image_format_stencil_usage_info = {
      .sType = VK_STRUCTURE_TYPE_IMAGE_STENCIL_USAGE_CREATE_INFO,
      .stencilUsage =
         stencil_usage_info != NULL ? stencil_usage_info->stencilUsage : pCreateInfo->usage,
   };
   VkPhysicalDeviceImageFormatInfo2 const image_format_info = {
      .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_IMAGE_FORMAT_INFO_2,
      .pNext = &image_format_stencil_usage_info,
      .format = pCreateInfo->format,
      .type = pCreateInfo->imageType,
      .tiling = pCreateInfo->tiling,
      .usage = pCreateInfo->usage,
      .flags = pCreateInfo->flags,
   };
   VkImageFormatProperties2 image_format_properties;
   image_format_properties.sType = VK_STRUCTURE_TYPE_IMAGE_FORMAT_PROPERTIES_2;
   image_format_properties.pNext = NULL;
   if (unlikely(
          terakan_vk_GetPhysicalDeviceImageFormatProperties2(
             terakan_physical_device_to_handle(physical_device), &image_format_info,
             &image_format_properties) != VK_SUCCESS ||
          pCreateInfo->extent.width == 0u ||
          pCreateInfo->extent.width >
             image_format_properties.imageFormatProperties.maxExtent.width ||
          pCreateInfo->extent.height == 0u ||
          pCreateInfo->extent.height >
             image_format_properties.imageFormatProperties.maxExtent.height ||
          pCreateInfo->extent.depth == 0u ||
          pCreateInfo->extent.depth >
             image_format_properties.imageFormatProperties.maxExtent.depth ||
          pCreateInfo->mipLevels == 0u ||
          pCreateInfo->mipLevels > image_format_properties.imageFormatProperties.maxMipLevels ||
          pCreateInfo->mipLevels >
             util_last_bit(MAX3(pCreateInfo->extent.width, pCreateInfo->extent.height,
                                pCreateInfo->extent.depth)) ||
          pCreateInfo->arrayLayers == 0u ||
          pCreateInfo->arrayLayers > image_format_properties.imageFormatProperties.maxArrayLayers ||
          !(pCreateInfo->samples & image_format_properties.imageFormatProperties.sampleCounts) ||
          terakan_vk_sample_count_to_hw_log2(pCreateInfo->samples, false) < 0)) {
      return vk_errorf(device, VK_ERROR_VALIDATION_FAILED_EXT,
                       "Image create info is invalid or describes an unsupported image");
   }

   struct terakan_vk_image * const image =
      vk_alloc2(&device->vk.alloc, pAllocator, sizeof(struct terakan_vk_image),
                alignof(struct terakan_vk_image), VK_SYSTEM_ALLOCATION_SCOPE_OBJECT);
   if (image == NULL) {
      return vk_error(device, VK_ERROR_OUT_OF_HOST_MEMORY);
   }

   vk_image_init(&device->vk, &image->vk, pCreateInfo);

   image->extent = terakan_vk_image_extent_from_create_info(pCreateInfo);

   if (unlikely(!terakan_vk_image_surface_set_compute(pCreateInfo, physical_device,
                                                      &image->surface_set))) {
      result =
         vk_errorf(device, VK_ERROR_VALIDATION_FAILED_EXT,
                   "Failed to compute the image surfaces, format %s is not supported possibly",
                   vk_Format_to_str(pCreateInfo->format));
      goto fail_image;
   }

   image->bo = NULL;
   image->va_shr8 = 0;

   *pImage = terakan_vk_image_to_handle(image);
   return VK_SUCCESS;

fail_image:
   vk_image_finish(&image->vk);
   vk_free2(&device->vk.alloc, pAllocator, image);
   return result;
}

void
terakan_vk_image_descriptor_create_info_set_image(
   struct terakan_image_descriptor_create_info * const descriptor_create_info,
   struct terakan_vk_image const * const image)
{
   descriptor_create_info->physical_device =
      container_of(image->vk.base.device->physical, struct terakan_physical_device const, vk);

   descriptor_create_info->image_extent = image->extent;

   descriptor_create_info->image_memory_va_shr8 = image->va_shr8;
}

VKAPI_ATTR void VKAPI_CALL
terakan_vk_DestroyImageView(VkDevice const deviceHandle, VkImageView const imageView,
                            VkAllocationCallbacks const * const pAllocator)
{
   struct terakan_vk_image_view * const image_view = terakan_vk_image_view_from_handle(imageView);
   if (image_view == NULL) {
      return;
   }

   vk_image_view_finish(&image_view->vk);

   vk_free2(&terakan_device_from_handle(deviceHandle)->vk.alloc, pAllocator, image_view);
}

VKAPI_ATTR VkResult VKAPI_CALL
terakan_vk_CreateImageView(VkDevice const deviceHandle,
                           VkImageViewCreateInfo const * const pCreateInfo,
                           VkAllocationCallbacks const * const pAllocator,
                           VkImageView * const pView)
{
   struct terakan_device * const device = terakan_device_from_handle(deviceHandle);

   struct terakan_vk_image_view * const image_view =
      vk_alloc2(&device->vk.alloc, pAllocator, sizeof(struct terakan_vk_image_view),
                alignof(struct terakan_vk_image_view), VK_SYSTEM_ALLOCATION_SCOPE_OBJECT);
   if (image_view == NULL) {
      return vk_error(device, VK_ERROR_OUT_OF_HOST_MEMORY);
   }

   vk_image_view_init(&device->vk, &image_view->vk, pCreateInfo);

   struct terakan_vk_image const * const image = terakan_vk_image_from_handle(pCreateInfo->image);

   image_view->bo = image->bo;

   image_view->srv = (struct terakan_srv_descriptor){};
   image_view->storage_srv = (struct terakan_srv_descriptor){};
   image_view->color = (struct terakan_color_descriptor){};
   image_view->color_meta = (struct terakan_color_meta_descriptor){};
   image_view->depth_stencil = (struct terakan_depth_stencil_descriptor){};

   struct terakan_image_descriptor_create_info descriptor_create_info = {
      .subresource_range = terakan_vk_image_descriptor_subresource_range(
         pCreateInfo->subresourceRange.baseMipLevel, pCreateInfo->subresourceRange.levelCount,
         pCreateInfo->subresourceRange.baseArrayLayer, pCreateInfo->subresourceRange.layerCount),
   };
   terakan_vk_image_descriptor_create_info_set_image(&descriptor_create_info, image);

   /* TODO(Triang3l): Verify sanitization for cubemaps. */
   if (likely(terakan_image_descriptor_subresource_range_sanitize(
          image->extent, &descriptor_create_info.subresource_range,
          pCreateInfo->viewType == VK_IMAGE_VIEW_TYPE_CUBE ||
             pCreateInfo->viewType == VK_IMAGE_VIEW_TYPE_CUBE_ARRAY))) {
      /* Always using array hardware view dimensionalities for non-array Vulkan view types with the
       * array layer zeroed in shaders, because the hardware doesn't support non-array 1D and 2D
       * views for `VkImage`s with multiple slices.
       * Also, with `VK_IMAGE_CREATE_ALIAS_SINGLE_LAYER_DESCRIPTOR_BIT_KHR`, whether the shader
       * binding is arrayed must override whether the view is arrayed, and layer count queries
       * (returning 0 for non-array dimensionalities in the hardware) and access robustness must
       * work as expected by the shader binding type.
       */
      uint32_t srv_dimensionality = V_030000_SQ_TEX_DIM_2D_ARRAY;
      uint32_t color_resource_type = V_028C70_TEXTURE2DARRAY;
      switch (pCreateInfo->viewType) {
      case VK_IMAGE_VIEW_TYPE_1D:
         descriptor_create_info.subresource_range.max_depth_or_layer_count = 1;
         FALLTHROUGH;
      case VK_IMAGE_VIEW_TYPE_1D_ARRAY:
         srv_dimensionality = V_030000_SQ_TEX_DIM_1D_ARRAY;
         color_resource_type = V_028C70_TEXTURE1DARRAY;
         break;
      case VK_IMAGE_VIEW_TYPE_2D:
         descriptor_create_info.subresource_range.max_depth_or_layer_count = 1;
         FALLTHROUGH;
      case VK_IMAGE_VIEW_TYPE_2D_ARRAY:
         srv_dimensionality = image->extent.samples_log2 != 0u ? V_030000_SQ_TEX_DIM_2D_ARRAY_MSAA
                                                               : V_030000_SQ_TEX_DIM_2D_ARRAY;
         color_resource_type = V_028C70_TEXTURE2DARRAY;
         break;
      case VK_IMAGE_VIEW_TYPE_3D:
         descriptor_create_info.subresource_range.base_z_or_array_layer = 0;
         descriptor_create_info.subresource_range.max_depth_or_layer_count =
            u_minify(image->extent.slices, pCreateInfo->subresourceRange.baseMipLevel);
         srv_dimensionality = V_030000_SQ_TEX_DIM_3D;
         color_resource_type = V_028C70_TEXTURE3D;
         break;
      case VK_IMAGE_VIEW_TYPE_CUBE:
         descriptor_create_info.subresource_range.max_depth_or_layer_count = 6;
         FALLTHROUGH;
      case VK_IMAGE_VIEW_TYPE_CUBE_ARRAY:
         srv_dimensionality = V_030000_SQ_TEX_DIM_CUBEMAP;
         color_resource_type = V_028C70_TEXTURE2DARRAY;
         break;
      default:
         assert(!"Unsupported image view type");
      }

      /* TODO(Triang3l): Descriptors for multiple planes. */
      if (util_is_power_of_two_nonzero(image_view->vk.aspects) &&
          likely(!(image_view->vk.aspects & ~image->vk.aspects))) {
         descriptor_create_info.surface =
            &image->surface_set.aspects[terakan_vk_image_aspect_surface_index(
               image->vk.aspects, image_view->vk.aspects)];
         descriptor_create_info.view_format =
            terascale_format_info_r89xx[vk_format_to_pipe_format(image_view->vk.view_format)];
#if UTIL_ARCH_BIG_ENDIAN
         if (terakan_vk_image_is_little_endian(
                terakan_vk_image_usage_of_all_aspects(&image->vk))) {
            descriptor_create_info.view_format.host_endian_swap = TERASCALE_ENDIAN_SWAP_NONE;
         }
#endif

         uint16_t const srv_swizzle =
            (uint16_t)terakan_vk_format_component_swizzle_non_identity_to_hw(
               image_view->vk.swizzle.r) |
            ((uint16_t)terakan_vk_format_component_swizzle_non_identity_to_hw(
                image_view->vk.swizzle.g)
             << 3) |
            ((uint16_t)terakan_vk_format_component_swizzle_non_identity_to_hw(
                image_view->vk.swizzle.b)
             << (3 * 2)) |
            ((uint16_t)terakan_vk_format_component_swizzle_non_identity_to_hw(
                image_view->vk.swizzle.a)
             << (3 * 3));
         terakan_image_create_srv_descriptor(&descriptor_create_info, srv_dimensionality,
                                             srv_swizzle, &image_view->srv);
         if (srv_dimensionality == V_030000_SQ_TEX_DIM_CUBEMAP) {
            terakan_image_create_srv_descriptor(&descriptor_create_info,
                                                V_030000_SQ_TEX_DIM_2D_ARRAY, srv_swizzle,
                                                &image_view->storage_srv);
         } else {
            image_view->storage_srv = image_view->srv;
         }

         terakan_image_create_color_descriptor(&descriptor_create_info, color_resource_type,
                                               &image_view->color, &image_view->color_meta);
      }

      /* According to the `VkFramebufferCreateInfo` and `VkRenderingInfo` reference, the image view
       * `aspectMask` is ignored for depth / stencil attachments, so toggling aspects in the depth /
       * stencil attachment descriptor based purely on the format (`pCreateInfo->format`, rather
       * than `image_view->vk.view_format` which is limited to the view aspects).
       *
       * Additionally, depth / stencil formats are compatible only with themselves according to the
       * "Format Compatibility Classes" section of the Vulkan 1.4.372 specification, so for
       * simplicity (and to avoid #MemoryIntegrity checks for the view format), using the image
       * format directly as the view format for the depth / stencil descriptor.
       *
       * DB also has certain requirements for images beyond those of TC and CB, don't create depth /
       * stencil descriptors for images merely created with a depth / stencil format, but only for
       * non-DB uses.
       */
      if (terakan_vk_image_usage_of_all_aspects(&image->vk) &
          VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT) {
         if (image->vk.aspects & VK_IMAGE_ASPECT_DEPTH_BIT) {
            uint8_t const first_drawn_apart_level =
               image->surface_set.depth_first_drawn_apart_level;
            image_view->depth_is_drawn_apart =
               first_drawn_apart_level != 0 &&
               descriptor_create_info.subresource_range.base_mip_level >= first_drawn_apart_level;
            descriptor_create_info.surface =
               image_view->depth_is_drawn_apart
                  ? &image->surface_set.depth_drawn_apart
                  : &image->surface_set.aspects[terakan_vk_image_aspect_surface_index(
                       image->vk.aspects, VK_IMAGE_ASPECT_DEPTH_BIT)];
            descriptor_create_info.view_format = descriptor_create_info.surface->format;
         } else {
            descriptor_create_info.surface = NULL;
            descriptor_create_info.view_format = (struct terascale_format_info){};
         }
         terakan_image_create_depth_stencil_descriptor(
            &descriptor_create_info,
            image->vk.aspects & VK_IMAGE_ASPECT_STENCIL_BIT
               ? &image->surface_set.aspects[terakan_vk_image_aspect_surface_index(
                    image->vk.aspects, VK_IMAGE_ASPECT_STENCIL_BIT)]
               : NULL,
            &image_view->depth_stencil);
      }
   }

   *pView = terakan_vk_image_view_to_handle(image_view);
   return VK_SUCCESS;
}
