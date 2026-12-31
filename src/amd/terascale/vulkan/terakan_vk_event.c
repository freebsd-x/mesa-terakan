/*
 * Copyright © 2026 FreeBSD-X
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

/* Events: a dword in memory that both sides see. The host reads and writes it through its
 * mapping. The device writes it when all that was drawn before has left the pipeline
 * (EVENT_WRITE_EOP, data after the write is confirmed), which is not earlier than any stage the
 * application may name, so the stage mask is not looked at.
 */

#include "terakan_bo.h"
#include "terakan_command_buffer.h"
#include "terakan_device.h"
#include "terakan_physical_device.h"
#include "terakan_result.h"
#include "terakan_vk_command_buffer.h"
#include "terakan_vk_entrypoints.h"

#include "amd/terascale/common/terascale_wddm.h"
#include "gallium/drivers/r600/evergreend.h"
#include "gallium/drivers/r600/r600d_common.h"
#include "util/macros.h"
#include "util/u_atomic.h"
#include "vk_log.h"
#include "vk_object.h"

#include <stdint.h>

struct terakan_event {
   struct vk_object_base base;

   /* One dword: 0 when reset, anything else when set. */
   struct terakan_bo * bo;
};

VK_DEFINE_NONDISP_HANDLE_CASTS(terakan_event, base, VkEvent, VK_OBJECT_TYPE_EVENT)

static uint32_t *
terakan_event_dword(struct terakan_event const * const event)
{
   return (uint32_t *)event->bo->mapping;
}

VKAPI_ATTR VkResult VKAPI_CALL
terakan_vk_CreateEvent(VkDevice const deviceHandle, UNUSED VkEventCreateInfo const * const pCreateInfo,
                       VkAllocationCallbacks const * const pAllocator, VkEvent * const pEvent)
{
   struct terakan_device * const device = terakan_device_from_handle(deviceHandle);
   struct terakan_physical_device const * const physical_device =
      terakan_device_physical_device(device);

   struct terakan_event * const event =
      vk_object_zalloc(&device->vk, pAllocator, sizeof(struct terakan_event), VK_OBJECT_TYPE_EVENT);
   if (event == NULL) {
      return vk_error(device, VK_ERROR_OUT_OF_HOST_MEMORY);
   }

   VkResult result;

   terakan_result_common const bo_allocate_result = device->platform_fn->bo->allocate_device_memory(
      device, sizeof(uint32_t), 1u << physical_device->tiling_info.pipe_interleave_bytes_log2,
      VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT |
         VK_MEMORY_PROPERTY_HOST_CACHED_BIT,
      0, pAllocator, TERAKAN_DEVICE_ALLOCATION_SCOPE_OBJECT, &event->bo);
   if (bo_allocate_result != TERAKAN_RESULT_COMMON_SUCCESS) {
      result = vk_error(device, terakan_vk_result_from_core(bo_allocate_result));
      goto fail_event;
   }

   if (terakan_bo_map(event->bo) == NULL) {
      result = vk_error(device, VK_ERROR_OUT_OF_HOST_MEMORY);
      goto fail_bo;
   }

   /* "When created, the event object is in the unsignaled state." */
   p_atomic_set(terakan_event_dword(event), 0);

   *pEvent = terakan_event_to_handle(event);
   return VK_SUCCESS;

fail_bo:
   terakan_bo_free(event->bo, pAllocator);
fail_event:
   vk_object_free(&device->vk, pAllocator, event);
   return result;
}

VKAPI_ATTR void VKAPI_CALL
terakan_vk_DestroyEvent(VkDevice const deviceHandle, VkEvent const eventHandle,
                        VkAllocationCallbacks const * const pAllocator)
{
   struct terakan_event * const event = terakan_event_from_handle(eventHandle);
   if (event == NULL) {
      return;
   }
   terakan_bo_free(event->bo, pAllocator);
   vk_object_free(&terakan_device_from_handle(deviceHandle)->vk, pAllocator, event);
}

VKAPI_ATTR VkResult VKAPI_CALL
terakan_vk_GetEventStatus(VkDevice const deviceHandle, VkEvent const eventHandle)
{
   if (unlikely(vk_device_is_lost(vk_device_from_handle(deviceHandle)))) {
      return VK_ERROR_DEVICE_LOST;
   }
   return p_atomic_read(terakan_event_dword(terakan_event_from_handle(eventHandle))) != 0
             ? VK_EVENT_SET
             : VK_EVENT_RESET;
}

VKAPI_ATTR VkResult VKAPI_CALL
terakan_vk_SetEvent(UNUSED VkDevice const deviceHandle, VkEvent const eventHandle)
{
   p_atomic_set(terakan_event_dword(terakan_event_from_handle(eventHandle)), 1);
   return VK_SUCCESS;
}

VKAPI_ATTR VkResult VKAPI_CALL
terakan_vk_ResetEvent(UNUSED VkDevice const deviceHandle, VkEvent const eventHandle)
{
   p_atomic_set(terakan_event_dword(terakan_event_from_handle(eventHandle)), 0);
   return VK_SUCCESS;
}

static void
terakan_event_write_at_end_of_pipe(VkCommandBuffer const commandBuffer, VkEvent const eventHandle,
                                   uint32_t const value)
{
   struct terakan_event const * const event = terakan_event_from_handle(eventHandle);
   struct terakan_gfx_command_writer * const command_writer =
      terakan_vk_command_buffer_from_handle(commandBuffer)->core.command_writer.gfx;

   uint32_t * packet = terakan_gfx_command_writer_emit_with_bo(
      command_writer, TERAKAN_GFX_COMMAND_WRITER_EMIT_CONTENTS_OTHER, 6, 1, 0, 1);
   if (unlikely(packet == NULL)) {
      return;
   }
   *packet++ = PKT3(PKT3_EVENT_WRITE_EOP, 5 - 1, 0);
   *packet++ = EVENT_TYPE(EVENT_TYPE_BOTTOM_OF_PIPE_TS) | EVENT_INDEX(5);
   uint32_t const * const packet_address = packet;
   *packet++ = (uint32_t)event->bo->va;
   *packet++ = ((event->bo->va >> 32) & 0xFF) |
               EOP_INT_SEL(EOP_INT_SEL_SEND_DATA_AFTER_WR_CONFIRM) |
               EOP_DATA_SEL(EOP_DATA_SEL_VALUE_32BIT);
   *packet++ = value; /* DATA_LO */
   *packet++ = 0;     /* DATA_HI */
   terakan_gfx_command_writer_add_relocation_for_40_bits(
      command_writer, &packet, packet_address, packet_address + 1,
      TERASCALE_WDDM_PATCH_IDS_EVENT_WRITE_EOP_LO, TERASCALE_WDDM_PATCH_IDS_EVENT_WRITE_EOP_HI,
      terakan_bo_reference_writer_add_reference(&command_writer->base.bo_reference_writer,
                                                event->bo, false, true, TERAKAN_BO_PRIORITY_SYNC));
   terakan_gfx_command_writer_emit_done(command_writer, packet);
}

VKAPI_ATTR void VKAPI_CALL
terakan_vk_CmdSetEvent2(VkCommandBuffer const commandBuffer, VkEvent const event,
                        UNUSED VkDependencyInfo const * const pDependencyInfo)
{
   terakan_event_write_at_end_of_pipe(commandBuffer, event, 1);
}

VKAPI_ATTR void VKAPI_CALL
terakan_vk_CmdResetEvent2(VkCommandBuffer const commandBuffer, VkEvent const event,
                          UNUSED VkPipelineStageFlags2 const stageMask)
{
   terakan_event_write_at_end_of_pipe(commandBuffer, event, 0);
}

/* The device does what it is given in order, and nothing in a command buffer can wait for the
 * host: by the time this is reached, an event set earlier in the queue is set. What is left of the
 * wait is its barriers.
 */
VKAPI_ATTR void VKAPI_CALL
terakan_vk_CmdWaitEvents2(VkCommandBuffer const commandBuffer, uint32_t const eventCount,
                          UNUSED VkEvent const * const pEvents,
                          VkDependencyInfo const * const pDependencyInfos)
{
   for (uint32_t event_index = 0; event_index < eventCount; ++event_index) {
      terakan_vk_CmdPipelineBarrier2(commandBuffer, &pDependencyInfos[event_index]);
   }
}
