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

#ifndef TERAKAN_RESULT_H
#define TERAKAN_RESULT_H

#ifdef __cplusplus
extern "C" {
#endif

enum terakan_result {
   TERAKAN_RESULT_COMMON_SUCCESS,

   TERAKAN_RESULT_COMMON_ERROR_OUT_OF_HOST_MEMORY,
   TERAKAN_RESULT_COMMON_ERROR_OUT_OF_DEVICE_MEMORY,
   TERAKAN_RESULT_COMMON_ERROR_UNKNOWN,
};

/* The common results can be produced by most Vulkan functions, and therefore generally can be
 * translated and returned in Vulkan without additional filtering.
 */
typedef enum terakan_result terakan_result_common;

#ifdef __cplusplus
}
#endif

#endif /* TERAKAN_RESULT_H */
