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

#ifndef TERAKAN_VK_FORMAT_H
#define TERAKAN_VK_FORMAT_H

#include "amd/terascale/common/terascale_format.h"

#include <assert.h>
#include <vulkan/vulkan_core.h>

#ifdef __cplusplus
extern "C" {
#endif

static inline enum terascale_swizzle
terakan_vk_format_component_swizzle_non_identity_to_hw(VkComponentSwizzle const component_swizzle)
{
   assert(component_swizzle != VK_COMPONENT_SWIZZLE_IDENTITY &&
          "Identity component swizzle must be resolved before translation");
   switch (component_swizzle) {
   case VK_COMPONENT_SWIZZLE_R:
      return TERASCALE_SWIZZLE_X;
   case VK_COMPONENT_SWIZZLE_G:
      return TERASCALE_SWIZZLE_Y;
   case VK_COMPONENT_SWIZZLE_B:
      return TERASCALE_SWIZZLE_Z;
   case VK_COMPONENT_SWIZZLE_A:
      return TERASCALE_SWIZZLE_W;
   case VK_COMPONENT_SWIZZLE_ONE:
      return TERASCALE_SWIZZLE_1;
   default:
      return TERASCALE_SWIZZLE_0;
   }
}

#ifdef __cplusplus
}
#endif

#endif /* TERAKAN_VK_FORMAT_H */
