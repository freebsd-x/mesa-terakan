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

#ifndef TERAKAN_VK_COMMAND_BUFFER_H
#define TERAKAN_VK_COMMAND_BUFFER_H

#include "terakan_command_buffer.h"
#include "terakan_descriptor.h"

#include "util/bitset.h"
#include "vk_command_buffer.h"
#include "vk_command_pool.h"
#include "vk_limits.h"

#ifdef __cplusplus
extern "C" {
#endif

struct terakan_vk_command_pool {
   struct vk_command_pool vk;

   struct terakan_command_pool core;
};

VK_DEFINE_NONDISP_HANDLE_CASTS(terakan_vk_command_pool, vk.base, VkCommandPool,
                               VK_OBJECT_TYPE_COMMAND_POOL)

struct terakan_vk_image_view;

/* `TERAKAN_VK_STATE_MAX_COLOR_ATTACHMENTS` (terakan_vk_state.h includes this file) is not more. */
#define TERAKAN_VK_COMMAND_BUFFER_MAX_COLOR_RESOLVES MESA_VK_MAX_COLOR_ATTACHMENTS

struct terakan_vk_command_buffer {
   struct vk_command_buffer vk;

   /* Needed by `vk.dynamic_graphics_state`. */
   struct vk_vertex_input_state dynamic_vertex_input_;
   struct vk_sample_locations_state dynamic_sample_locations_;

   BITSET_DECLARE(graphics_state_is_dynamic, MESA_VK_DYNAMIC_GRAPHICS_STATE_ENUM_MAX);

   /* What `vkCmdEndRendering` resolves: the multisampled color attachments of the render pass
    * instance that have a resolve attachment, as `vkCmdBeginRendering` was given them.
    */
   struct {
      struct terakan_vk_image_view const * src_views[TERAKAN_VK_COMMAND_BUFFER_MAX_COLOR_RESOLVES];
      struct terakan_vk_image_view const * dst_views[TERAKAN_VK_COMMAND_BUFFER_MAX_COLOR_RESOLVES];
      uint32_t attachments;
      uint32_t sample_zero_attachments;
      VkRect2D area;
      uint32_t layer_count;
      /* Not 0: the layers to resolve are those of these views, not the first `layer_count`. */
      uint32_t view_mask;
      /* NULL if not resolved. */
      struct terakan_vk_image_view const * depth_src_view;
      struct terakan_vk_image_view const * depth_dst_view;
      struct terakan_vk_image_view const * stencil_src_view;
      struct terakan_vk_image_view const * stencil_dst_view;
   } color_resolve_;

   /* Multiview: the render pass instance's views (0 if it has none), and its attachments as
    * `vkCmdBeginRendering` bound them, their first layer being view 0. Each view is drawn by
    * itself, into its own layer: see `terakan_vk_command_buffer_bind_view`.
    */
   struct {
      uint32_t view_mask;
      bool binding_views;
      uint8_t color_attachments;
      struct terakan_bo const * color_bos[TERAKAN_VK_COMMAND_BUFFER_MAX_COLOR_RESOLVES];
      struct terakan_color_descriptor colors[TERAKAN_VK_COMMAND_BUFFER_MAX_COLOR_RESOLVES];
      struct terakan_color_meta_descriptor const *
         color_metas[TERAKAN_VK_COMMAND_BUFFER_MAX_COLOR_RESOLVES];
      struct terakan_bo const * depth_stencil_bo;
      struct terakan_depth_stencil_descriptor depth_stencil;
   } multiview_;

   /* The depth attachment, if it is drawn to apart from its image (see
    * `terakan_vk_image_surface_set::depth_drawn_apart`): what `vkCmdEndRendering` copies back.
    */
   struct {
      struct terakan_vk_image const * image;   /* NULL if it is not. */
      uint8_t level;
      uint16_t first_layer;
      uint16_t layer_count;
   } depth_drawn_apart_;

   struct terakan_command_buffer core;
};

VK_DEFINE_HANDLE_CASTS(terakan_vk_command_buffer, vk.base, VkCommandBuffer,
                       VK_OBJECT_TYPE_COMMAND_BUFFER)

/* In a render pass instance with views: has the attachments be the one layer of each that is the
 * view's, and shaders that read `gl_ViewIndex` be given it, for what is drawn next.
 */
void terakan_vk_command_buffer_bind_view(struct terakan_vk_command_buffer * command_buffer,
                                         unsigned view);

extern struct vk_command_buffer_ops const terakan_vk_command_buffer_ops;

#ifdef __cplusplus
}
#endif

#endif /* TERAKAN_VK_COMMAND_BUFFER_H */
