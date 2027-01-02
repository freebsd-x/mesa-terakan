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

#ifndef TERAKAN_VK_IMAGE_H
#define TERAKAN_VK_IMAGE_H

#include "terakan_bo.h"
#include "terakan_descriptor.h"
#include "terakan_image.h"
#include "terakan_screen_rect.h"

#include "util/bitscan.h"
#include "util/macros.h"
#include "util/u_endian.h"
#include "vk_image.h"

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

struct terakan_screen_rect terakan_vk_rect_to_screen_rect(VkRect2D rect,
                                                          struct terakan_screen_rect clip_rect);

/* Returns -1 for an invalid sample count. */
static inline int
terakan_vk_sample_count_to_hw_log2(VkSampleCountFlagBits const sample_count,
                                   bool const allow_16_samples)
{
   int const samples_log2 = ffs((uint32_t)sample_count) - 1;
   /* #MemoryIntegrity: Don't allow too large sample counts because they're used in hardware
    * fixed-function state registers and in addressing in various places on both the GPU and the
    * CPU, and also don't allow non-power-of-two sample counts.
    */
   if (unlikely(samples_log2 < 0 || samples_log2 > (allow_16_samples ? 4 : 3) ||
                sample_count != BITFIELD_BIT(samples_log2))) {
      return -1;
   }
   return samples_log2;
}

struct terakan_vk_image_surface_set {
   uint64_t size_bytes_shr8;
   uint32_t alignment_bytes_shr8;

   /* If the image has a combined depth and stencil format and has DB usage enabled, DB register
    * fields shared between depth and stencil are the same for the two aspects.
    */
   struct terakan_image_surface aspects[3];

   /* With a combined depth and stencil format and DB usage: from which mip level (0 if none) the
    * depth has a smaller pitch than the stencil, while the depth buffer has only one pitch for both
    * (see `terakan_image_alignments_1d_thin`). These levels of the depth are drawn to here instead,
    * with the pitch of the stencil, all at the same place, as only one is drawn to at a time.
    * `vkCmdBeginRendering` copies the level here, and `vkCmdEndRendering` copies it back. Only
    * these elements of `levels` are valid.
    */
   uint8_t depth_first_drawn_apart_level;
   struct terakan_image_surface depth_drawn_apart;
};

struct terakan_vk_image {
   struct vk_image vk;

   struct terakan_image_extent extent;

   struct terakan_vk_image_surface_set surface_set;

   struct terakan_bo const * bo;
   uint32_t va_shr8;
};

VK_DEFINE_NONDISP_HANDLE_CASTS(terakan_vk_image, vk.base, VkImage, VK_OBJECT_TYPE_IMAGE)

/* What the image may be used for through any of its aspects: the stencil aspect may have a usage of
 * its own.
 */
static inline VkImageUsageFlags2KHR
terakan_vk_image_usage_of_all_aspects(struct vk_image const * const image)
{
   return image->usage | image->stencil_usage;
}

#if UTIL_ARCH_BIG_ENDIAN
static inline bool
terakan_vk_image_is_little_endian(VkImageUsageFlags2KHR const usage)
{
   /* DB doesn't support endian swapping, but neither does it support linear images, so the
    * endianness doesn't matter to the host.
    * For other cases of tiled images, however, use the host endianness as it's likely to be
    * expected when exporting the image (presentation in DRI expects it, the Gallium R600 driver
    * also uses the host endianness), and also for correct reinterpretation between array and packed
    * formats.
    */
   return (usage & VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT) != 0;
}
#endif

/* Returns -1 if the view aspect is not a valid single aspect or not present in the image.
 *
 * For single-aspect formats, the only surface always has an index of 0, so in cases like
 * 3x-expanded format transfers, the surface index doesn't have to be obtained explicitly.
 *
 * `view_aspect` is `VkImageAspectFlags` rather than `VkImageAspectFlagBits` so invalid single
 * aspects from the application can be passed without them not being existing enum values.
 */
static inline int
terakan_vk_image_aspect_surface_index(VkImageAspectFlags const image_aspects,
                                      VkImageAspectFlags const surface_aspect)
{
   if (unlikely(!util_is_power_of_two_nonzero(surface_aspect) ||
                !(image_aspects & surface_aspect))) {
      return -1;
   }
   return util_bitcount(image_aspects & (surface_aspect - 1u));
}

/* Should be used instead of filling `terakan_image_descriptor_subresource_range` directly to avoid
 * integer overflow for #MemoryIntegrity, as `terakan_image_descriptor_subresource_range` may have
 * different widths of the fields.
 *
 * `max_level_count` can be `VK_REMAINING_MIP_LEVELS`.
 * `max_depth_or_layer_count` can be `VK_REMAINING_ARRAY_LAYERS`.
 */
static inline struct terakan_image_descriptor_subresource_range
terakan_vk_image_descriptor_subresource_range(uint32_t const base_mip_level,
                                              uint32_t const max_level_count,
                                              uint32_t const base_z_or_array_layer,
                                              uint32_t const max_depth_or_layer_count)
{
   /* `VK_REMAINING_MIP_LEVELS` and `VK_REMAINING_ARRAY_LAYERS` are `UINT32_MAX`, and thus are just
    * handled as maximum values that are never smaller than the actual respective counts in the
    * image.
    *
    * Clamping the bases to the exclusive upper bounds, so out-of-bounds bases fail sanitization.
    */
   return (struct terakan_image_descriptor_subresource_range){
      .base_mip_level =
         (uint8_t)MIN2(base_mip_level, (uint32_t)(TERAKAN_IMAGE_MAX_WIDTH_HEIGHT_LOG2 + 1u)),
      .max_level_count =
         (uint8_t)MIN2(max_level_count, (uint32_t)(TERAKAN_IMAGE_MAX_WIDTH_HEIGHT_LOG2 + 1u)),
      .base_z_or_array_layer =
         (uint16_t)MIN2(base_z_or_array_layer, (uint32_t)TERAKAN_IMAGE_MAX_SLICES),
      .max_depth_or_layer_count =
         (uint16_t)MIN2(max_depth_or_layer_count, (uint32_t)TERAKAN_IMAGE_MAX_SLICES),
   };
}

void terakan_vk_image_descriptor_create_info_set_image(
   struct terakan_image_descriptor_create_info * descriptor_create_info,
   struct terakan_vk_image const * image);

struct terakan_vk_image_view {
   struct vk_image_view vk;

   struct terakan_bo const * bo;

   struct terakan_srv_descriptor srv;
   /* For storage image descriptors: like `srv`, but with cubes as 2D arrays of their faces, as
    * loading without sampling doesn't select the face of a cubemap.
    */
   struct terakan_srv_descriptor storage_srv;

   /* Used for both RTVs and UAVs, so `INFO.RAT` is not specifically defined. */
   struct terakan_color_descriptor color;
   struct terakan_color_meta_descriptor color_meta;

   struct terakan_depth_stencil_descriptor depth_stencil;
   /* The depth in `depth_stencil` is that of `depth_drawn_apart` of the image. */
   bool depth_is_drawn_apart;
};

VK_DEFINE_NONDISP_HANDLE_CASTS(terakan_vk_image_view, vk.base, VkImageView,
                               VK_OBJECT_TYPE_IMAGE_VIEW)

#ifdef __cplusplus
}
#endif

#endif /* TERAKAN_VK_IMAGE_H */
