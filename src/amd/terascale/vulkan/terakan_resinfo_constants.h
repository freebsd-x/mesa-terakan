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

#ifndef TERAKAN_RESINFO_CONSTANTS_H
#define TERAKAN_RESINFO_CONSTANTS_H

#include "terakan_bo.h"
#include "terakan_descriptor.h"

#include "compiler/shader_enums.h"
#include "util/bitscan.h"
#include "util/bitset.h"
#include "util/macros.h"

#include <assert.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* The layout of the constants of textures. */
#define TERAKAN_RESINFO_CONSTANTS_TEXTURE_CUBE_ELEMENTS_MASK 0xFFFFu
/* One bit for each component of the view. Gathering returns texels for these, not the constants. */
#define TERAKAN_RESINFO_CONSTANTS_TEXTURE_ZERO_SHIFT 16
#define TERAKAN_RESINFO_CONSTANTS_TEXTURE_ONE_SHIFT  20

struct terakan_resinfo_constants_usage {
   /* Not 0 if the vertex shader reads the base instance (`gl_InstanceIndex` is the 0-based
    * instance index, which is what the hardware gives, plus it). It is then constant dword 0, and
    * the constants below come after it.
    */
   uint32_t base_instance;

   /* Not 0 if the shader reads `gl_ViewIndex`: the view being drawn is then the next constant
    * dword (multiview is one draw for each view, see `terakan_vk_command_buffer_bind_view`).
    */
   uint32_t view_index;

   /* Not 0 if the compute shader reads `gl_NumWorkGroups`: the three group counts of the dispatch
    * are then the next three constant dwords.
    */
   uint32_t num_workgroups;

   /* The hardware samplers whose LOD bias the shader needs, as it takes part in what a minimum LOD in
    * the shader is compared with. Each has a constant dword, a floating-point number, after those
    * above.
    */
   uint32_t sampler_lod_biases;

   /* For buffers, the constant is the size. For textures, it consists of the cube count and the
    * components of the view that are constant (`TERAKAN_RESINFO_CONSTANTS_TEXTURE_*`).
    *
    * Constant dword indices are counts of bits in `cube_elements_or_buffer_size_for_mutable_srvs`
    * set prior to the bit for the given index of the SRV in the mutable SRV range.
    */
   BITSET_DECLARE(cube_elements_or_buffer_size_for_mutable_srvs,
                  TERAKAN_SRV_RANGE_MUTABLE_MAX_COUNT_NON_PIXEL_OR_PIXEL);
};

struct terakan_resinfo_constants_state_stage {
   struct terakan_resinfo_constants_usage usage;

   uint8_t dwords_written;

   struct terakan_bo const * bo;
   uint64_t va;
};

struct terakan_resinfo_constants_state {
   uint8_t stages_using_resinfo_constants_;

   /* The fields for a given stage are ignored when applying the state if the bit for the stage is
    * not set in `stages_using_resinfo_constants_`.
    */

   uint8_t up_to_date_bound_to_stages_;

   /* Of the draw being made, for vertex shaders with `base_instance` in their usage. */
   uint32_t base_instance_;

   /* Of the view being drawn, for shaders with `view_index` in their usage. */
   uint32_t view_index_;

   /* Of the dispatch being made, for compute shaders with `num_workgroups` in their usage. */
   uint32_t num_workgroups_[3];

   struct terakan_resinfo_constants_state_stage stages_[MESA_SHADER_COMPUTE + 1];

   uint32_t written_constants_[MESA_SHADER_COMPUTE + 1]
                              [5 + TERAKAN_SAMPLER_HW_COUNT_PER_STAGE +
                               TERAKAN_SRV_RANGE_MUTABLE_MAX_COUNT_NON_PIXEL_OR_PIXEL];
};

/* Pass a NULL usage to disable the resource info constants for the stage completely. */
static inline void
terakan_resinfo_constants_set_usage(struct terakan_resinfo_constants_state * const state,
                                    mesa_shader_stage const stage_index,
                                    struct terakan_resinfo_constants_usage const * const usage)
{
   assert((size_t)stage_index < ARRAY_SIZE(state->stages_));
   uint8_t const stage_bit = BITFIELD_BIT(stage_index);
   if (usage == NULL) {
      state->stages_using_resinfo_constants_ &= ~stage_bit;
      return;
   }
   state->stages_using_resinfo_constants_ |= stage_bit;
   state->stages_[stage_index].usage = *usage;
}

static inline void
terakan_resinfo_constants_set_unbound_to_stage(struct terakan_resinfo_constants_state * const state,
                                               mesa_shader_stage const stage)
{
   state->up_to_date_bound_to_stages_ &= ~BITFIELD_BIT(stage);
}

static inline void
terakan_resinfo_constants_set_base_instance(struct terakan_resinfo_constants_state * const state,
                                            uint32_t const base_instance)
{
   state->base_instance_ = base_instance;
}

static inline void
terakan_resinfo_constants_set_view_index(struct terakan_resinfo_constants_state * const state,
                                         uint32_t const view_index)
{
   state->view_index_ = view_index;
}

/* The constant dwords before those of the samplers. */
static inline uint8_t
terakan_resinfo_constants_usage_dwords_before_samplers(
   struct terakan_resinfo_constants_usage const * const usage)
{
   return (usage->base_instance ? 1 : 0) + (usage->view_index ? 1 : 0) +
          (usage->num_workgroups ? 3 : 0);
}

/* The constant dwords before those of the SRVs. */
static inline uint8_t
terakan_resinfo_constants_usage_leading_dwords(
   struct terakan_resinfo_constants_usage const * const usage)
{
   return terakan_resinfo_constants_usage_dwords_before_samplers(usage) +
          util_bitcount(usage->sampler_lod_biases);
}

/* For draws whose first instance the device reads from memory itself: before the constants are
 * applied, has the vertex stage's be written to memory of their own, and after the draw, has them
 * forgotten (what the device put in them is not known here).
 */
static inline void
terakan_resinfo_constants_renew_vertex(struct terakan_resinfo_constants_state * const state)
{
   state->stages_[MESA_SHADER_VERTEX].bo = NULL;
}

/* After applying: where the vertex stage's base instance (one dword) is to be written, if the
 * shader reads it. Returns whether it does.
 */
static inline bool
terakan_resinfo_constants_get_base_instance_destination(
   struct terakan_resinfo_constants_state const * const state,
   struct terakan_bo const ** const bo_out, uint64_t * const va_out)
{
   struct terakan_resinfo_constants_state_stage const * const stage =
      &state->stages_[MESA_SHADER_VERTEX];
   if (!(state->stages_using_resinfo_constants_ & BITFIELD_BIT(MESA_SHADER_VERTEX)) ||
       !stage->usage.base_instance || stage->bo == NULL) {
      return false;
   }
   *bo_out = stage->bo;
   *va_out = stage->va;
   return true;
}

static inline void
terakan_resinfo_constants_set_num_workgroups(struct terakan_resinfo_constants_state * const state,
                                             uint32_t const x, uint32_t const y,
                                             uint32_t const z)
{
   state->num_workgroups_[0] = x;
   state->num_workgroups_[1] = y;
   state->num_workgroups_[2] = z;
}

/* As `terakan_resinfo_constants_renew_vertex`, for dispatches whose group counts the device reads
 * from memory itself.
 */
static inline void
terakan_resinfo_constants_renew_compute(struct terakan_resinfo_constants_state * const state)
{
   state->stages_[MESA_SHADER_COMPUTE].bo = NULL;
}

/* After applying: where the compute stage's three group counts are to be written, if the shader
 * reads them. Returns whether it does.
 */
static inline bool
terakan_resinfo_constants_get_num_workgroups_destination(
   struct terakan_resinfo_constants_state const * const state,
   struct terakan_bo const ** const bo_out, uint64_t * const va_out)
{
   struct terakan_resinfo_constants_state_stage const * const stage =
      &state->stages_[MESA_SHADER_COMPUTE];
   if (!(state->stages_using_resinfo_constants_ & BITFIELD_BIT(MESA_SHADER_COMPUTE)) ||
       !stage->usage.num_workgroups || stage->bo == NULL) {
      return false;
   }
   *bo_out = stage->bo;
   *va_out = stage->va + sizeof(uint32_t) * ((stage->usage.base_instance ? 1 : 0) +
                                             (stage->usage.view_index ? 1 : 0));
   return true;
}

struct terakan_gfx_command_writer;

void terakan_resinfo_constants_apply(struct terakan_gfx_command_writer * command_writer,
                                     bool is_compute);

void terakan_resinfo_constants_reset(struct terakan_resinfo_constants_state * state);

#ifdef __cplusplus
}
#endif

#endif /* TERAKAN_RESINFO_CONSTANTS_H */
