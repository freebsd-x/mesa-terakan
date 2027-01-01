/*
 * Copyright © 2024 Vitaliy Triang3l Kuzmin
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

#include "terakan_vk_device_memory.h"

#include "terakan_descriptor.h"
#include "terakan_device.h"
#include "terakan_physical_device.h"
#include "terakan_vk_entrypoints.h"
#include "terakan_vk_image.h"

#include "amd/terascale/common/terascale_format.h"
#include "util/bitscan.h"
#include "util/macros.h"
#include "util/u_math.h"
#include "vk_alloc.h"
#include "vk_log.h"
#include "vk_util.h"

#include <assert.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

VKAPI_ATTR VkResult VKAPI_CALL
terakan_vk_GetMemoryFdPropertiesKHR(VkDevice const deviceHandle,
                                    VkExternalMemoryHandleTypeFlagBits const handleType,
                                    int const fd,
                                    VkMemoryFdPropertiesKHR * const pMemoryFdProperties)
{
   struct terakan_device * const device = terakan_device_from_handle(deviceHandle);
   struct terakan_physical_device const * const physical_device =
      terakan_device_physical_device(device);

   if (!(terakan_physical_device_supported_external_memory_types(physical_device) & handleType)) {
      return vk_error(device, VK_ERROR_INVALID_EXTERNAL_HANDLE);
   }

   if (handleType != VK_EXTERNAL_MEMORY_HANDLE_TYPE_DMA_BUF_BIT_EXT) {
      return vk_error(device, VK_ERROR_INVALID_EXTERNAL_HANDLE);
   }

   bool vram_preferred;
   if (!device->platform_fn->bo->get_fd_vram_preference(device, fd, &vram_preferred)) {
      return vk_error(device, VK_ERROR_INVALID_EXTERNAL_HANDLE);
   }

   pMemoryFdProperties->memoryTypeBits =
      ((uint32_t)1 << physical_device->memory_properties.memoryTypeCount) - 1;
   /* The domain can be changed from the initial one in command submissions, so technically any
    * memory type should be fine for importing, but prefer not to move BOs between VRAM and GTT.
    */
   if (physical_device->chip_info.has_dedicated_vram) {
      VkMemoryPropertyFlags const device_local_flag_preferred =
         vram_preferred ? VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT : 0;
      for (uint32_t memory_type_index = 0;
           memory_type_index < physical_device->memory_properties.memoryTypeCount;
           ++memory_type_index) {
         if ((physical_device->memory_properties.memoryTypes[memory_type_index].propertyFlags &
              VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT) != device_local_flag_preferred) {
            pMemoryFdProperties->memoryTypeBits &= ~((uint32_t)1 << memory_type_index);
         }
      }
   }

   return VK_SUCCESS;
}

VKAPI_ATTR VkResult VKAPI_CALL
terakan_vk_GetMemoryFdKHR(VkDevice const deviceHandle,
                          VkMemoryGetFdInfoKHR const * const pGetFdInfo, int * const pFd)
{
   struct terakan_device const * const device = terakan_device_from_handle(deviceHandle);

   struct terakan_bo * const bo = terakan_vk_device_memory_from_handle(pGetFdInfo->memory)->bo;

   int const fd = device->platform_fn->bo->export_fd(
      bo, pGetFdInfo->handleType == VK_EXTERNAL_MEMORY_HANDLE_TYPE_DMA_BUF_BIT_EXT);
   if (fd < 0) {
      return vk_error(device, VK_ERROR_OUT_OF_HOST_MEMORY);
   }

   *pFd = fd;
   return VK_SUCCESS;
}

VKAPI_ATTR VkResult VKAPI_CALL
terakan_vk_FlushMappedMemoryRanges(UNUSED VkDevice const device,
                                   UNUSED uint32_t const memoryRangeCount,
                                   UNUSED VkMappedMemoryRange const * const pMemoryRanges)
{
   /* All host-visible memory types are host-coherent currently. */
   return VK_SUCCESS;
}

VKAPI_ATTR VkResult VKAPI_CALL
terakan_vk_InvalidateMappedMemoryRanges(UNUSED VkDevice const device,
                                        UNUSED uint32_t const memoryRangeCount,
                                        UNUSED VkMappedMemoryRange const * const pMemoryRanges)
{
   /* All host-visible memory types are host-coherent currently. */
   return VK_SUCCESS;
}

VKAPI_ATTR VkResult VKAPI_CALL
terakan_vk_UnmapMemory2KHR(UNUSED VkDevice const device,
                           VkMemoryUnmapInfoKHR const * const pMemoryUnmapInfo)
{
   struct terakan_vk_device_memory * const device_memory =
      terakan_vk_device_memory_from_handle(pMemoryUnmapInfo->memory);

   terakan_bo_unmap(device_memory->bo);

   return VK_SUCCESS;
}

VKAPI_ATTR VkResult VKAPI_CALL
terakan_vk_MapMemory2KHR(VkDevice const deviceHandle,
                         VkMemoryMapInfoKHR const * const pMemoryMapInfo, void ** const ppData)
{
   struct terakan_vk_device_memory * const device_memory =
      terakan_vk_device_memory_from_handle(pMemoryMapInfo->memory);

   void * const mapping = terakan_bo_map(device_memory->bo);
   if (mapping == NULL) {
      return vk_error(terakan_device_from_handle(deviceHandle), VK_ERROR_MEMORY_MAP_FAILED);
   }

   *ppData = (char *)mapping + pMemoryMapInfo->offset;
   return VK_SUCCESS;
}

VKAPI_ATTR void VKAPI_CALL
terakan_vk_GetDeviceMemoryCommitment(UNUSED VkDevice const device,
                                     UNUSED VkDeviceMemory const memory,
                                     VkDeviceSize * const pCommittedMemoryInBytes)
{
   /* Only for lazily allocated memory, and no such memory type is offered. */
   *pCommittedMemoryInBytes = 0;
}

VKAPI_ATTR void VKAPI_CALL
terakan_vk_FreeMemory(VkDevice const deviceHandle, VkDeviceMemory const deviceMemory,
                      VkAllocationCallbacks const * const pAllocator)
{
   struct terakan_vk_device_memory * const device_memory =
      terakan_vk_device_memory_from_handle(deviceMemory);
   if (device_memory == NULL) {
      return;
   }

   terakan_bo_free(device_memory->bo, pAllocator);

   vk_object_free(&terakan_device_from_handle(deviceHandle)->vk, pAllocator, device_memory);
}

VKAPI_ATTR VkResult VKAPI_CALL
terakan_vk_AllocateMemory(VkDevice const deviceHandle,
                          VkMemoryAllocateInfo const * const pAllocateInfo,
                          VkAllocationCallbacks const * pAllocator, VkDeviceMemory * const pMemory)
{
   VkResult result;

   struct terakan_device * const device = terakan_device_from_handle(deviceHandle);

   struct terakan_vk_device_memory * const device_memory = vk_device_memory_create(
      &device->vk, pAllocateInfo, pAllocator, sizeof(struct terakan_vk_device_memory));
   if (device_memory == NULL) {
      return vk_error(device, VK_ERROR_OUT_OF_HOST_MEMORY);
   }

   struct terakan_physical_device const * const physical_device =
      terakan_device_physical_device(device);

   /* Storage and uniform buffers in Vulkan require only the offset to be aligned, not the range,
    * but the entire range must be visible to the shader anyway. For the purpose of bounds checking,
    * the ranges are rounded up to their respective access size alignments in
    * `VkPhysicalDeviceRobustness2PropertiesEXT`, so make sure the BO is never smaller than the size
    * rounded up, and the validation in the kernel driver doesn't consider the binding out of
    * bounds.
    */
   VkDeviceSize bo_size =
      ALIGN_POT(device_memory->vk.size, (VkDeviceSize)TERAKAN_KCACHE_HW_LINE_BYTES);

   VkMemoryPropertyFlags const memory_property_flags =
      physical_device->memory_properties.memoryTypes[device_memory->vk.memory_type_index]
         .propertyFlags;

   /* Implementations must validate external handle usage requirements. */
   VkExternalMemoryHandleTypeFlags const import_handle_type = device_memory->vk.import_handle_type;
   if (import_handle_type) {
      if (!(terakan_physical_device_supported_external_memory_types(physical_device) &
            import_handle_type)) {
         result = vk_error(device, VK_ERROR_INVALID_EXTERNAL_HANDLE);
         goto fail_device_memory;
      }

      switch (device_memory->vk.import_handle_type) {
      case VK_EXTERNAL_MEMORY_HANDLE_TYPE_OPAQUE_FD_BIT:
      case VK_EXTERNAL_MEMORY_HANDLE_TYPE_DMA_BUF_BIT_EXT: {
         VkImportMemoryFdInfoKHR const * const import_fd_info =
            vk_find_struct_const(pAllocateInfo->pNext, IMPORT_MEMORY_FD_INFO_KHR);
         if (import_fd_info == NULL) {
            result = vk_error(device, VK_ERROR_INVALID_EXTERNAL_HANDLE);
            goto fail_device_memory;
         }
         result = device->platform_fn->bo->import_fd(
            device, import_fd_info->fd, bo_size,
            (memory_property_flags & VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT) != 0, pAllocator,
            TERAKAN_DEVICE_ALLOCATION_SCOPE_OBJECT, &device_memory->bo);
         if (result != VK_SUCCESS) {
            result = vk_error(device, result);
            goto fail_device_memory;
         }
      } break;

      default:
         assert(!"Unsupported handle type exposed by "
                 "terakan_physical_device_supported_external_memory_types");
         result = vk_error(device, VK_ERROR_INVALID_EXTERNAL_HANDLE);
         goto fail_device_memory;
      }
   } else {
      terakan_result_common const bo_allocate_result =
         device->platform_fn->bo->allocate_device_memory(
            device, bo_size, physical_device->buffer_image_bo_alignment, memory_property_flags,
            device_memory->vk.export_handle_types, pAllocator,
            TERAKAN_DEVICE_ALLOCATION_SCOPE_OBJECT, &device_memory->bo);
      if (bo_allocate_result != TERAKAN_RESULT_COMMON_SUCCESS) {
         result = vk_error(device, terakan_vk_result_from_core(bo_allocate_result));
         goto fail_device_memory;
      }

      VkMemoryDedicatedAllocateInfo const * const dedicated_info =
         vk_find_struct_const(pAllocateInfo->pNext, MEMORY_DEDICATED_ALLOCATE_INFO);
      if (dedicated_info != NULL) {
         struct terakan_vk_image const * const dedicated_image =
            terakan_vk_image_from_handle(dedicated_info->image);
         if (dedicated_image != NULL) {
            struct terakan_image_surface const * const dedicated_image_main_aspect =
               &dedicated_image->surface_set.aspects[0];
            struct terakan_bo_tiling bo_tiling = {
               .pitch_bytes =
                  terascale_format_bytes_per_block[dedicated_image_main_aspect->format.format] *
                  (uint32_t)dedicated_image_main_aspect->levels[0].aligned_extent_surfels[0],
               .array_mode = dedicated_image_main_aspect->levels[0].array_mode,
               /* If the image is stencil-only, pass the stencil tile split as both main aspect tile
                * split and stencil tile split so it doesn't matter which field the receiving end
                * will take it from.
                */
               .attrib_tile_split = dedicated_image_main_aspect->tiling.attrib_tile_split,
               .attrib_stencil_tile_split =
                  dedicated_image->vk.aspects & VK_IMAGE_ASPECT_STENCIL_BIT
                     ? dedicated_image->surface_set
                          .aspects[terakan_vk_image_aspect_surface_index(
                             dedicated_image->vk.aspects, VK_IMAGE_ASPECT_STENCIL_BIT)]
                          .tiling.attrib_tile_split
                     : 0,
               .attrib_bank_width = dedicated_image_main_aspect->tiling.attrib_bank_width,
               .attrib_bank_height = dedicated_image_main_aspect->tiling.attrib_bank_height,
               .attrib_macro_tile_aspect =
                  dedicated_image_main_aspect->tiling.attrib_macro_tile_aspect,
            };
            if (TERASCALE_FORMATS_EXPAND_3X &
                BITFIELD64_BIT(dedicated_image_main_aspect->format.format)) {
               bo_tiling.pitch_bytes /= 3u;
            }
            if (!device->platform_fn->bo->set_tiling(device_memory->bo, &bo_tiling)) {
               result = vk_error(device, VK_ERROR_UNKNOWN);
               goto fail_bo;
            }
         }
      }
   }

   *pMemory = terakan_vk_device_memory_to_handle(device_memory);
   return VK_SUCCESS;

fail_bo:
   terakan_bo_free(device_memory->bo, pAllocator);
fail_device_memory:
   vk_device_memory_destroy(&device->vk, pAllocator, &device_memory->vk);
   return result;
}
