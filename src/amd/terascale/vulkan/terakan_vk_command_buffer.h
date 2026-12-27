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

#include "util/bitset.h"
#include "vk_command_buffer.h"
#include "vk_command_pool.h"

#ifdef __cplusplus
extern "C" {
#endif

struct terakan_vk_command_pool {
   struct vk_command_pool vk;

   struct terakan_command_pool core;
};

VK_DEFINE_NONDISP_HANDLE_CASTS(terakan_vk_command_pool, vk.base, VkCommandPool,
                               VK_OBJECT_TYPE_COMMAND_POOL)

struct terakan_vk_command_buffer {
   struct vk_command_buffer vk;

   /* Needed by `vk.dynamic_graphics_state`. */
   struct vk_vertex_input_state dynamic_vertex_input_;
   struct vk_sample_locations_state dynamic_sample_locations_;

   BITSET_DECLARE(graphics_state_is_dynamic, MESA_VK_DYNAMIC_GRAPHICS_STATE_ENUM_MAX);

   struct terakan_command_buffer core;
};

VK_DEFINE_HANDLE_CASTS(terakan_vk_command_buffer, vk.base, VkCommandBuffer,
                       VK_OBJECT_TYPE_COMMAND_BUFFER)

extern struct vk_command_buffer_ops const terakan_vk_command_buffer_ops;

#ifdef __cplusplus
}
#endif

#endif /* TERAKAN_VK_COMMAND_BUFFER_H */
