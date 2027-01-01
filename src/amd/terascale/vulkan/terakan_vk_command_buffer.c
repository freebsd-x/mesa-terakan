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

#include "terakan_vk_command_buffer.h"

#include "terakan_device.h"
#include "terakan_instance.h"
#include "terakan_vk_entrypoints.h"

#include "util/macros.h"
#include "vk_alloc.h"
#include "vk_log.h"

#include <stddef.h>

static void
terakan_vk_command_buffer_set_core_error(struct terakan_command_buffer * const command_buffer,
                                         terakan_result_common const result,
                                         char const * const file, int const line)
{
   __vk_command_buffer_set_error(
      &container_of(command_buffer, struct terakan_vk_command_buffer, core)->vk,
      terakan_vk_result_from_core(result), file, line);
}

VKAPI_ATTR void VKAPI_CALL
terakan_vk_TrimCommandPool(UNUSED VkDevice const deviceHandle, VkCommandPool const commandPool,
                           VkCommandPoolTrimFlags const flags)
{
   struct terakan_vk_command_pool * const command_pool =
      terakan_vk_command_pool_from_handle(commandPool);

   vk_command_pool_trim(&command_pool->vk, flags);

   terakan_command_pool_trim_resources(&command_pool->core);
}

VKAPI_ATTR void VKAPI_CALL
terakan_vk_DestroyCommandPool(VkDevice const deviceHandle, VkCommandPool const commandPool,
                              VkAllocationCallbacks const * const pAllocator)
{
   struct terakan_vk_command_pool * const command_pool =
      terakan_vk_command_pool_from_handle(commandPool);
   if (command_pool == NULL) {
      return;
   }

   /* Finish the Vulkan command pool base first, so the allocated command buffers are freed. */
   vk_command_pool_finish(&command_pool->vk);

   terakan_command_pool_finish_after_freeing_command_buffers(&command_pool->core);

   vk_free2(&terakan_device_from_handle(deviceHandle)->vk.alloc, pAllocator, command_pool);
}

VKAPI_ATTR VkResult VKAPI_CALL
terakan_vk_CreateCommandPool(VkDevice const deviceHandle,
                             VkCommandPoolCreateInfo const * const pCreateInfo,
                             VkAllocationCallbacks const * const pAllocator,
                             VkCommandPool * const pCommandPool)
{
   VkResult result;

   struct terakan_device * const device = terakan_device_from_handle(deviceHandle);

   struct terakan_vk_command_pool * const command_pool =
      vk_alloc2(&device->vk.alloc, pAllocator, sizeof(struct terakan_vk_command_pool),
                alignof(struct terakan_vk_command_pool), VK_SYSTEM_ALLOCATION_SCOPE_OBJECT);
   if (command_pool == NULL) {
      return vk_error(device, VK_ERROR_OUT_OF_HOST_MEMORY);
   }

   result = vk_command_pool_init(&device->vk, &command_pool->vk, pCreateInfo, pAllocator);
   if (result != VK_SUCCESS) {
      vk_free2(&device->vk.alloc, pAllocator, command_pool);
      return result;
   }

   terakan_command_pool_init(&command_pool->core, device, &command_pool->vk.alloc,
                             terakan_vk_command_buffer_set_core_error);

   *pCommandPool = terakan_vk_command_pool_to_handle(command_pool);
   return VK_SUCCESS;
}

VKAPI_ATTR VkResult VKAPI_CALL
terakan_vk_EndCommandBuffer(VkCommandBuffer const commandBuffer)
{
   struct terakan_vk_command_buffer * const command_buffer =
      terakan_vk_command_buffer_from_handle(commandBuffer);

   terakan_command_buffer_end(&command_buffer->core);

   return vk_command_buffer_end(&command_buffer->vk);
}

VKAPI_ATTR VkResult VKAPI_CALL
terakan_vk_BeginCommandBuffer(VkCommandBuffer const commandBuffer,
                              VkCommandBufferBeginInfo const * const pBeginInfo)
{
   struct terakan_vk_command_buffer * const command_buffer =
      terakan_vk_command_buffer_from_handle(commandBuffer);

   vk_command_buffer_begin(&command_buffer->vk, pBeginInfo);

   /* Make the graphics state fully dynamic initially, as expected when drawing with shader objects,
    * because a pipeline object hasn't been bound yet.
    */
   BITSET_ONES(command_buffer->graphics_state_is_dynamic);

   /* No render pass instance yet, which not only what is done within one looks at: also barriers and
    * queries do. What was recorded before may have been given up within one.
    */
   command_buffer->color_resolve_.attachments = 0;
   command_buffer->multiview_.view_mask = 0;
   command_buffer->multiview_.binding_views = false;
   command_buffer->multiview_.color_attachments = 0;
   command_buffer->multiview_.depth_stencil_bo = NULL;
   command_buffer->depth_drawn_apart_.image = NULL;

   terakan_command_buffer_begin(&command_buffer->core);

   /* `terakan_command_buffer_begin` may fail, check the result. */
   return vk_command_buffer_get_record_result(&command_buffer->vk);
}

static void
terakan_vk_command_buffer_reset(struct vk_command_buffer * const command_buffer_base,
                                UNUSED VkCommandBufferResetFlags const flags)
{
   struct terakan_vk_command_buffer * const command_buffer =
      container_of(command_buffer_base, struct terakan_vk_command_buffer, vk);

   vk_command_buffer_reset(&command_buffer->vk);

   terakan_command_buffer_release_resources(&command_buffer->core);
}

static void
terakan_vk_command_buffer_destroy(struct vk_command_buffer * const command_buffer_base)
{
   struct terakan_vk_command_buffer * const command_buffer =
      container_of(command_buffer_base, struct terakan_vk_command_buffer, vk);

   terakan_command_buffer_finish(&command_buffer->core);

   vk_command_buffer_finish(&command_buffer->vk);

   vk_free(&command_buffer->vk.pool->alloc, command_buffer);
}

static VkResult
terakan_vk_command_buffer_create(struct vk_command_pool * const command_pool,
                                 VkCommandBufferLevel const level,
                                 struct vk_command_buffer ** const command_buffer_out)
{
   VkResult result;

   struct terakan_vk_command_buffer * const command_buffer =
      vk_alloc(&command_pool->alloc, sizeof(struct terakan_vk_command_buffer),
               alignof(struct terakan_vk_command_buffer), VK_SYSTEM_ALLOCATION_SCOPE_OBJECT);
   if (command_buffer == NULL) {
      return vk_error(command_pool->base.device, VK_ERROR_OUT_OF_HOST_MEMORY);
   }

   struct vk_command_buffer_init_params command_buffer_init_params = {
      .pool = command_pool,
      .ops = &terakan_vk_command_buffer_ops,
      .level = level,
      .needs_cmd_queue = level == VK_COMMAND_BUFFER_LEVEL_SECONDARY,
   };
   result = vk_command_buffer_init_with_params(&command_buffer->vk, &command_buffer_init_params);
   if (result != VK_SUCCESS) {
      vk_free(&command_pool->alloc, command_buffer);
      return result;
   }

   command_buffer->vk.dynamic_graphics_state.vi = &command_buffer->dynamic_vertex_input_;
   command_buffer->vk.dynamic_graphics_state.ms.sample_locations =
      &command_buffer->dynamic_sample_locations_;

   terakan_command_buffer_init(
      &command_buffer->core, &container_of(command_pool, struct terakan_vk_command_pool, vk)->core);

   *command_buffer_out = &command_buffer->vk;
   return VK_SUCCESS;
}

struct vk_command_buffer_ops const terakan_vk_command_buffer_ops = {
   .create = terakan_vk_command_buffer_create,
   .reset = terakan_vk_command_buffer_reset,
   .destroy = terakan_vk_command_buffer_destroy,
};
