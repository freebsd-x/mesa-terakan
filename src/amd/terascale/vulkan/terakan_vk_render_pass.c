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

#include "terakan_descriptor.h"
#include "meta/terakan_meta.h"
#include "terakan_vk_command_buffer.h"
#include "terakan_vk_entrypoints.h"
#include "terakan_vk_image.h"
#include "terakan_vk_state.h"

#include "util/bitscan.h"
#include "util/macros.h"
#include "util/u_math.h"

#include <assert.h>
#include <stddef.h>
#include <stdint.h>
#include <strings.h>

void
terakan_vk_command_buffer_bind_view(struct terakan_vk_command_buffer * const command_buffer,
                                    unsigned const view)
{
   struct terakan_gfx_command_writer * const command_writer =
      command_buffer->core.command_writer.gfx;
   struct terakan_app_config_draw * const config = &command_writer->app_config_draw;

   u_foreach_bit (color_attachment_index, command_buffer->multiview_.color_attachments) {
      struct terakan_color_descriptor color =
         command_buffer->multiview_.colors[color_attachment_index];
      uint32_t const slice = G_028C6C_SLICE_START(color.view) + view;
      color.view = (color.view & C_028C6C_SLICE_START & C_028C6C_SLICE_MAX) |
                   S_028C6C_SLICE_START(slice) | S_028C6C_SLICE_MAX(slice);
      terakan_app_config_draw_set_cb_color_rtv(
         config, color_attachment_index,
         command_buffer->multiview_.color_bos[color_attachment_index], &color,
         command_buffer->multiview_.color_metas[color_attachment_index]);
   }

   if (command_buffer->multiview_.depth_stencil_bo != NULL) {
      struct terakan_depth_stencil_descriptor depth_stencil =
         command_buffer->multiview_.depth_stencil;
      uint32_t const slice = G_028008_SLICE_START(depth_stencil.view) + view;
      depth_stencil.view = (depth_stencil.view & C_028008_SLICE_START & C_028008_SLICE_MAX) |
                           S_028008_SLICE_START(slice) | S_028008_SLICE_MAX(slice);
      terakan_app_config_draw_set_db_depth_stencil_buffer(
         config, command_buffer->multiview_.depth_stencil_bo, &depth_stencil);
   }

   terakan_resinfo_constants_set_view_index(&command_writer->resinfo_constants_state, view);
}

VKAPI_ATTR void VKAPI_CALL
terakan_vk_CmdBeginRendering(VkCommandBuffer const commandBuffer,
                             VkRenderingInfo const * const pRenderingInfo)
{
   struct terakan_vk_command_buffer * const vk_command_buffer =
      terakan_vk_command_buffer_from_handle(commandBuffer);
   struct terakan_gfx_command_writer * const command_writer =
      vk_command_buffer->core.command_writer.gfx;
   struct terakan_app_config_draw * const config = &command_writer->app_config_draw;

   /* With views, what is drawn goes to the layer of each view of the mask in turn, and the layer
    * count given is not used ("layerCount" is 0 then): the layers needed are those up to the
    * last view.
    */
   uint32_t view_mask = pRenderingInfo->viewMask;
   vk_command_buffer->multiview_.view_mask = 0;
   vk_command_buffer->multiview_.binding_views = false;
   vk_command_buffer->multiview_.color_attachments = 0;
   vk_command_buffer->multiview_.depth_stencil_bo = NULL;
   vk_command_buffer->depth_drawn_apart_.image = NULL;

   VkSampleCountFlagBits db_eqaa_ps_iter_least_fragments_r9xx = VK_SAMPLE_COUNT_16_BIT;

   /* #MemoryIntegrity: Validating the attachments and clamping the render area and the layer count
    * to prevent out of bounds access and indeterminate state, including in meta operations, in case
    * of invalid usage. Sample count validation is expected to be done by `terakan_app_config_draw`
    * since it depends on the rasterization sample count.
    */
   uint16_t render_area_upper_bound[2] = {TERAKAN_IMAGE_MAX_WIDTH_HEIGHT,
                                          TERAKAN_IMAGE_MAX_WIDTH_HEIGHT};
   uint32_t layer_count_minus_1 =
      CLAMP(view_mask != 0 ? util_last_bit(view_mask) : pRenderingInfo->layerCount, (uint32_t)1,
            (uint32_t)TERAKAN_IMAGE_MAX_TARGET_SLICES) -
      1;

   uint8_t color_attachments_bound = 0b0;
   uint32_t const color_attachment_count =
      MIN2(pRenderingInfo->colorAttachmentCount, TERAKAN_VK_STATE_MAX_COLOR_ATTACHMENTS);
   for (uint32_t color_attachment_index = 0; color_attachment_index < color_attachment_count;
        ++color_attachment_index) {
      struct terakan_vk_image_view const * const color_attachment_view =
         terakan_vk_image_view_from_handle(
            pRenderingInfo->pColorAttachments[color_attachment_index].imageView);
      if (color_attachment_view == NULL) {
         continue;
      }

      db_eqaa_ps_iter_least_fragments_r9xx =
         MIN2(db_eqaa_ps_iter_least_fragments_r9xx, color_attachment_view->vk.image->samples);

      if (!terakan_color_descriptor_is_bound(color_attachment_view->bo,
                                             &color_attachment_view->color)) {
         continue;
      }

      render_area_upper_bound[0] = MIN2(render_area_upper_bound[0],
                                        G_028C78_WIDTH_MAX(color_attachment_view->color.dim) + 1u);
      render_area_upper_bound[1] = MIN2(render_area_upper_bound[1],
                                        G_028C78_HEIGHT_MAX(color_attachment_view->color.dim) + 1u);
      layer_count_minus_1 =
         MIN2(layer_count_minus_1, G_028C6C_SLICE_MAX(color_attachment_view->color.view) -
                                      G_028C6C_SLICE_START(color_attachment_view->color.view));

      color_attachments_bound |= BITFIELD_BIT(color_attachment_index);
   }

   if (terakan_gfx_command_writer_physical_device(command_writer)->chip_info.is_r9xx) {
      terakan_app_config_draw_set_db_eqaa_ps_iter_least_fragments_log2_r9xx(
         config, util_logbase2((uint32_t)db_eqaa_ps_iter_least_fragments_r9xx));
   }

   uint32_t clear_attachment_count = 0;
   VkClearAttachment clear_attachments[TERAKAN_VK_STATE_MAX_COLOR_ATTACHMENTS + 1];

   struct terakan_vk_image_view const * const depth_attachment_view =
      pRenderingInfo->pDepthAttachment != NULL
         ? terakan_vk_image_view_from_handle(pRenderingInfo->pDepthAttachment->imageView)
         : NULL;
   struct terakan_vk_image_view const * const stencil_attachment_view =
      pRenderingInfo->pStencilAttachment != NULL
         ? terakan_vk_image_view_from_handle(pRenderingInfo->pStencilAttachment->imageView)
         : NULL;
   /* VUID-VkRenderingInfo-pDepthAttachment-06085: "If neither pDepthAttachment or
    * pStencilAttachment are NULL and the imageView member of either structure is not
    * VK_NULL_HANDLE, the imageView member of each structure must be the same"
    */
   struct terakan_vk_image_view const * const depth_stencil_attachment_view =
      depth_attachment_view != NULL ? depth_attachment_view : stencil_attachment_view;
   if (depth_stencil_attachment_view != NULL) {
      struct terakan_depth_stencil_descriptor depth_stencil_attachment_descriptor =
         depth_stencil_attachment_view->depth_stencil;
      if (depth_attachment_view == NULL) {
         depth_stencil_attachment_descriptor.z_info &= C_028040_FORMAT;
      }
      if (stencil_attachment_view == NULL) {
         depth_stencil_attachment_descriptor.stencil_info &= C_028044_FORMAT;
      }
      bool depth_bound, stencil_bound;
      terakan_depth_stencil_descriptor_is_bound(depth_stencil_attachment_view->bo,
                                                &depth_stencil_attachment_descriptor, &depth_bound,
                                                &stencil_bound);
      if (depth_bound || stencil_bound) {
         /* The extent of a view is that of its mip level already. */
         uint32_t const depth_stencil_attachment_width =
            depth_stencil_attachment_view->vk.extent.width;
         uint32_t const depth_stencil_attachment_height =
            depth_stencil_attachment_view->vk.extent.height;
         render_area_upper_bound[0] =
            MIN2(render_area_upper_bound[0], depth_stencil_attachment_width);
         render_area_upper_bound[1] =
            MIN2(render_area_upper_bound[1], depth_stencil_attachment_height);

         uint32_t const depth_stencil_layer_start =
            G_028008_SLICE_START(depth_stencil_attachment_descriptor.view);
         layer_count_minus_1 =
            MIN2(layer_count_minus_1, G_028008_SLICE_MAX(depth_stencil_attachment_descriptor.view) -
                                         depth_stencil_layer_start);
         depth_stencil_attachment_descriptor.view =
            (depth_stencil_attachment_descriptor.view & C_028008_SLICE_MAX) |
            S_028008_SLICE_MAX(depth_stencil_layer_start + layer_count_minus_1);

         if (depth_bound && depth_stencil_attachment_view->depth_is_drawn_apart) {
            struct terakan_vk_image const * const image =
               container_of(depth_stencil_attachment_view->vk.image, struct terakan_vk_image, vk);
            uint8_t const level = (uint8_t)depth_stencil_attachment_view->vk.base_mip_level;
            vk_command_buffer->depth_drawn_apart_.image = image;
            vk_command_buffer->depth_drawn_apart_.level = level;
            vk_command_buffer->depth_drawn_apart_.first_layer = (uint16_t)depth_stencil_layer_start;
            vk_command_buffer->depth_drawn_apart_.layer_count = (uint16_t)(layer_count_minus_1 + 1);
            terakan_app_config_draw_set_db_depth_stencil_buffer(config, NULL, NULL);
            terakan_meta_copy_depth_drawn_apart(command_writer, image, level,
                                                (uint16_t)depth_stencil_layer_start,
                                                (uint16_t)(layer_count_minus_1 + 1), false);
         }

         terakan_app_config_draw_set_db_depth_stencil_buffer(
            config, depth_stencil_attachment_view->bo, &depth_stencil_attachment_descriptor);
         vk_command_buffer->multiview_.depth_stencil_bo = depth_stencil_attachment_view->bo;
         vk_command_buffer->multiview_.depth_stencil = depth_stencil_attachment_descriptor;

         VkClearAttachment depth_stencil_attachment_clear = {};
         if (depth_bound &&
             pRenderingInfo->pDepthAttachment->loadOp == VK_ATTACHMENT_LOAD_OP_CLEAR) {
            depth_stencil_attachment_clear.aspectMask |= VK_IMAGE_ASPECT_DEPTH_BIT;
            depth_stencil_attachment_clear.clearValue.depthStencil.depth =
               pRenderingInfo->pDepthAttachment->clearValue.depthStencil.depth;
         }
         if (stencil_bound &&
             pRenderingInfo->pStencilAttachment->loadOp == VK_ATTACHMENT_LOAD_OP_CLEAR) {
            depth_stencil_attachment_clear.aspectMask |= VK_IMAGE_ASPECT_STENCIL_BIT;
            depth_stencil_attachment_clear.clearValue.depthStencil.stencil =
               pRenderingInfo->pStencilAttachment->clearValue.depthStencil.stencil;
         }
         if (depth_stencil_attachment_clear.aspectMask) {
            assert(clear_attachment_count < ARRAY_SIZE(clear_attachments));
            clear_attachments[clear_attachment_count++] = depth_stencil_attachment_clear;
         }
      } else {
         terakan_app_config_draw_set_db_depth_stencil_buffer(config, NULL, NULL);
      }
   } else {
      terakan_app_config_draw_set_db_depth_stencil_buffer(config, NULL, NULL);
   }

   u_foreach_bit (color_attachment_index, color_attachments_bound) {
      VkRenderingAttachmentInfo const * const color_attachment =
         &pRenderingInfo->pColorAttachments[color_attachment_index];
      struct terakan_vk_image_view const * const color_attachment_view =
         terakan_vk_image_view_from_handle(color_attachment->imageView);

      struct terakan_color_descriptor color_attachment_descriptor = color_attachment_view->color;
      color_attachment_descriptor.view =
         (color_attachment_descriptor.view & C_028C6C_SLICE_MAX) |
         S_028C6C_SLICE_MAX(G_028C6C_SLICE_START(color_attachment_descriptor.view) +
                            layer_count_minus_1);
      color_attachment_descriptor.info &= C_028C70_RAT;
      terakan_app_config_draw_set_cb_color_rtv(
         config, color_attachment_index, color_attachment_view->bo, &color_attachment_descriptor,
         &color_attachment_view->color_meta);
      vk_command_buffer->multiview_.color_bos[color_attachment_index] = color_attachment_view->bo;
      vk_command_buffer->multiview_.colors[color_attachment_index] = color_attachment_descriptor;
      vk_command_buffer->multiview_.color_metas[color_attachment_index] =
         &color_attachment_view->color_meta;

      if (color_attachment->loadOp == VK_ATTACHMENT_LOAD_OP_CLEAR) {
         assert(clear_attachment_count < ARRAY_SIZE(clear_attachments));
         VkClearAttachment * const color_attachment_clear =
            &clear_attachments[clear_attachment_count++];
         color_attachment_clear->aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
         color_attachment_clear->colorAttachment = color_attachment_index;
         color_attachment_clear->clearValue = color_attachment->clearValue;
      }
   }

   u_foreach_bit (color_attachment_index,
                  color_attachments_bound ^ BITFIELD_MASK(TERAKAN_VK_STATE_MAX_COLOR_ATTACHMENTS)) {
      terakan_app_config_draw_set_cb_color_rtv(config, color_attachment_index, NULL, NULL, NULL);
   }

   if (view_mask != 0) {
      /* #MemoryIntegrity: only the views that all the attachments have a layer for; the first
       * layer if that leaves none.
       */
      view_mask &= BITFIELD_MASK(layer_count_minus_1 + 1);
      if (unlikely(view_mask == 0)) {
         view_mask = 0b1;
      }
      vk_command_buffer->multiview_.view_mask = view_mask;
      vk_command_buffer->multiview_.color_attachments = color_attachments_bound;
      /* For what is done before the first draw (the views are bound for each draw again). */
      terakan_vk_command_buffer_bind_view(vk_command_buffer, (unsigned)ffs((int)view_mask) - 1);
   }

   /* What `vkCmdEndRendering` is to resolve (not when this instance is only suspended there).
    * With views, the layer of each view of the mask.
    */
   vk_command_buffer->color_resolve_.attachments = 0;
   vk_command_buffer->color_resolve_.sample_zero_attachments = 0;
   vk_command_buffer->color_resolve_.area = pRenderingInfo->renderArea;
   vk_command_buffer->color_resolve_.layer_count = layer_count_minus_1 + 1;
   vk_command_buffer->color_resolve_.view_mask = view_mask;
   vk_command_buffer->color_resolve_.depth_dst_view = NULL;
   vk_command_buffer->color_resolve_.stencil_dst_view = NULL;
   if (!(pRenderingInfo->flags & VK_RENDERING_SUSPENDING_BIT)) {
      VkRenderingAttachmentInfo const * const depth_attachment = pRenderingInfo->pDepthAttachment;
      if (depth_attachment != NULL && depth_attachment->imageView != VK_NULL_HANDLE &&
          depth_attachment->resolveMode == VK_RESOLVE_MODE_SAMPLE_ZERO_BIT) {
         vk_command_buffer->color_resolve_.depth_src_view =
            terakan_vk_image_view_from_handle(depth_attachment->imageView);
         vk_command_buffer->color_resolve_.depth_dst_view =
            terakan_vk_image_view_from_handle(depth_attachment->resolveImageView);
      }
      VkRenderingAttachmentInfo const * const stencil_attachment =
         pRenderingInfo->pStencilAttachment;
      if (stencil_attachment != NULL && stencil_attachment->imageView != VK_NULL_HANDLE &&
          stencil_attachment->resolveMode == VK_RESOLVE_MODE_SAMPLE_ZERO_BIT) {
         vk_command_buffer->color_resolve_.stencil_src_view =
            terakan_vk_image_view_from_handle(stencil_attachment->imageView);
         vk_command_buffer->color_resolve_.stencil_dst_view =
            terakan_vk_image_view_from_handle(stencil_attachment->resolveImageView);
      }
      u_foreach_bit (color_attachment_index, color_attachments_bound) {
         VkRenderingAttachmentInfo const * const color_attachment =
            &pRenderingInfo->pColorAttachments[color_attachment_index];
         struct terakan_vk_image_view const * const resolve_view =
            terakan_vk_image_view_from_handle(color_attachment->resolveImageView);
         if (resolve_view == NULL ||
             !(color_attachment->resolveMode &
               (VK_RESOLVE_MODE_AVERAGE_BIT | VK_RESOLVE_MODE_SAMPLE_ZERO_BIT))) {
            continue;
         }
         vk_command_buffer->color_resolve_.src_views[color_attachment_index] =
            terakan_vk_image_view_from_handle(color_attachment->imageView);
         vk_command_buffer->color_resolve_.dst_views[color_attachment_index] = resolve_view;
         vk_command_buffer->color_resolve_.attachments |= BITFIELD_BIT(color_attachment_index);
         if (color_attachment->resolveMode == VK_RESOLVE_MODE_SAMPLE_ZERO_BIT) {
            vk_command_buffer->color_resolve_.sample_zero_attachments |=
               BITFIELD_BIT(color_attachment_index);
         }
      }
   }

   struct terakan_screen_rect const render_area = terakan_vk_rect_to_screen_rect(
      pRenderingInfo->renderArea,
      (struct terakan_screen_rect){
         .bounds = {[1] = {render_area_upper_bound[0], render_area_upper_bound[1]}}});
   terakan_app_config_draw_set_pa_vport_render_area(config, render_area);

   if (!(pRenderingInfo->flags & VK_RENDERING_RESUMING_BIT) && clear_attachment_count != 0) {
      VkClearRect const clear_rect = {
         .rect = {.offset = {.x = render_area.bounds[0][0], .y = render_area.bounds[0][1]},
                  .extent = {.width = render_area.bounds[1][0] - render_area.bounds[0][0],
                             .height = render_area.bounds[1][1] - render_area.bounds[0][1]}},
         .baseArrayLayer = 0,
         /* With views, `vkCmdClearAttachments` clears the layer of each one itself. */
         .layerCount = view_mask != 0 ? 1 : layer_count_minus_1 + 1,
      };
      terakan_vk_CmdClearAttachments(commandBuffer, clear_attachment_count, clear_attachments, 1,
                                     &clear_rect);
   }
}

VKAPI_ATTR void VKAPI_CALL
terakan_vk_CmdEndRendering(UNUSED VkCommandBuffer const commandBuffer)
{
   struct terakan_vk_command_buffer * const vk_command_buffer =
      terakan_vk_command_buffer_from_handle(commandBuffer);
   struct terakan_app_config_draw * const config =
      &vk_command_buffer->core.command_writer.gfx->app_config_draw;
   vk_command_buffer->multiview_.view_mask = 0;
   vk_command_buffer->multiview_.color_attachments = 0;
   vk_command_buffer->multiview_.depth_stencil_bo = NULL;
   terakan_resinfo_constants_set_view_index(
      &vk_command_buffer->core.command_writer.gfx->resinfo_constants_state, 0);
   terakan_app_config_draw_set_pa_vport_render_area(config, (struct terakan_screen_rect){});
   terakan_app_config_draw_set_db_depth_stencil_buffer(config, NULL, NULL);
   for (unsigned color_attachment_index = 0;
        color_attachment_index < TERAKAN_VK_STATE_MAX_COLOR_ATTACHMENTS; ++color_attachment_index) {
      terakan_app_config_draw_set_cb_color_rtv(config, color_attachment_index, NULL, NULL, NULL);
   }

   if (vk_command_buffer->depth_drawn_apart_.image != NULL) {
      terakan_meta_copy_depth_drawn_apart(vk_command_buffer->core.command_writer.gfx,
                                          vk_command_buffer->depth_drawn_apart_.image,
                                          vk_command_buffer->depth_drawn_apart_.level,
                                          vk_command_buffer->depth_drawn_apart_.first_layer,
                                          vk_command_buffer->depth_drawn_apart_.layer_count, true);
      vk_command_buffer->depth_drawn_apart_.image = NULL;
   }

   /* The multisampled color attachments into their resolve attachments, now that the attachments
    * aren't bound.
    */
   uint32_t const color_resolve_attachments = vk_command_buffer->color_resolve_.attachments;
   vk_command_buffer->color_resolve_.attachments = 0;
   uint32_t const resolve_view_mask = vk_command_buffer->color_resolve_.view_mask;
   u_foreach_bit (color_attachment_index, color_resolve_attachments) {
      bool const sample_zero = (vk_command_buffer->color_resolve_.sample_zero_attachments &
                                BITFIELD_BIT(color_attachment_index)) != 0;
      if (resolve_view_mask != 0) {
         u_foreach_bit (view, resolve_view_mask) {
            terakan_meta_resolve_color_attachment(
               vk_command_buffer->core.command_writer.gfx,
               vk_command_buffer->color_resolve_.src_views[color_attachment_index],
               vk_command_buffer->color_resolve_.dst_views[color_attachment_index],
               vk_command_buffer->color_resolve_.area, view, 1, sample_zero);
         }
      } else {
         terakan_meta_resolve_color_attachment(
            vk_command_buffer->core.command_writer.gfx,
            vk_command_buffer->color_resolve_.src_views[color_attachment_index],
            vk_command_buffer->color_resolve_.dst_views[color_attachment_index],
            vk_command_buffer->color_resolve_.area, 0,
            vk_command_buffer->color_resolve_.layer_count, sample_zero);
      }
   }

   for (unsigned is_stencil = 0; is_stencil <= 1; ++is_stencil) {
      struct terakan_vk_image_view const * const src_view =
         is_stencil ? vk_command_buffer->color_resolve_.stencil_src_view
                    : vk_command_buffer->color_resolve_.depth_src_view;
      struct terakan_vk_image_view const ** const dst_view_ptr =
         is_stencil ? &vk_command_buffer->color_resolve_.stencil_dst_view
                    : &vk_command_buffer->color_resolve_.depth_dst_view;
      struct terakan_vk_image_view const * const dst_view = *dst_view_ptr;
      *dst_view_ptr = NULL;
      if (dst_view == NULL) {
         continue;
      }
      VkImageAspectFlagBits const aspect =
         is_stencil ? VK_IMAGE_ASPECT_STENCIL_BIT : VK_IMAGE_ASPECT_DEPTH_BIT;
      if (resolve_view_mask != 0) {
         u_foreach_bit (view, resolve_view_mask) {
            terakan_meta_resolve_depth_stencil_attachment(
               vk_command_buffer->core.command_writer.gfx, src_view, dst_view, aspect,
               vk_command_buffer->color_resolve_.area, view, 1);
         }
      } else {
         terakan_meta_resolve_depth_stencil_attachment(
            vk_command_buffer->core.command_writer.gfx, src_view, dst_view, aspect,
            vk_command_buffer->color_resolve_.area, 0,
            vk_command_buffer->color_resolve_.layer_count);
      }
   }
}
