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

#ifndef TERAKAN_IMAGE_H
#define TERAKAN_IMAGE_H

#include "terakan_bo.h"
#include "terakan_descriptor.h"
#include "terakan_physical_device.h"

#include "amd/terascale/common/terascale_format.h"
#include "util/macros.h"
#include "util/u_math.h"

#include <assert.h>
#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* With regard to formats, in Terakan, "surfel" (surface element) means what "element" is in AddrLib
 * terms: a block, or, for 3x-expanded formats (`8_8_8`, `16_16_16`, `32_32_32`), a channel.
 */

#define TERAKAN_IMAGE_MAX_WIDTH_HEIGHT_LOG2 14
#define TERAKAN_IMAGE_MAX_WIDTH_HEIGHT      (1 << TERAKAN_IMAGE_MAX_WIDTH_HEIGHT_LOG2)
/* Maximum depth or array layer count supported by TC. */
#define TERAKAN_IMAGE_MAX_SLICES_LOG2 13
#define TERAKAN_IMAGE_MAX_SLICES      (1 << TERAKAN_IMAGE_MAX_SLICES_LOG2)
/* Maximum depth or array layer count supported by CB and DB.
 * In Terakan, images can use more than this (up to TERAKAN_IMAGE_MAX_SLICES) if they can't
 * potentially be accessed by the application through image views referencing arbitrary Z or array
 * layer ranges that'd require CB or DB access.
 */
#define TERAKAN_IMAGE_MAX_TARGET_SLICES_LOG2 11
#define TERAKAN_IMAGE_MAX_TARGET_SLICES      (1 << TERAKAN_IMAGE_MAX_TARGET_SLICES_LOG2)

struct terakan_image_extent {
   uint16_t width;
   uint16_t height;
   uint16_t slices;

   uint8_t levels;

   /* Whether this is a 3D image, for which the slice count is minified. */
   uint8_t is_3d : 1;

   /* Whether this image is compatible with cube map usage, thus the layer count must be padded to a
    * multiple of 6 for mip level stride calculation purposes (including in 2D array SRVs), because
    * in cube SRVs, the layer count is specified in whole cubes, not in faces, and Vulkan doesn't
    * require that the array layer count of a cube-compatible image is a multiple of 6 (only that
    * it's greater than or equal to 6 - VUID-VkImageCreateInfo-flags-08866).
    *
    * Note that cube-compatible images are limited to `TERAKAN_IMAGE_MAX_SLICES / 6 * 6` slices
    * because of that. The driver must not report more as supported to the application for them.
    */
   uint8_t cube_compatible : 1;

   uint8_t samples_log2 : 2;
};

/* See `cube_compatible` of `terakan_image_extent` for more info about the purpose of this function.
 */
static inline uint16_t
terakan_image_level_stride_array_layers(uint16_t const array_layers, bool const cube_compatible)
{
   uint16_t level_stride_array_layers = array_layers;
   if (cube_compatible) {
      level_stride_array_layers = (uint16_t)6 * (level_stride_array_layers / 6u +
                                                 (uint16_t)(level_stride_array_layers % 6u != 0u));
   }
   return level_stride_array_layers;
}

static inline uint16_t
terakan_image_extent_level_stride_array_layers(struct terakan_image_extent const extent)
{
   assert(!extent.is_3d);
   return terakan_image_level_stride_array_layers(extent.slices, extent.cube_compatible);
}

struct terakan_image_surface_compute_image_info {
   struct terakan_image_extent extent;

   bool is_used_by_db;
   /* Bytes per sample for the depth aspect of a combined depth / stencil image.
    * 0 if not a combined depth / stencil image, or if `is_used_by_db` is false.
    */
   uint8_t combined_depth_bytes_per_sample_for_db;

   bool is_used_by_scanout;

   /* The slices must be stored independently of each other, so that one can be accessed by its own
    * address (banks are rotated between the slices of macro-tiled images).
    */
   bool needs_separate_slices;
};

struct terakan_image_surface_tiling {
   /* ATTRIB register field values (log2, some being exponent-biased). */
   uint8_t attrib_tile_split; /* 0 = 2^6 bytes. */
   uint8_t attrib_bank_width;
   uint8_t attrib_bank_height;
   uint8_t attrib_macro_tile_aspect;

   /* Not including NUM_BANKS, assuming it's the same for all images on the device, because it can't
    * be changed in a useful way on DRM Radeon as of 2.50.0.
    *
    * In most cases, the R800 AddrLib uses the logical bank count, which is the number of banks
    * multiplied by the number of ranks from MC_ARB_RAMCFG. One exception is that under some other
    * conditions, for large micro-tiles and large numbers of logical banks, it can divide NUM_BANKS
    * by 2.
    * However, DRM Radeon 2.50.0 doesn't provide the number of ranks (only the number of banks) to
    * applications, and also it doesn't expose a field for setting NUM_BANKS in BO metadata.
    */

   /* CB non-display tiling = TC non-display tiling || array mode is linear. */
   uint8_t tc_non_display : 1;
   uint8_t depth_sample_order : 1;
};

/* Returns the preferred base level array mode, though it may need to be degraded from 2D to 1D
 * afterwards.
 */
uint8_t terakan_image_surface_tiling_compute(
   bool linear_required, struct terakan_image_surface_compute_image_info const * image_info,
   bool image_is_1d, enum terascale_format_index format, bool texture_fetch_optimal,
   struct terakan_physical_device const * physical_device,
   struct terakan_image_surface_tiling * tiling_out);

/* Even though the hardware accepts 40-bit byte addresses (more precisely, for images, bits [39:8]
 * of addresses), the largest possible image level size is 2^(4 + 14 + 14 + 13) = 2^45 bytes.
 *
 * Because of that, where bits [:8] of offsets and sizes may exceed 32 bits, they're stored as
 * `uint64_t` rather than `uint32_t`.
 *
 * Surface computation doesn't fail in this case, because `vkGetDeviceImageMemoryRequirements`
 * doesn't return a result in Vulkan, and the `maintenance4` feature requires that:
 *     "The size memory requirement of a buffer or image is never greater than that of another
 *     buffer or image created with a greater or equal size."
 */

struct terakan_image_surface_level {
   uint64_t offset_in_memory_bytes_shr8;
   uint32_t slice_size_bytes_shr8;
   /* [2] is depth for 3D, array layers otherwise. May be padded as necessary along any axes.
    * Using 32 bits because 16 isn't enough for power of two rounding of the width of 3x-expanded
    * format mips.
    */
   uint32_t aligned_extent_surfels[3];
   /* 2D is degraded to 1D for small mips. */
   uint8_t array_mode;
};

struct terakan_image_surface {
   uint64_t offset_in_memory_bytes_shr8;
   uint64_t size_bytes_shr8;
   uint32_t alignment_bytes_shr8;

   /* The data format is used for the surfel layout and size. The rest of the format info is stored
    * for the needs of the client API implementation.
    */
   struct terascale_format_info format;

   struct terakan_image_surface_tiling tiling;

   struct terakan_image_surface_level levels[TERAKAN_IMAGE_MAX_WIDTH_HEIGHT_LOG2 + 1];
};

void terakan_image_surface_compute(
   struct terakan_image_surface_compute_image_info const * image_info,
   struct terascale_format_info aspect_format, struct terakan_image_surface_tiling tiling,
   uint8_t base_level_array_mode, uint64_t offset_in_memory_lower_bound_bytes_shr8,
   struct terakan_physical_device const * physical_device,
   struct terakan_image_surface * surface_out);

struct terakan_image_descriptor_subresource_range {
   uint8_t base_mip_level;
   /* Before sanitization, the upper bound of the mip level range can exceed the mip level count, in
    * which case it will be silently clamped by sanitization. This, in particular, allows for
    * simpler handling of `VK_REMAINING_MIP_LEVELS`.
    */
   uint8_t max_level_count;
   uint16_t base_z_or_array_layer;
   /* Before sanitization, the upper bound of the layer range can exceed the mip level layer count,
    * in which case it will be silently clamped by sanitization. This, in particular, allows for
    * simpler handling of `VK_REMAINING_ARRAY_LAYERS`.
    */
   uint16_t max_depth_or_layer_count;
};

/* Normalizes the subresource range, so that the ranges are clamped (including handling
 * `VK_REMAINING_*`, which is treated as `UINT32_MAX` maximum counts, by clamping), and returns
 * whether the subresource range can be passed safely further to descriptor creation functions
 * (including whether the subresource range isn't empty).
 * This includes #MemoryIntegrity sanitization.
 * If false is returned, the subresource range is unchanged.
 */
bool terakan_image_descriptor_subresource_range_sanitize(
   struct terakan_image_extent image_extent,
   struct terakan_image_descriptor_subresource_range * subresource_range, bool is_cube_view);

/* Before creating descriptors, the subresource range in the create info must be sanitized and
 * normalized using `terakan_image_descriptor_subresource_range_sanitize`.
 */
struct terakan_image_descriptor_create_info {
   struct terakan_physical_device const * physical_device;

   struct terakan_image_extent image_extent;

   uint32_t image_memory_va_shr8;

   struct terakan_image_surface const * surface;
   struct terascale_format_info view_format;

   struct terakan_image_descriptor_subresource_range subresource_range;
};

/* Returns whether the descriptor was created successfully (if false, the destination structure is
 * not filled).
 *
 * Behaves as if `VK_IMAGE_CREATE_BLOCK_TEXEL_VIEW_COMPATIBLE_BIT` and
 * `VK_IMAGE_CREATE_2D_VIEW_COMPATIBLE_BIT` are always enabled for all images they're applicable to.
 *
 * 1D views may be implicitly promoted to 2D if necessary (such as for images that can be used as
 * depth / stencil attachments, which must be tiled for DB access, but 1D textures must be linear),
 * so 1D textures must be sampled at V = 0.5 (with unnormalized coordinates, it's the center of the
 * first row, and with normalized, it's also the center of the first row if the image is 1 texel
 * tall).
 *
 * Dimensionality reinterpretation for single-sample images is allowed in many cases, see the
 * implementation for more details. Specifically for transfer implementation purposes, a
 * single-level `2D_ARRAY` SRV descriptor can be created for any single-sample image (for 3D, this
 * is similar to what `VK_IMAGE_CREATE_2D_ARRAY_COMPATIBLE_BIT` allows for color attachments).
 * Also, for transfers, cross-aspect reinterpretation is allowed.
 *
 * Non-array 1D and 2D SRVs may be created only for single-slice images, as the hardware disregards
 * `BASE_ARRAY` and even `TEX_DEPTH` for them.
 *
 * `terakan_image_descriptor_subresource_range_sanitize` must be done before calling.
 */
/* TODO(Triang3l): Decide how to implement `VK_EXT_image_sliced_view_of_3d`. The slice range must be
 * ignored for sampled images, but respected for storage images. Take read-only no-UAV (like in
 * vertex stages) storage image reads into account, as well as size queries, and if mutable
 * descriptor type makes supporting it more complicated.
 */
bool terakan_image_create_srv_descriptor(
   struct terakan_image_descriptor_create_info const * descriptor_create_info,
   uint32_t desired_dimensionality, uint16_t post_format_swizzle,
   struct terakan_srv_descriptor * descriptor_out);

/* Returns the number of Z slices or array layers accessible through the descriptor as color
 * descriptors support fewer layers than SRV descriptors, or 0 if a valid color descriptor can't be
 * created given the provided info (the destination structures are not filled in this case).
 *
 * Size-compatible uncompressed views of compressed images, and 2D and 2D array views of 3D images,
 * are allowed regardless of whether that was requested in the client API. 1D images also can be
 * viewed as 2D.
 *
 * Meta draws like copying can access all `TERAKAN_IMAGE_MAX_SLICES` slices of the image even if its
 * depth or layer count exceeds `TERAKAN_IMAGE_MAX_TARGET_SLICES` by adding the result of this
 * function to `base_z_or_array_layer` of the subresource range, creating a new color descriptor,
 * and performing the draw again for the next subset of slices.
 *
 * For transfer implementation purposes, cross-aspect reinterpretation is allowed.
 *
 * Non-array 1D and 2D UAVs may be created only for the first slice, as the hardware disregards
 * `SLICE_START` for them. For 3D UAVs, the Z range is respected, however, according to testing on
 * Barts, Turks and Devastator.
 *
 * `terakan_image_descriptor_subresource_range_sanitize` must be done before calling.
 */
uint16_t terakan_image_create_color_descriptor(
   struct terakan_image_descriptor_create_info const * descriptor_create_info,
   uint32_t desired_info_resource_type, struct terakan_color_descriptor * descriptor_out,
   struct terakan_color_meta_descriptor * meta_descriptor_out_opt);

/* Returns whether the descriptor was created successfully (if false, the destination structure is
 * not filled).
 *
 * If in `descriptor_create_info_with_depth`, `surface` is not NULL, and `view_format.format` is a
 * valid depth format, the descriptor will contain a depth attachment described by them.
 *
 * If `stencil_surface` is not NULL, the descriptor will contain a stencil attachment.
 *
 * 1D and 3D images can be viewed as 2D arrays.
 *
 * Subresource ranges containing slices beyond `TERAKAN_IMAGE_MAX_TARGET_SLICES` are not supported,
 * it's expected that images compatible with DB access with more slices than can be indexed via
 * `gl_Layer` are not exposed via the client API.
 *
 * `terakan_image_descriptor_subresource_range_sanitize` must be done before calling.
 *
 * This function is not expected to perform any sort of #MemoryIntegrity validation, as for DB it
 * would be relatively complex, while at the same time not as important, because client APIs
 * generally have an explicit concept of DB compatibility and very limited format casting for
 * depth / stencil images.
 */
bool terakan_image_create_depth_stencil_descriptor(
   struct terakan_image_descriptor_create_info const * descriptor_create_info_with_depth,
   struct terakan_image_surface const * stencil_surface,
   struct terakan_depth_stencil_descriptor * descriptor_out);

#ifdef __cplusplus
}
#endif

#endif
