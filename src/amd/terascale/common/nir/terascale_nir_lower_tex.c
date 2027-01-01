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

#include "terascale_nir.h"

#include "util/macros.h"
#include "nir_builder.h"
#include "nir_builtin_builder.h"

#include <assert.h>
#include <stdbool.h>
#include <stddef.h>

static bool
terascale_nir_lower_txb_to_txd_instr(nir_builder * const builder, nir_tex_instr * const tex,
                                     UNUSED void * const callback_data)
{
   if (tex->op != nir_texop_txb) {
      return false;
   }

   builder->cursor = nir_before_instr(&tex->instr);

   nir_def * const derivative_scale = nir_fexp2(builder, nir_steal_tex_src(tex, nir_tex_src_bias));

   nir_def * coord = nir_get_tex_src(tex, nir_tex_src_coord);
   if (tex->is_array) {
      assert(!tex->array_is_lowered_cube);
      coord = nir_trim_vector(builder, coord, coord->num_components - 1u);
   }

   nir_tex_instr_add_src(tex, nir_tex_src_ddx,
                         nir_fmul(builder, nir_ddx_coarse(builder, coord), derivative_scale));
   nir_tex_instr_add_src(tex, nir_tex_src_ddy,
                         nir_fmul(builder, nir_ddy_coarse(builder, coord), derivative_scale));

   tex->op = nir_texop_txd;

   return true;
}

bool
terascale_nir_lower_txb_to_txd(nir_shader * const shader)
{
   return nir_shader_tex_pass(shader, terascale_nir_lower_txb_to_txd_instr,
                              nir_metadata_control_flow, NULL);
}

/* There is no operand for the minimum LOD in the hardware. But the LOD is the binary logarithm of the
 * longer of the two derivatives in texels, plus the bias of the sampler, and with anisotropic
 * filtering, it's as low as that of the minor axis of the ellipse that they give (tested on Whistler;
 * Vulkan lets it be the shorter derivative instead). So with neither the longer derivative nor the
 * minor axis shorter than what gives the minimum LOD, after that bias, the LOD isn't below it. Where
 * it wasn't, nothing changes.
 *
 * Cube map coordinates and derivatives must already be those within the face.
 */
static void
terascale_nir_lower_txd_min_lod(nir_builder * const builder, nir_tex_instr * const tex)
{
   assert(tex->op == nir_texop_txd);

   nir_def * const min_lod = nir_steal_tex_src(tex, nir_tex_src_min_lod);
   /* This moves the cursor to before the instruction. */
   nir_def * size = nir_i2f32(builder, nir_get_texture_size(builder, tex));
   nir_def * const sampler_bias =
      nir_build_texture_query(builder, tex, nir_texop_lod_bias, 1, nir_type_float32, false, false);

   /* No image has more levels than 15. */
   nir_def * const min_length = nir_fexp2(
      builder, nir_fsub(builder, nir_fmin(builder, min_lod, nir_imm_float(builder, 15.0f)),
                        sampler_bias));
   nir_def * const min_length_squared = nir_fmul(builder, min_length, min_length);
   nir_def * const zero = nir_imm_float(builder, 0.0f);

   int const src_indices[2] = {
      nir_tex_instr_src_index(tex, nir_tex_src_ddx),
      nir_tex_instr_src_index(tex, nir_tex_src_ddy),
   };
   assert(src_indices[0] >= 0 && src_indices[1] >= 0);
   unsigned const derivative_components = tex->src[src_indices[0]].src.ssa->num_components;
   /* The third one of cube map derivatives is 0. */
   unsigned const component_count =
      tex->sampler_dim == GLSL_SAMPLER_DIM_CUBE ? 2u : derivative_components;
   size = nir_trim_vector(builder, size, component_count);

   nir_def * derivatives[2];
   nir_def * texels[2];
   nir_def * lengths_squared[2];
   for (unsigned screen_axis = 0; screen_axis < 2; ++screen_axis) {
      derivatives[screen_axis] = nir_trim_vector(
         builder, tex->src[src_indices[screen_axis]].src.ssa, component_count);
      texels[screen_axis] = nir_fmul(builder, derivatives[screen_axis], size);
      lengths_squared[screen_axis] =
         nir_fdot(builder, texels[screen_axis], texels[screen_axis]);
   }

   nir_def * results[2];
   if (component_count == 2) {
      nir_def * const y_is_longer = nir_flt(builder, lengths_squared[0], lengths_squared[1]);
      nir_def * const longer = nir_bcsel(builder, y_is_longer, texels[1], texels[0]);
      nir_def * const longer_squared =
         nir_bcsel(builder, y_is_longer, lengths_squared[1], lengths_squared[0]);

      /* One that is too short may be 0, without a direction. */
      nir_def * const is_longer_short = nir_flt(builder, longer_squared, min_length_squared);
      nir_def * const new_longer =
         nir_bcsel(builder, is_longer_short, nir_vec2(builder, min_length, zero), longer);
      nir_def * const new_longer_squared = nir_fmax(builder, longer_squared, min_length_squared);

      /* The product of the axes is the area of the parallelogram, and the sum of their squares is
       * that of the lengths of the derivatives. So the squares are the roots of
       *    x * x - sum * x + area * area
       * and the lesser one is below the squared minimum if that is between them, where this is
       * negative, or above their mean.
       */
      nir_def * const area =
         nir_fsub(builder,
                  nir_fmul(builder, nir_channel(builder, texels[0], 0),
                           nir_channel(builder, texels[1], 1)),
                  nir_fmul(builder, nir_channel(builder, texels[0], 1),
                           nir_channel(builder, texels[1], 0)));
      nir_def * const sum = nir_fadd(builder, lengths_squared[0], lengths_squared[1]);
      nir_def * const is_minor_short = nir_ior(
         builder,
         nir_flt(builder, sum, nir_fadd(builder, min_length_squared, min_length_squared)),
         nir_flt(builder, nir_fmul(builder, area, area),
                 nir_fmul(builder, min_length_squared,
                          nir_fsub(builder, sum, min_length_squared))));
      /* At right angles to the longer one, for the minor axis to be just the minimum. */
      nir_def * const new_shorter = nir_fmul(
         builder,
         nir_vec2(builder, nir_fneg(builder, nir_channel(builder, new_longer, 1)),
                  nir_channel(builder, new_longer, 0)),
         nir_fmul(builder, min_length, nir_frsq(builder, new_longer_squared)));

      for (unsigned screen_axis = 0; screen_axis < 2; ++screen_axis) {
         nir_def * const is_this_longer =
            screen_axis ? y_is_longer : nir_inot(builder, y_is_longer);
         results[screen_axis] = nir_bcsel(
            builder, nir_bcsel(builder, is_this_longer, is_longer_short, is_minor_short),
            nir_fdiv(builder, nir_bcsel(builder, is_this_longer, new_longer, new_shorter), size),
            derivatives[screen_axis]);
      }
   } else {
      /* No anisotropic filtering: only the lengths matter. */
      for (unsigned screen_axis = 0; screen_axis < 2; ++screen_axis) {
         nir_def * replacement[3] = {zero, zero, zero};
         unsigned const replacement_component = MIN2(screen_axis, component_count - 1u);
         replacement[replacement_component] =
            nir_fdiv(builder, min_length, nir_channel(builder, size, replacement_component));
         results[screen_axis] = nir_bcsel(
            builder, nir_flt(builder, lengths_squared[screen_axis], min_length_squared),
            nir_vec(builder, replacement, component_count), derivatives[screen_axis]);
      }
   }

   for (unsigned screen_axis = 0; screen_axis < 2; ++screen_axis) {
      nir_src_rewrite(&tex->src[src_indices[screen_axis]].src,
                      nir_pad_vector_imm_int(builder, results[screen_axis], 0,
                                             derivative_components));
   }
}

static bool
terascale_nir_lower_tex_instr(nir_builder * const builder, nir_tex_instr * const tex,
                              UNUSED void * const callback_data)
{
   bool progress = false;

   builder->cursor = nir_before_instr(&tex->instr);

   assert(tex->op != nir_texop_txb &&
          "Texture sampling with LOD biasing must be lowered to partial derivative exponent "
          "biasing before transforming cube map coordinates to 2D");
   if (tex->op == nir_texop_tex || tex->op == nir_texop_txl || tex->op == nir_texop_txd ||
       tex->op == nir_texop_lod || tex->op == nir_texop_tg4) {
      int const tex_coord_src_index = nir_tex_instr_src_index(tex, nir_tex_src_coord);
      assert(tex_coord_src_index >= 0);

      if (tex->op == nir_texop_tex && nir_tex_instr_src_index(tex, nir_tex_src_min_lod) >= 0) {
         /* The minimum is applied to the derivatives. */
         progress = true;
         nir_def * coord = tex->src[tex_coord_src_index].src.ssa;
         if (tex->is_array) {
            coord = nir_trim_vector(builder, coord, coord->num_components - 1u);
         }
         bool const has_derivatives = nir_shader_supports_implicit_lod(builder->shader);
         nir_def * const zero = nir_imm_zero(builder, coord->num_components, 32);
         nir_tex_instr_add_src(tex, nir_tex_src_ddx,
                               has_derivatives ? nir_ddx_coarse(builder, coord) : zero);
         nir_tex_instr_add_src(tex, nir_tex_src_ddy,
                               has_derivatives ? nir_ddy_coarse(builder, coord) : zero);
         tex->op = nir_texop_txd;
      }

      /* (adding sources moves them) */
      nir_src * const tex_coord_src = &tex->src[tex_coord_src_index].src;

      if (tex->is_array && tex->op != nir_texop_lod) {
         progress = true;

         /* According to testing on Barts, Turks and Devastator, in the hardware, array texture
          * sampling implicitly uses `Z_FILTER = POINT`, but the layer is selected as if Z was a
          * regular texture coordinate, first converted to fixed-point respecting `TRUNCATE_COORD`,
          * and then floored. Vulkan specifies that the layer is rounded to the nearest even.
          */
         unsigned const array_layer_component = tex_coord_src->ssa->num_components - 1u;
         nir_src_rewrite(
            tex_coord_src,
            nir_vector_insert_imm(builder, tex_coord_src->ssa,
                                  nir_fround_even(builder, nir_channel(builder, tex_coord_src->ssa,
                                                                       array_layer_component)),
                                  array_layer_component));
      }

      if (tex->sampler_dim == GLSL_SAMPLER_DIM_CUBE) {
         progress = true;

         /* The hardware accepts 2D ST coordinates within the primary face in the 1...2 range in XY,
          * and `cube index in the array * 8 + face` as floating-point in Z.
          *
          * The `cube_amd` ALU operation, which corresponds to the hardware `CUBE` instruction,
          * provides {t, s, major axis * 2, face}.
          *
          * The 2D coordinates used for sampling in the hardware are therefore
          * `cube.yx / abs(cube.z) + 1.5`.
          */

         static unsigned const swizzle_xyz[3] = {0, 1, 2};
         nir_def * const cube_tc_sc_ma2_face =
            nir_cube_amd(builder, nir_swizzle(builder, tex_coord_src->ssa, swizzle_xyz, 3));

         nir_def * const cube_sc = nir_channel(builder, cube_tc_sc_ma2_face, 1);
         nir_def * const cube_tc = nir_channel(builder, cube_tc_sc_ma2_face, 0);

         nir_def * const cube_ma2 = nir_channel(builder, cube_tc_sc_ma2_face, 2);
         nir_def * const cube_ma2_abs = nir_fabs(builder, cube_ma2);
         nir_def * const cube_ma2_abs_rcp = nir_frcp(builder, cube_ma2_abs);

         nir_def * const cube_face = nir_channel(builder, cube_tc_sc_ma2_face, 3);

         nir_def * const cube_2d_coord_origin = nir_imm_float(builder, 1.5f);
         nir_def * cube_2d_coord_components[3] = {
            nir_fmad(builder, cube_sc, cube_ma2_abs_rcp, cube_2d_coord_origin),
            nir_fmad(builder, cube_tc, cube_ma2_abs_rcp, cube_2d_coord_origin),
            cube_face,
         };

         if (tex->is_array) {
            nir_def * cube_array_layer = nir_channel(builder, tex_coord_src->ssa, 3);
            {
               /* The hardware clamps the array layer, however, it accepts both the layer and the
                * face as `(8.0 * layer) + face`. With this encoding, a 32-bit floating-point number
                * can represent the face index exactly only for layers in the [-(2^21), 2^21) range.
                * Clamp to an even more precise upper bound, which is the last cube array layer for
                * the largest 2D array layer count supported by hardware texture sampling.
                * Also, the hardware array layer clamping doesn't work correctly for negative layer
                * indices.
                */
               uint32_t const old_fp_math_ctrl = builder->fp_math_ctrl;
               builder->fp_math_ctrl |= nir_fp_preserve_inf;
               cube_array_layer =
                  nir_fclamp(builder, cube_array_layer, nir_imm_float(builder, 0.0f),
                             nir_imm_float(builder, (float)((1 << 13) / 6 - 1)));
               builder->fp_math_ctrl = old_fp_math_ctrl;
            }
            cube_2d_coord_components[2] =
               nir_fmad(builder, cube_array_layer, nir_imm_float(builder, 8.0f),
                        cube_2d_coord_components[2]);
            tex->coord_components = 3;
            tex->array_is_lowered_cube = true;
         }

         nir_src_rewrite(tex_coord_src, nir_vec(builder, cube_2d_coord_components, 3));

         if (tex->op == nir_texop_txd) {
            /* Section 7.18.11 "LOD Calculations" of the Direct3D 11.3 Functional Specification
             * says:
             *
             *     "If the current texture is a TextureCube, transform the partial derivative
             *     vectors into the space of the primary TextureCube face as follows:
             *
             *     - Using TC, determine which component is of the largest magnitude, as when
             *       calculating the texel location(7.18.7). If any of the components are
             *       equivalent, precedence is as follows: Z, Y, X. The absolute value of this will
             *       be referred to as AxisMajor.
             *     - select and mirror the minor axes of TC as defined by the TextureCube coordinate
             *       space to generate TC'.uv
             *     - select and mirror the minor axes of the partial derivative vectors as defined
             *       by the TextureCube coordinate space, generating 2 new partial derivative
             *       vectors dX'.uv & dY'.uv.
             *     - Suppose DerivativeMajorX and DerivativeMajorY are the major axis component of
             *       the original partial derivative vectors.
             *     - Calculate 2 new dX and dY vectors for future calculations as follows:
             *           dX.uv = (AxisMajor*dX'.uv - TC'.uv*DerivativeMajorX)/(AxisMajor*AxisMajor)
             *           dY.uv = (AxisMajor*dY'.uv - TC'.uv*DerivativeMajorY)/(AxisMajor*AxisMajor)
             *
             *     Scale the derivatives by the texture size at largest mipmap:
             *
             *     if (IsTextureCube)
             *     {
             *         // multiplying by 0.5f to adjust for TextureCube coordinate system
             *         dX.uvw = 0.5f * dX.uvw * [NumTexelsAlongCubeSide,NumTexelsAlongCubeSide,0];
             *         dY.uvw = 0.5f * dY.uvw * [NumTexelsAlongCubeSide,NumTexelsAlongCubeSide,0];
             *     }
             *     else // [...]"
             *
             * Section "Cube Map Derivative Transformation" of the Vulkan 1.4.360 specification
             * defines the derivative calculation the same way, and AMD's LLPC implements this
             * formula in `ImageBuilder`.
             *
             * With `cube_amd` returning the major axis times 2, the calculation, including the
             * final multiplication by 0.5, can be written as:
             *     (AxisMajorX2 * d' - TC' * DerivativeMajor * 2) / (AxisMajorX2 * AxisMajorX2)
             *
             * Note that `AxisMajorX2` is specifically the absolute value - that is, `abs(cube.z)`.
             *
             * `DerivativeMajor` is signed, however, but it's negated if the major axis is negative
             * (see the "Cube Map Derivative Selection" table in the Vulkan specification).
             */

            int const cube_d_indices[2] = {
               nir_tex_instr_src_index(tex, nir_tex_src_ddx),
               nir_tex_instr_src_index(tex, nir_tex_src_ddy),
            };
            nir_src * cube_d[2];
            for (unsigned screen_axis = 0; screen_axis < 2; ++screen_axis) {
               int const cube_d_index = cube_d_indices[screen_axis];
               assert(cube_d_index >= 0);
               cube_d[screen_axis] = &tex->src[cube_d_index].src;
            }

            nir_def * cube_dxyz[3];
            for (unsigned cube_axis = 0; cube_axis < 3; ++cube_axis) {
               cube_dxyz[cube_axis] =
                  nir_vec2(builder, nir_channel(builder, cube_d[0]->ssa, cube_axis),
                           nir_channel(builder, cube_d[1]->ssa, cube_axis));
            }

            /* Major axis is Z:
             *    s = z >= 0 ? +x : -x
             *    t = -y
             * Major axis is Y:
             *    s = +x
             *    t = y >= 0 ? +z : -z
             * Major axis is X:
             *    s = x >= 0 ? -z : +z
             *    t = -y
             */

            /* Independent operations. */

            /* -2.5 or -1.5 when the major axis is X (value < 0 for X or +Y).
             * -0.5 or +0.5 when the major axis is Y (absolute value < 1 for Y).
             * +1.5 or +2.5 when the major axis is Z (value > 0 for Z or -Y).
             */
            nir_def * const cube_face_minus_2p5 = nir_fadd_imm(builder, cube_face, -2.5);
            nir_def * const cube_ds_for_ma_z =
               nir_fcsel_ge(builder, cube_ma2, cube_dxyz[0], nir_fneg(builder, cube_dxyz[0]));
            nir_def * const cube_dt_for_ma_y_and_neg_ds_for_ma_x =
               nir_fcsel_ge(builder, cube_ma2, cube_dxyz[2], nir_fneg(builder, cube_dxyz[2]));

            /* `cube_face_minus_2p5` and previous selection dependencies. */

            /* 1.0 is an inline constant in the ISA (0.5 also is, but an allowance of 1.0 may be
             * safer with respect to optimizations).
             */
            nir_def * const cube_ma_is_y =
               nir_flt_imm(builder, nir_fabs(builder, cube_face_minus_2p5), 1.0);
            nir_def * const cube_ds_for_ma_zx =
               nir_fcsel_gt(builder, cube_face_minus_2p5, cube_ds_for_ma_z,
                            nir_fneg(builder, cube_dt_for_ma_y_and_neg_ds_for_ma_x));
            nir_def * const cube_dma_for_ma_zx =
               nir_fcsel_gt(builder, cube_face_minus_2p5, cube_dxyz[2], cube_dxyz[0]);

            /* `cube_ma_is_y` and previous selection dependencies. */

            nir_def * const cube_ds =
               nir_bcsel(builder, cube_ma_is_y, cube_dxyz[0], cube_ds_for_ma_zx);
            nir_def * const cube_dt =
               nir_bcsel(builder, cube_ma_is_y, cube_dt_for_ma_y_and_neg_ds_for_ma_x,
                         nir_fneg(builder, cube_dxyz[1]));
            nir_def * const cube_dma =
               nir_bcsel(builder, cube_ma_is_y, cube_dxyz[1], cube_dma_for_ma_zx);

            /* Calculate the derivatives given the vectors in the major axis coordinate space. */

            /* Multiplication by 2 can be done via the hardware ALU instruction output modifier. */
            nir_def * const cube_dma2_towards_ma_sign = nir_fmul_imm(
               builder, nir_fcsel_ge(builder, cube_ma2, cube_dma, nir_fneg(builder, cube_dma)),
               2.0);

            static unsigned const swizzle_yxyx[4] = {1, 0, 1, 0};
            static unsigned const swizzle_xxyy[4] = {0, 0, 1, 1};
            nir_def * const cube_ddh_ddv_2d = nir_fmul(
               builder,
               nir_fmad(builder, cube_ma2_abs,
                        nir_vec4(builder, nir_channel(builder, cube_ds, 0),
                                 nir_channel(builder, cube_dt, 0), nir_channel(builder, cube_ds, 1),
                                 nir_channel(builder, cube_dt, 1)),
                        nir_fmul(builder,
                                 nir_fneg(builder, nir_swizzle(builder, cube_tc_sc_ma2_face,
                                                               swizzle_yxyx, 4)),
                                 nir_swizzle(builder, cube_dma2_towards_ma_sign, swizzle_xxyy, 4))),
               nir_fmul(builder, cube_ma2_abs_rcp, cube_ma2_abs_rcp));

            nir_def * const cube_zero = nir_imm_zero(builder, 1, 32);
            for (unsigned screen_axis = 0; screen_axis < 2; ++screen_axis) {
               nir_src_rewrite(
                  cube_d[screen_axis],
                  nir_vec3(builder, nir_channel(builder, cube_ddh_ddv_2d, 2u * screen_axis),
                           nir_channel(builder, cube_ddh_ddv_2d, 2u * screen_axis + 1u),
                           cube_zero));
            }
         }
      }

      if (tex->op == nir_texop_txd && nir_tex_instr_src_index(tex, nir_tex_src_min_lod) >= 0) {
         progress = true;
         terascale_nir_lower_txd_min_lod(builder, tex);
      }

      if (tex->op == nir_texop_tg4 &&
          nir_alu_type_get_base_type(tex->dest_type) != nir_type_float) {
         progress = true;

         /* The hardware forces point filtering for integer formats, and then gathers the footprint
          * starting from the texel containing the coordinates, rather than from the one that linear
          * filtering would start from, which is half a texel before them. In the 1...2 range within
          * the face, a cube map texel has the same size as in the 0...1 range.
          *
          * However, with point filtering, the hardware doesn't gather across the edges of cube map
          * faces, so within half a texel of them, some texels are still wrong.
          */
         nir_def * const half_texel =
            nir_fmul_imm(builder,
                         nir_frcp(builder, nir_i2f32(builder, nir_get_texture_size(builder, tex))),
                         0.5);
         /* `nir_get_texture_size` moves the cursor to the same place, before the instruction. */
         nir_def * shifted = tex_coord_src->ssa;
         unsigned const shifted_components = tex->sampler_dim == GLSL_SAMPLER_DIM_1D ? 1u : 2u;
         for (unsigned component = 0; component < shifted_components; ++component) {
            shifted = nir_vector_insert_imm(
               builder, shifted,
               nir_fsub(builder, nir_channel(builder, shifted, component),
                        nir_channel(builder, half_texel, component)),
               component);
         }
         nir_src_rewrite(tex_coord_src, shifted);
      }
   }

   return progress;
}

bool
terascale_nir_lower_tex(nir_shader * const shader)
{
   return nir_shader_tex_pass(shader, terascale_nir_lower_tex_instr, nir_metadata_control_flow,
                              NULL);
}
