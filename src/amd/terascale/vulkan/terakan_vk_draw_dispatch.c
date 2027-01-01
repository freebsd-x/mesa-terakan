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

#include "terakan_barrier.h"
#include "terakan_physical_device.h"
#include "terakan_vk_buffer.h"
#include "terakan_vk_command_buffer.h"
#include "terakan_vk_entrypoints.h"
#include "terakan_vk_state.h"

#include "amd/terascale/common/terascale_wddm.h"
#include "gallium/drivers/r600/evergreend.h"
#include "gallium/drivers/r600/r600d_common.h"
#include "util/macros.h"
#include "util/u_endian.h"
#include "util/u_math.h"

#include <assert.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

VKAPI_ATTR void VKAPI_CALL
terakan_vk_CmdBindIndexBuffer2(VkCommandBuffer const commandBuffer, VkBuffer const bufferHandle,
                               VkDeviceSize const offset, VkDeviceSize const size,
                               VkIndexType const indexType)
{
   bool const index_type_32_bit = indexType == VK_INDEX_TYPE_UINT32;
   uint32_t const index_type = index_type_32_bit
                                  ? TERAKAN_HW_CONFIG_DRAW_VGT_DMA_INDEX_TYPE_32_HOST_ENDIAN
                                  : TERAKAN_HW_CONFIG_DRAW_VGT_DMA_INDEX_TYPE_16_HOST_ENDIAN;

   struct terakan_hw_config_draw_vgt_dma_index_buffer index_buffer = {};
   struct terakan_vk_buffer const * const buffer = terakan_vk_buffer_from_handle(bufferHandle);
   unsigned const index_bytes_log2 = index_type_32_bit ? 2 : 1;
   VkDeviceSize const size_indices_u64 =
      terakan_vk_buffer_clamp_range(buffer, offset, size, 1) >> index_bytes_log2;
   /* One of the possible reasons for `terakan_vk_buffer_clamp_range` returning 0 is explicitly
    * binding a `VK_NULL_HANDLE` buffer.
    */
   if (size_indices_u64 != 0) {
      index_buffer.bo = buffer->bo;
      /* Aligning the base address for #MemoryIntegrity, in part because `INDEX_BASE` is
       * word-aligned according to Radeon Evergreen / Northern Islands Acceleration.
       *
       * VUID-vkCmdBindIndexBuffer2-offset-08783:
       *     "The sum of `offset` and the base address of the range of `VkDeviceMemory` object that
       *     is backing `buffer`, must be a multiple of the size of the type indicated by
       *     `indexType`"
       */
      index_buffer.va = (buffer->va + offset) >> index_bytes_log2 << index_bytes_log2;
      index_buffer.size_indices = (uint32_t)MIN2(size_indices_u64, UINT32_MAX);
   }

   struct terakan_app_config_draw * const config =
      &terakan_vk_command_buffer_from_handle(commandBuffer)
          ->core.command_writer.gfx->app_config_draw;

   terakan_app_config_draw_set_vgt_dma_index_buffer(config, index_buffer, index_type);

   /* The `vkCmdSetPrimitiveRestartIndexEXT` reference in the Vulkan 1.4.352 specification says:
    *
    *     "Binding an index buffer invalidates the custom index value."
    */
   terakan_app_config_draw_set_vgt_dma_index_buffer_multi_prim_reset_index(
      config, index_type_32_bit ? 0xFFFFFFFFu : 0xFFFFu);
}

/* TODO(Triang3l): `vkCmdSetPrimitiveRestartIndexEXT`. */

static void
terakan_vk_draw_set_vertex_instance_offsets(struct terakan_gfx_command_writer * const command_writer,
                                            uint32_t const vertex_offset,
                                            uint32_t const instance_offset)
{
   terakan_app_config_draw_set_vgt_index_offset(&command_writer->app_config_draw, vertex_offset);

   /* The instance offset is not needed by internal draws, modify `hw_config` directly. */
   terakan_hw_config_shared_sq_vtx_start_inst_loc(&command_writer->hw_config_shared,
                                                  instance_offset);
   /* For `gl_InstanceIndex`. */
   terakan_resinfo_constants_set_base_instance(&command_writer->resinfo_constants_state,
                                               instance_offset);
}

static void
terakan_vk_before_draw(struct terakan_vk_command_buffer * const command_buffer)
{
   terakan_vk_state_dynamic_apply(command_buffer);

   terakan_gfx_command_writer_before_app_draw(command_buffer->core.command_writer.gfx);
}

/* Multiview: the views that are still to be drawn, the next of which is bound; false when there's
 * none left. Where the render pass instance has no views, true once.
 */
static inline bool
terakan_vk_draw_next_view(struct terakan_vk_command_buffer * const command_buffer,
                          uint32_t * const views_remaining, bool * const started)
{
   if (!*started) {
      *started = true;
      *views_remaining = command_buffer->multiview_.view_mask;
      if (*views_remaining == 0) {
         return true;
      }
   }
   if (*views_remaining == 0) {
      return false;
   }
   terakan_vk_command_buffer_bind_view(command_buffer, (unsigned)u_bit_scan(views_remaining));
   return true;
}

/* The statement after it is done for each view of the render pass instance, the view's layers
 * and index bound, or once if it has no views.
 */
#define TERAKAN_VK_DRAW_FOR_EACH_VIEW(command_buffer)                                            \
   for (struct {                                                                                 \
           uint32_t views;                                                                       \
           bool started;                                                                         \
        } terakan_views_ = {0, false};                                                           \
        terakan_vk_draw_next_view((command_buffer), &terakan_views_.views,                       \
                                  &terakan_views_.started);)

VKAPI_ATTR void VKAPI_CALL
terakan_vk_CmdDraw(VkCommandBuffer const commandBuffer, uint32_t const vertexCount,
                   uint32_t const instanceCount, uint32_t const firstVertex,
                   uint32_t const firstInstance)
{
   if (unlikely(instanceCount == 0 || vertexCount == 0)) {
      /* `VGT_NUM_INSTANCES` 0 is interpreted as 1.
       * A draw of no vertices is not given to the hardware either (Gallium's r600 doesn't; on a
       * Turks the 3D engine was seen to hang in a command buffer that had one).
       */
      return;
   }

   struct terakan_vk_command_buffer * const command_buffer =
      terakan_vk_command_buffer_from_handle(commandBuffer);
   struct terakan_gfx_command_writer * const command_writer =
      command_buffer->core.command_writer.gfx;

   terakan_hw_config_shared_draw_set_vgt_num_instances(&command_writer->hw_config_shared,
                                                       instanceCount);
   terakan_app_config_draw_set_vgt_dma_index_buffer_draw_indexed(&command_writer->app_config_draw,
                                                                 false);
   terakan_vk_draw_set_vertex_instance_offsets(command_writer, firstVertex, firstInstance);

   TERAKAN_VK_DRAW_FOR_EACH_VIEW (command_buffer) {
      terakan_vk_before_draw(command_buffer);

      uint32_t * packet = terakan_gfx_command_writer_emit(
         command_writer, TERAKAN_GFX_COMMAND_WRITER_EMIT_CONTENTS_DRAW, 3);
      if (unlikely(packet == NULL)) {
         return;
      }
      *packet++ = PKT3(PKT3_DRAW_INDEX_AUTO, 3 - 2, 0);
      *packet++ = vertexCount;
      *packet++ = S_0287F0_SOURCE_SELECT(V_0287F0_DI_SRC_SEL_AUTO_INDEX);
      terakan_gfx_command_writer_emit_done(command_writer, packet);
   }
}

VKAPI_ATTR void VKAPI_CALL
terakan_vk_CmdDrawIndexed(VkCommandBuffer const commandBuffer, uint32_t const indexCount,
                          uint32_t const instanceCount, uint32_t const firstIndex,
                          int32_t const vertexOffset, uint32_t const firstInstance)
{
   if (unlikely(instanceCount == 0 || indexCount == 0)) {
      /* `VGT_NUM_INSTANCES` 0 is interpreted as 1; no indices: see `terakan_vk_CmdDraw`. */
      return;
   }

   struct terakan_vk_command_buffer * const command_buffer =
      terakan_vk_command_buffer_from_handle(commandBuffer);
   struct terakan_gfx_command_writer * const command_writer =
      command_buffer->core.command_writer.gfx;

   terakan_hw_config_shared_draw_set_vgt_num_instances(&command_writer->hw_config_shared,
                                                       instanceCount);
   terakan_app_config_draw_set_vgt_dma_index_buffer_draw_indexed(&command_writer->app_config_draw,
                                                                 true);
   terakan_vk_draw_set_vertex_instance_offsets(command_writer, (uint32_t)vertexOffset,
                                               firstInstance);

   TERAKAN_VK_DRAW_FOR_EACH_VIEW (command_buffer) {
      terakan_vk_before_draw(command_buffer);

      uint32_t * packet = terakan_gfx_command_writer_emit(
         command_writer, TERAKAN_GFX_COMMAND_WRITER_EMIT_CONTENTS_DRAW, 4);
      if (unlikely(packet == NULL)) {
         return;
      }
      *packet++ = PKT3(EG_PKT3_DRAW_INDEX_OFFSET, 4 - 2, 0);
      *packet++ = firstIndex;
      *packet++ = indexCount;
      *packet++ = S_0287F0_SOURCE_SELECT(V_0287F0_DI_SRC_SEL_DMA);
      terakan_gfx_command_writer_emit_done(command_writer, packet);
   }
}

#ifndef PKT3_COPY_DW
#define PKT3_COPY_DW 0x3B
#endif
#define TERAKAN_COPY_DW_SRC_IS_MEM (1u << 0)
#define TERAKAN_COPY_DW_DST_IS_MEM (1u << 1)

/* Draws whose numbers the device reads from a buffer:
 *    not indexed: vertex count, instance count, first vertex, first instance;
 *    indexed: index count, instance count, first index, vertex offset, first instance.
 *
 * The indirect draw packets take the counts, the first index and the first instance (into
 * `SQ_VTX_START_INST_LOC`, for per-instance attributes) from the buffer themselves. Two things
 * they don't do are done before them with `COPY_DW`:
 * - The first vertex or vertex offset goes to `VGT_INDX_OFFSET` (see `terakan_vertex_input.c`).
 * - The first instance goes to the vertex stage's constants, if the shader reads
 *   `gl_InstanceIndex`.
 * Everything is in one emission, so that no register write of the usual kind comes in between.
 *
 * The hardware takes an instance count of 0 for 1, so the draw is made to depend on the count, with
 * the predication that is there for occlusion queries: it compares, for every render backend, a
 * sample counter from before with one from after, and skips the draw if none has changed. Here the
 * count is the first backend's counter from after, and all others are 0.
 */
#define TERAKAN_DRAW_PREDICATE_BACKENDS 8
#define TERAKAN_DRAW_PREDICATE_DWORDS (4 * TERAKAN_DRAW_PREDICATE_BACKENDS)
/* In the upper half of a counter: that it has been written. */
#define TERAKAN_DRAW_PREDICATE_WRITTEN (UINT32_C(1) << 31)
#define TERAKAN_DRAW_PREDICATE_PACKETS_DWORDS (5 + 6 + 6 + 2 + 3)
#define TERAKAN_DRAW_PREDICATE_PACKETS_RELOCATIONS (1 + 2 + 2 + 1)

static uint32_t *
terakan_vk_draw_indirect_write_copy_dw(struct terakan_gfx_command_writer * const command_writer,
                                       uint32_t * packet, uint32_t const src_bo_reference,
                                       uint64_t const src_va, uint32_t const dst_bo_reference,
                                       uint64_t const dst_va)
{
   *packet++ = PKT3(PKT3_COPY_DW, 5 - 1, 0);
   *packet++ = TERAKAN_COPY_DW_SRC_IS_MEM | TERAKAN_COPY_DW_DST_IS_MEM;
   uint32_t const * const packet_src = packet;
   *packet++ = (uint32_t)src_va;
   *packet++ = (src_va >> 32) & 0xFF;
   uint32_t const * const packet_dst = packet;
   *packet++ = (uint32_t)dst_va;
   *packet++ = (dst_va >> 32) & 0xFF;
   /* TODO: The patch identifiers of WDDM for this packet are not known. */
   terakan_gfx_command_writer_add_relocation_for_40_bits(
      command_writer, &packet, packet_src, packet_src + 1, TERASCALE_WDDM_PATCH_IDS_40_BIT_LO(0),
      TERASCALE_WDDM_PATCH_IDS_40_BIT_HI(0), src_bo_reference);
   terakan_gfx_command_writer_add_relocation_for_40_bits(
      command_writer, &packet, packet_dst, packet_dst + 1, TERASCALE_WDDM_PATCH_IDS_40_BIT_LO(0),
      TERASCALE_WDDM_PATCH_IDS_40_BIT_HI(0), dst_bo_reference);
   return packet;
}

/* Draws with the predicate bit in their packet header are skipped after this if the dword at
 * `count_va` is 0. `predicate_va` is that of `TERAKAN_DRAW_PREDICATE_DWORDS`.
 */
static uint32_t *
terakan_vk_draw_indirect_write_predicate(struct terakan_gfx_command_writer * const command_writer,
                                         uint32_t * packet, uint32_t const count_bo_reference,
                                         uint64_t const count_va,
                                         uint32_t const predicate_bo_reference,
                                         uint64_t const predicate_va)
{
   uint64_t const after_va = predicate_va + sizeof(uint64_t);

   /* Not written yet: the command buffer may have been executed before, with another count. */
   *packet++ = PKT3(PKT3_MEM_WRITE, 4 - 1, 0);
   uint32_t const * const packet_after = packet;
   *packet++ = (uint32_t)after_va;
   *packet++ = ((after_va >> 32) & 0xFF) | MEM_WRITE_CONFIRM;
   *packet++ = 0;
   *packet++ = 0;
   terakan_gfx_command_writer_add_relocation_for_40_bits(
      command_writer, &packet, packet_after, packet_after + 1,
      TERASCALE_WDDM_PATCH_IDS_40_BIT_LO(0), TERASCALE_WDDM_PATCH_IDS_40_BIT_HI(0),
      predicate_bo_reference);

   /* The count, and then, from the counter from before, that it's there. */
   packet = terakan_vk_draw_indirect_write_copy_dw(command_writer, packet, count_bo_reference,
                                                   count_va, predicate_bo_reference, after_va);
   packet = terakan_vk_draw_indirect_write_copy_dw(
      command_writer, packet, predicate_bo_reference, predicate_va + sizeof(uint32_t),
      predicate_bo_reference, after_va + sizeof(uint32_t));

   *packet++ = PKT3(PKT3_PFP_SYNC_ME, 0, 0);
   *packet++ = 0;

   *packet++ = PKT3(PKT3_SET_PREDICATION, 2 - 1, 0);
   uint32_t const * const packet_predicate = packet;
   *packet++ = (uint32_t)predicate_va;
   *packet++ = ((predicate_va >> 32) & 0xFF) | PRED_OP(PREDICATION_OP_ZPASS) |
               PREDICATION_HINT_WAIT | PREDICATION_DRAW_VISIBLE;
   terakan_gfx_command_writer_add_relocation_for_40_bits(
      command_writer, &packet, packet_predicate, packet_predicate + 1,
      TERASCALE_WDDM_PATCH_IDS_40_BIT_LO(0), TERASCALE_WDDM_PATCH_IDS_40_BIT_HI(0),
      predicate_bo_reference);
   return packet;
}

static void
terakan_vk_draw_indirect(VkCommandBuffer const commandBuffer, VkBuffer const bufferHandle,
                         VkDeviceSize const offset, uint32_t const draw_count,
                         uint32_t const stride, bool const indexed)
{
   struct terakan_vk_buffer const * const buffer = terakan_vk_buffer_from_handle(bufferHandle);
   uint32_t const parameters_size = (indexed ? 5 : 4) * (uint32_t)sizeof(uint32_t);
   /* #MemoryIntegrity */
   if (unlikely(draw_count == 0 || buffer == NULL || buffer->bo == NULL ||
                offset > buffer->vk.size || buffer->vk.size - offset < parameters_size)) {
      return;
   }

   struct terakan_vk_command_buffer * const command_buffer =
      terakan_vk_command_buffer_from_handle(commandBuffer);
   struct terakan_gfx_command_writer * const command_writer =
      command_buffer->core.command_writer.gfx;

   terakan_app_config_draw_set_vgt_dma_index_buffer_draw_indexed(&command_writer->app_config_draw,
                                                                 indexed);

   uint64_t const base_va = buffer->bo->va;

   for (uint32_t draw_index = 0; draw_index < draw_count; ++draw_index) {
      VkDeviceSize const parameters_offset = offset + (VkDeviceSize)stride * draw_index;
      /* #MemoryIntegrity */
      if (unlikely(parameters_offset > buffer->vk.size ||
                   buffer->vk.size - parameters_offset < parameters_size)) {
         break;
      }
      uint64_t const parameters_va = buffer->va + parameters_offset;
      /* Offsets from the base are 32 bits in the draw packets. */
      if (unlikely(parameters_va - base_va > UINT32_MAX - parameters_size)) {
         break;
      }

      TERAKAN_VK_DRAW_FOR_EACH_VIEW (command_buffer) {
         terakan_resinfo_constants_renew_vertex(&command_writer->resinfo_constants_state);

         terakan_vk_before_draw(command_buffer);

         struct terakan_bo const * base_instance_bo = NULL;
         uint64_t base_instance_va = 0;
         bool const copy_base_instance = terakan_resinfo_constants_get_base_instance_destination(
            &command_writer->resinfo_constants_state, &base_instance_bo, &base_instance_va);

         struct terakan_bo const * predicate_bo = NULL;
         uint64_t predicate_va = 0;
         uint32_t * const predicate = terakan_push_buffer_allocate(
            &command_buffer->core, sizeof(uint32_t) * TERAKAN_DRAW_PREDICATE_DWORDS, 16,
            &predicate_bo, &predicate_va);
         if (unlikely(predicate == NULL)) {
            return;
         }
         for (unsigned i = 0; i < TERAKAN_DRAW_PREDICATE_DWORDS; i += 2) {
            predicate[i] = 0;
            predicate[i + 1] = TERAKAN_DRAW_PREDICATE_WRITTEN;
         }

         uint32_t * packet = terakan_gfx_command_writer_emit_with_bo(
            command_writer, TERAKAN_GFX_COMMAND_WRITER_EMIT_CONTENTS_DRAW,
            6 + (copy_base_instance ? 6 + 5 : 0) + TERAKAN_DRAW_PREDICATE_PACKETS_DWORDS + 4 + 3 + 3,
            copy_base_instance ? 3 : 2, 0,
            (copy_base_instance ? 4 : 2) + TERAKAN_DRAW_PREDICATE_PACKETS_RELOCATIONS);
         if (unlikely(packet == NULL)) {
            return;
         }
         uint32_t const parameters_bo_reference = terakan_bo_reference_writer_add_reference(
            &command_writer->base.bo_reference_writer, buffer->bo, true, false,
            TERAKAN_BO_PRIORITY_DRAW_INDIRECT);

         /* First vertex (the third dword) or vertex offset (the fourth). */
         uint64_t const first_vertex_va = parameters_va + sizeof(uint32_t) * (indexed ? 3 : 2);
         *packet++ = PKT3(PKT3_COPY_DW, 5 - 1, 0);
         *packet++ = TERAKAN_COPY_DW_SRC_IS_MEM;
         uint32_t const * const packet_first_vertex = packet;
         *packet++ = (uint32_t)first_vertex_va;
         *packet++ = (first_vertex_va >> 32) & 0xFF;
         *packet++ = R_028408_VGT_INDX_OFFSET >> 2;
         *packet++ = 0;
         /* TODO: The patch identifiers of WDDM for this packet are not known. */
         terakan_gfx_command_writer_add_relocation_for_40_bits(
            command_writer, &packet, packet_first_vertex, packet_first_vertex + 1,
            TERASCALE_WDDM_PATCH_IDS_40_BIT_LO(0), TERASCALE_WDDM_PATCH_IDS_40_BIT_HI(0),
            parameters_bo_reference);

         if (copy_base_instance) {
            /* First instance: the last dword. */
            uint64_t const first_instance_va = parameters_va + sizeof(uint32_t) * (indexed ? 4 : 3);
            packet = terakan_vk_draw_indirect_write_copy_dw(
               command_writer, packet, parameters_bo_reference, first_instance_va,
               terakan_bo_reference_writer_add_reference(&command_writer->base.bo_reference_writer,
                                                         base_instance_bo, false, true,
                                                         TERAKAN_BO_PRIORITY_UNIFORM_BUFFER),
               base_instance_va);
            /* The shader fetches the constants as a resource: what its caches hold of them is from
             * before the copy.
             */
            *packet++ = PKT3(PKT3_SURFACE_SYNC, 4 - 1, 0);
            *packet++ = S_0085F0_SH_ACTION_ENA(true) | S_0085F0_TC_ACTION_ENA(true) |
                        S_0085F0_VC_ACTION_ENA(terakan_gfx_command_writer_physical_device(command_writer)
                                                  ->chip_info.has_vertex_cache) |
                        TERAKAN_BARRIER_SURFACE_SYNC_ENGINE_ME;
            *packet++ = UINT32_MAX;
            *packet++ = 0;
            *packet++ = TERAKAN_BARRIER_SURFACE_SYNC_POLL_INTERVAL;
         }

         packet = terakan_vk_draw_indirect_write_predicate(
            command_writer, packet, parameters_bo_reference, parameters_va + sizeof(uint32_t),
            terakan_bo_reference_writer_add_reference(&command_writer->base.bo_reference_writer,
                                                      predicate_bo, true, true,
                                                      TERAKAN_BO_PRIORITY_DRAW_INDIRECT),
            predicate_va);

         *packet++ = PKT3(EG_PKT3_SET_BASE, 3 - 1, 0);
         *packet++ = EG_DRAW_INDEX_INDIRECT_PATCH_TABLE_BASE;
         uint32_t const * const packet_base = packet;
         *packet++ = (uint32_t)base_va;
         *packet++ = (base_va >> 32) & 0xFF;
         terakan_gfx_command_writer_add_relocation_for_40_bits(
            command_writer, &packet, packet_base, packet_base + 1,
            TERASCALE_WDDM_PATCH_IDS_40_BIT_LO(0), TERASCALE_WDDM_PATCH_IDS_40_BIT_HI(0),
            parameters_bo_reference);

         *packet++ = PKT3(indexed ? EG_PKT3_DRAW_INDEX_INDIRECT : EG_PKT3_DRAW_INDIRECT, 2 - 1, 1);
         *packet++ = (uint32_t)(parameters_va - base_va);
         *packet++ = S_0287F0_SOURCE_SELECT(indexed ? V_0287F0_DI_SRC_SEL_DMA
                                                    : V_0287F0_DI_SRC_SEL_AUTO_INDEX);

         /* Nothing later is to depend on this count. */
         *packet++ = PKT3(PKT3_SET_PREDICATION, 2 - 1, 0);
         *packet++ = 0;
         *packet++ = PRED_OP(PREDICATION_OP_CLEAR);

         terakan_gfx_command_writer_emit_done(command_writer, packet);

         /* What the device took from the buffer is in the registers now. */
         terakan_hw_config_shared_draw_after_indirect(&command_writer->hw_config_shared);
         terakan_hw_config_draw_invalidate_vgt_index_offset(&command_writer->hw_config_draw);
         terakan_resinfo_constants_renew_vertex(&command_writer->resinfo_constants_state);
      }
   }
}

VKAPI_ATTR void VKAPI_CALL
terakan_vk_CmdDrawIndirect(VkCommandBuffer const commandBuffer, VkBuffer const buffer,
                           VkDeviceSize const offset, uint32_t const drawCount,
                           uint32_t const stride)
{
   terakan_vk_draw_indirect(commandBuffer, buffer, offset, drawCount, stride, false);
}

VKAPI_ATTR void VKAPI_CALL
terakan_vk_CmdDrawIndexedIndirect(VkCommandBuffer const commandBuffer, VkBuffer const buffer,
                                  VkDeviceSize const offset, uint32_t const drawCount,
                                  uint32_t const stride)
{
   terakan_vk_draw_indirect(commandBuffer, buffer, offset, drawCount, stride, true);
}

/* The workgroup IDs go from `VGT_COMPUTE_START` up to the dimensions given in the dispatch packet,
 * which are thus the ends, not the counts (seen on a Turks, on the X axis:
 * freebsd-x/tests/groups.c).
 */
VKAPI_ATTR void VKAPI_CALL
terakan_vk_CmdDispatchBase(VkCommandBuffer const commandBuffer, uint32_t const baseGroupX,
                           uint32_t const baseGroupY, uint32_t const baseGroupZ,
                           uint32_t const groupCountX, uint32_t const groupCountY,
                           uint32_t const groupCountZ)
{
   if (unlikely(groupCountX == 0 || groupCountY == 0 || groupCountZ == 0)) {
      return;
   }
   if (baseGroupX == 0 && baseGroupY == 0 && baseGroupZ == 0) {
      terakan_vk_CmdDispatch(commandBuffer, groupCountX, groupCountY, groupCountZ);
      return;
   }

   struct terakan_gfx_command_writer * const command_writer =
      terakan_vk_command_buffer_from_handle(commandBuffer)->core.command_writer.gfx;

   terakan_app_config_compute_set_vgt_compute_start(&command_writer->app_config_compute,
                                                    baseGroupX, baseGroupY, baseGroupZ);
   /* `gl_NumWorkGroups` is the counts, whatever the base. */
   terakan_resinfo_constants_set_num_workgroups(&command_writer->resinfo_constants_state,
                                                groupCountX, groupCountY, groupCountZ);

   terakan_gfx_command_writer_before_app_dispatch(command_writer);

   uint32_t * packet = terakan_gfx_command_writer_emit(
      command_writer, TERAKAN_GFX_COMMAND_WRITER_EMIT_CONTENTS_DISPATCH, 5);
   if (unlikely(packet == NULL)) {
      return;
   }
   *packet++ = PKT3(PKT3_DISPATCH_DIRECT, 5 - 2, 0) | TERAKAN_PACKET3_COMPUTE;
   *packet++ = baseGroupX + groupCountX;
   *packet++ = baseGroupY + groupCountY;
   *packet++ = baseGroupZ + groupCountZ;
   *packet++ = 1; /* `VGT_DISPATCH_INITIATOR = COMPUTE_SHADER_EN(true)` */
   terakan_gfx_command_writer_emit_done(command_writer, packet);
}

VKAPI_ATTR void VKAPI_CALL
terakan_vk_CmdDispatch(VkCommandBuffer const commandBuffer, uint32_t const groupCountX,
                       uint32_t const groupCountY, uint32_t const groupCountZ)
{
   if (unlikely(groupCountX == 0 || groupCountY == 0 || groupCountZ == 0)) {
      /* Nothing to do, and not given to the hardware (as draws of no vertices aren't). */
      return;
   }

   struct terakan_gfx_command_writer * const command_writer =
      terakan_vk_command_buffer_from_handle(commandBuffer)->core.command_writer.gfx;

   terakan_app_config_compute_set_vgt_compute_start(&command_writer->app_config_compute, 0, 0, 0);
   terakan_resinfo_constants_set_num_workgroups(&command_writer->resinfo_constants_state,
                                                groupCountX, groupCountY, groupCountZ);

   terakan_gfx_command_writer_before_app_dispatch(command_writer);

   uint32_t * packet = terakan_gfx_command_writer_emit(
      command_writer, TERAKAN_GFX_COMMAND_WRITER_EMIT_CONTENTS_DISPATCH, 5);
   if (unlikely(packet == NULL)) {
      return;
   }
   *packet++ = PKT3(PKT3_DISPATCH_DIRECT, 5 - 2, 0) | TERAKAN_PACKET3_COMPUTE;
   *packet++ = groupCountX;
   *packet++ = groupCountY;
   *packet++ = groupCountZ;
   *packet++ = 1; /* `VGT_DISPATCH_INITIATOR = COMPUTE_SHADER_EN(true)` */
   terakan_gfx_command_writer_emit_done(command_writer, packet);
}

/* TODO: A group count of 0 in the buffer can't be seen here and is given to the hardware as it is: whether that
 * is safe there is not known (a direct draw of no vertices was seen to hang a Turks; indirect
 * draws of none were not).
 */
VKAPI_ATTR void VKAPI_CALL
terakan_vk_CmdDispatchIndirect(VkCommandBuffer const commandBuffer, VkBuffer const bufferHandle,
                               VkDeviceSize const offset)
{
   struct terakan_vk_buffer const * const buffer = terakan_vk_buffer_from_handle(bufferHandle);
   uint32_t const parameters_size = 3 * (uint32_t)sizeof(uint32_t);
   /* #MemoryIntegrity */
   if (unlikely(buffer == NULL || buffer->bo == NULL || offset > buffer->vk.size ||
                buffer->vk.size - offset < parameters_size)) {
      return;
   }
   uint64_t const parameters_va = buffer->va + offset;
   /* The packet has 32 bits for the address. */
   if (unlikely(parameters_va > UINT32_MAX - parameters_size)) {
      return;
   }

   struct terakan_gfx_command_writer * const command_writer =
      terakan_vk_command_buffer_from_handle(commandBuffer)->core.command_writer.gfx;

   terakan_app_config_compute_set_vgt_compute_start(&command_writer->app_config_compute, 0, 0, 0);
   /* The group counts that the shader may read are copied by the device, into constants that
    * nothing else uses.
    */
   terakan_resinfo_constants_renew_compute(&command_writer->resinfo_constants_state);

   terakan_gfx_command_writer_before_app_dispatch(command_writer);

   struct terakan_bo const * counts_bo = NULL;
   uint64_t counts_va = 0;
   bool const copy_counts = terakan_resinfo_constants_get_num_workgroups_destination(
      &command_writer->resinfo_constants_state, &counts_bo, &counts_va);

   uint32_t * packet = terakan_gfx_command_writer_emit_with_bo(
      command_writer, TERAKAN_GFX_COMMAND_WRITER_EMIT_CONTENTS_DISPATCH,
      (copy_counts ? 3 * 6 + 5 : 0) + 3, copy_counts ? 2 : 1, 0, copy_counts ? 3 * 4 + 1 : 1);
   if (unlikely(packet == NULL)) {
      return;
   }
   uint32_t const parameters_bo_reference = terakan_bo_reference_writer_add_reference(
      &command_writer->base.bo_reference_writer, buffer->bo, true, false,
      TERAKAN_BO_PRIORITY_DRAW_INDIRECT);

   if (copy_counts) {
      uint32_t const counts_bo_reference = terakan_bo_reference_writer_add_reference(
         &command_writer->base.bo_reference_writer, counts_bo, false, true,
         TERAKAN_BO_PRIORITY_UNIFORM_BUFFER);
      for (unsigned i = 0; i < 3; ++i) {
         uint64_t const src_va = parameters_va + sizeof(uint32_t) * i;
         uint64_t const dst_va = counts_va + sizeof(uint32_t) * i;
         *packet++ = PKT3(PKT3_COPY_DW, 5 - 1, 0);
         *packet++ = TERAKAN_COPY_DW_SRC_IS_MEM | TERAKAN_COPY_DW_DST_IS_MEM;
         uint32_t const * const packet_src = packet;
         *packet++ = (uint32_t)src_va;
         *packet++ = (src_va >> 32) & 0xFF;
         uint32_t const * const packet_dst = packet;
         *packet++ = (uint32_t)dst_va;
         *packet++ = (dst_va >> 32) & 0xFF;
         /* TODO: The patch identifiers of WDDM for this packet are not known. */
         terakan_gfx_command_writer_add_relocation_for_40_bits(
            command_writer, &packet, packet_src, packet_src + 1,
            TERASCALE_WDDM_PATCH_IDS_40_BIT_LO(0), TERASCALE_WDDM_PATCH_IDS_40_BIT_HI(0),
            parameters_bo_reference);
         terakan_gfx_command_writer_add_relocation_for_40_bits(
            command_writer, &packet, packet_dst, packet_dst + 1,
            TERASCALE_WDDM_PATCH_IDS_40_BIT_LO(0), TERASCALE_WDDM_PATCH_IDS_40_BIT_HI(0),
            counts_bo_reference);
      }
      /* As for an indirect draw's first instance: what the shader's caches hold of the constants
       * is from before the copies.
       */
      *packet++ = PKT3(PKT3_SURFACE_SYNC, 4 - 1, 0);
      *packet++ = S_0085F0_SH_ACTION_ENA(true) | S_0085F0_TC_ACTION_ENA(true) |
                  S_0085F0_VC_ACTION_ENA(
                     terakan_gfx_command_writer_physical_device(command_writer)
                        ->chip_info.has_vertex_cache) |
                  TERAKAN_BARRIER_SURFACE_SYNC_ENGINE_ME;
      *packet++ = UINT32_MAX;
      *packet++ = 0;
      *packet++ = TERAKAN_BARRIER_SURFACE_SYNC_POLL_INTERVAL;
   }

   *packet++ = PKT3(PKT3_DISPATCH_INDIRECT, 3 - 2, 0) | TERAKAN_PACKET3_COMPUTE;
   uint32_t const * const packet_address = packet;
   *packet++ = (uint32_t)parameters_va;
   *packet++ = 1; /* `VGT_DISPATCH_INITIATOR = COMPUTE_SHADER_EN(true)` */
   terakan_gfx_command_writer_add_relocation(command_writer, &packet, packet_address,
                                             *packet_address, TERASCALE_WDDM_PATCH_IDS(0, 0),
                                             parameters_bo_reference);
   terakan_gfx_command_writer_emit_done(command_writer, packet);

   /* What the device put in the constants is not known here. */
   terakan_resinfo_constants_renew_compute(&command_writer->resinfo_constants_state);
}
