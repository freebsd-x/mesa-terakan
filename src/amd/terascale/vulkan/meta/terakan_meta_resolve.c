/*
 * Copyright © 2026 The FreeBSD-X Project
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

/* Multisampled color image resolving, by itself and at the end of a render pass, by a pixel shader that
 * fetches every sample of the pixel and exports their average (or, for integer formats and
 * `VK_RESOLVE_MODE_SAMPLE_ZERO_BIT`, sample 0 alone).
 *
 * Multisampled color images have no FMask in Terakan, every sample is stored in full, so a sample
 * is fetched directly with `LD`, with its index in the W of the address (as the r600 Gallium
 * driver's `lower_txf_ms_direct` does it), and the array layer in Z.
 *
 * The hardware's own `CB_RESOLVE` mode of `CB_COLOR_CONTROL` would likely be faster, but whether it
 * averages correctly without an FMask isn't known to the author of this file, who had no way of
 * trying it: this path depends on nothing but fetching and arithmetic.
 *
 * Untested on hardware as of its writing.
 */

#include "terakan_meta_impl.h"

#include "terakan_barrier.h"
#include "terakan_vk_command_buffer.h"
#include "terakan_vk_entrypoints.h"
#include "terakan_vk_image.h"

#include "util/macros.h"
#include "vk_format.h"

#include <assert.h>

enum {
   /* In pixels, signed. */
   TERAKAN_META_RESOLVE_CONST_SRC_MINUS_DST_OFFSET_X,
   TERAKAN_META_RESOLVE_CONST_SRC_MINUS_DST_OFFSET_Y,

   TERAKAN_META_RESOLVE_CONSTS_COUNT,
};

/* R0 on entry (as in `terakan_meta_copy_image_ps`): XY - the fixed-point position, Z - the array
 * layer relative to the first one of the views (the instance index from
 * `terakan_meta_position_and_layer_from_index_vs`).
 *
 * First, the offset of the source from the destination is added to R0.XY. Then
 * the address of sample `i` (1 and up) is prepared in R`i`: R0.XYZ, and `i` in W. Sample 0 is
 * fetched from R0 with a zero W swizzle. Every sample is fetched to the register its address was
 * in.
 */

/* 2 instruction slots. Cycle 0: X = R0, Y = R0. */
#define TERAKAN_META_RESOLVE_OFFSET                                                                \
   TERAKAN_KCACHE_DWORD_WORD0_SRC1(0, TERAKAN_META_RESOLVE_CONST_SRC_MINUS_DST_OFFSET_X) |         \
      TERAKAN_SHADER_OP2(false, 0, 'X', ADD_INT, EG, 0, 'X', 0, 0, VEC_012),                       \
      TERAKAN_KCACHE_DWORD_WORD0_SRC1(0, TERAKAN_META_RESOLVE_CONST_SRC_MINUS_DST_OFFSET_Y) |      \
         TERAKAN_SHADER_OP2(true, 0, 'Y', ADD_INT, EG, 0, 'Y', 0, 0, VEC_012)
/* 4 instruction slots. Cycle 0: X = R0, Y = R0, Z = R0. */
#define TERAKAN_META_RESOLVE_ADDRESS_XYZ(i)                                                        \
   TERAKAN_SHADER_OP1(false, i, 'X', MOV, EG, 0, 'X', VEC_012),                                    \
      TERAKAN_SHADER_OP1(false, i, 'Y', MOV, EG, 0, 'Y', VEC_012),                                 \
      TERAKAN_SHADER_OP1(false, i, 'Z', MOV, EG, 0, 'Z', VEC_012)
#define TERAKAN_META_RESOLVE_ADDRESS_1                                                             \
   TERAKAN_META_RESOLVE_ADDRESS_XYZ(1),                                                            \
      TERAKAN_SHADER_OP1(true, 1, 'W', MOV, EG, V_SQ_ALU_SRC_1_INT, 0, VEC_012)
/* 5 instruction slots (the last one is the literal). */
#define TERAKAN_META_RESOLVE_ADDRESS(i)                                                            \
   TERAKAN_META_RESOLVE_ADDRESS_XYZ(i),                                                            \
      TERAKAN_SHADER_OP1(true, i, 'W', MOV, EG, V_SQ_ALU_SRC_LITERAL, 'X', VEC_012), (i), 0

/* 2 instruction slots (4 dwords). */
#define TERAKAN_META_RESOLVE_FETCH(i, src_sel_w)                                                   \
   (S_SQ_TEX_WORD0_TEX_INST(3) |                                                                   \
    S_SQ_TEX_WORD0_RESOURCE_ID(TERAKAN_SRV_RANGE_IMMEDIATE_CONSTANTS_OR_META_PRIMARY) |            \
    S_SQ_TEX_WORD0_SRC_GPR(i)),                                                                    \
      (S_SQ_TEX_WORD1_DST_GPR(i) | S_SQ_TEX_WORD1_DST_SEL_X(TERASCALE_SWIZZLE_X) |                 \
       S_SQ_TEX_WORD1_DST_SEL_Y(TERASCALE_SWIZZLE_Y) |                                             \
       S_SQ_TEX_WORD1_DST_SEL_Z(TERASCALE_SWIZZLE_Z) |                                             \
       S_SQ_TEX_WORD1_DST_SEL_W(TERASCALE_SWIZZLE_W)),                                             \
      (S_SQ_TEX_WORD2_SRC_SEL_X(TERASCALE_SWIZZLE_X) |                                             \
       S_SQ_TEX_WORD2_SRC_SEL_Y(TERASCALE_SWIZZLE_Y) |                                             \
       S_SQ_TEX_WORD2_SRC_SEL_Z(TERASCALE_SWIZZLE_Z) | S_SQ_TEX_WORD2_SRC_SEL_W(src_sel_w)),       \
      0
#define TERAKAN_META_RESOLVE_FETCH_0 TERAKAN_META_RESOLVE_FETCH(0, TERASCALE_SWIZZLE_0)
#define TERAKAN_META_RESOLVE_FETCH_I(i) TERAKAN_META_RESOLVE_FETCH(i, TERASCALE_SWIZZLE_W)

/* 4 instruction slots: R`a` = R`a` + R`b`.
 * Cycle 0: X = R`a`, Y = R`a`, Z = R`a`, W = R`a`.
 * Cycle 1: X = R`b`, Y = R`b`, Z = R`b`, W = R`b`.
 */
#define TERAKAN_META_RESOLVE_ADD(a, b)                                                             \
   TERAKAN_SHADER_OP2(false, a, 'X', ADD, EG, a, 'X', b, 'X', VEC_012),                            \
      TERAKAN_SHADER_OP2(false, a, 'Y', ADD, EG, a, 'Y', b, 'Y', VEC_012),                         \
      TERAKAN_SHADER_OP2(false, a, 'Z', ADD, EG, a, 'Z', b, 'Z', VEC_012),                         \
      TERAKAN_SHADER_OP2(true, a, 'W', ADD, EG, a, 'W', b, 'W', VEC_012)
/* 4 instruction slots: R0 = R0 * 0.5. */
#define TERAKAN_META_RESOLVE_HALVE                                                                 \
   TERAKAN_SHADER_OP2(false, 0, 'X', MUL_IEEE, EG, 0, 'X', V_SQ_ALU_SRC_0_5, 0, VEC_012),          \
      TERAKAN_SHADER_OP2(false, 0, 'Y', MUL_IEEE, EG, 0, 'Y', V_SQ_ALU_SRC_0_5, 0, VEC_012),       \
      TERAKAN_SHADER_OP2(false, 0, 'Z', MUL_IEEE, EG, 0, 'Z', V_SQ_ALU_SRC_0_5, 0, VEC_012),       \
      TERAKAN_SHADER_OP2(true, 0, 'W', MUL_IEEE, EG, 0, 'W', V_SQ_ALU_SRC_0_5, 0, VEC_012)
/* 5 instruction slots (the last one is the literal): R0 = R0 * literal (float bits). */
#define TERAKAN_META_RESOLVE_SCALE(literal_float_bits)                                             \
   TERAKAN_SHADER_OP2(false, 0, 'X', MUL_IEEE, EG, 0, 'X', V_SQ_ALU_SRC_LITERAL, 'X', VEC_012),    \
      TERAKAN_SHADER_OP2(false, 0, 'Y', MUL_IEEE, EG, 0, 'Y', V_SQ_ALU_SRC_LITERAL, 'X', VEC_012), \
      TERAKAN_SHADER_OP2(false, 0, 'Z', MUL_IEEE, EG, 0, 'Z', V_SQ_ALU_SRC_LITERAL, 'X', VEC_012), \
      TERAKAN_SHADER_OP2(true, 0, 'W', MUL_IEEE, EG, 0, 'W', V_SQ_ALU_SRC_LITERAL, 'X', VEC_012),  \
      (literal_float_bits), 0

/* Addresses are in instruction slots (qwords). The texture fetch clause must begin at an even one
 * (as in the other meta shaders).
 */
#define TERAKAN_META_RESOLVE_CF_ADDRESSES(alu_addr, alu_slots)                                     \
   S_SQ_CF_WORD0_ADDR(alu_addr) |                                                                  \
      S_SQ_CF_ALU_WORD0_KCACHE_BANK0(TERAKAN_KCACHE_BUFFER_PUSH_CONSTANTS) |                       \
      S_SQ_CF_ALU_WORD0_KCACHE_MODE0(V_SQ_CF_KCACHE_LOCK_1),                                       \
      S_SQ_CF_ALU_WORD1_KCACHE_ADDR0(                                                              \
         TERAKAN_KCACHE_DWORD_LINE(TERAKAN_META_RESOLVE_CONST_SRC_MINUS_DST_OFFSET_X)) |           \
         S_SQ_CF_ALU_WORD1_COUNT((alu_slots) - 1) | EG_V_SQ_CF_ALU_WORD1_SQ_CF_INST_ALU
#define TERAKAN_META_RESOLVE_CF_FETCHES(tex_addr, samples)                                         \
   S_SQ_CF_WORD0_ADDR(tex_addr), S_SQ_CF_WORD1_COUNT((samples) - 1) | S_SQ_CF_WORD1_BARRIER(true) |\
                                    EG_V_SQ_CF_WORD1_SQ_CF_INST_TEX
#define TERAKAN_META_RESOLVE_CF_AVERAGE(alu_addr, alu_slots)                                       \
   S_SQ_CF_WORD0_ADDR(alu_addr), S_SQ_CF_ALU_WORD1_COUNT((alu_slots) - 1) |                        \
                                    S_SQ_CF_ALU_WORD1_BARRIER(true) |                              \
                                    EG_V_SQ_CF_ALU_WORD1_SQ_CF_INST_ALU
#define TERAKAN_META_RESOLVE_CF_EXPORT(end_of_program)                                             \
   (S_SQ_CF_ALLOC_EXPORT_WORD0_TYPE(V_SQ_CF_ALLOC_EXPORT_WORD0_SQ_EXPORT_PIXEL) |                  \
    S_SQ_CF_ALLOC_EXPORT_WORD0_ARRAY_BASE(0) | S_SQ_CF_ALLOC_EXPORT_WORD0_RW_GPR(0)),              \
      (S_SQ_CF_ALLOC_EXPORT_WORD1_SWIZ_SEL_X(TERASCALE_SWIZZLE_X) |                                \
       S_SQ_CF_ALLOC_EXPORT_WORD1_SWIZ_SEL_Y(TERASCALE_SWIZZLE_Y) |                                \
       S_SQ_CF_ALLOC_EXPORT_WORD1_SWIZ_SEL_Z(TERASCALE_SWIZZLE_Z) |                                \
       S_SQ_CF_ALLOC_EXPORT_WORD1_SWIZ_SEL_W(TERASCALE_SWIZZLE_W) |                                \
       S_SQ_CF_ALLOC_EXPORT_WORD1_BARRIER(true) |                                                  \
       S_SQ_CF_ALLOC_EXPORT_WORD1_END_OF_PROGRAM(end_of_program) |                                 \
       EG_V_SQ_CF_ALLOC_EXPORT_WORD1_SQ_CF_INST_EXPORT_DONE)

/* The bodies after the control flow, shared by the R8xx and the R9xx programs: the addresses, then
 * (after the padding where one is needed) the fetches, then the average.
 */

#define TERAKAN_META_RESOLVE_2X_ADDRESS_SLOTS (2 + 4)
#define TERAKAN_META_RESOLVE_2X_ADDRESSES     TERAKAN_META_RESOLVE_OFFSET, TERAKAN_META_RESOLVE_ADDRESS_1
#define TERAKAN_META_RESOLVE_2X_FETCHES       TERAKAN_META_RESOLVE_FETCH_0, TERAKAN_META_RESOLVE_FETCH_I(1)
#define TERAKAN_META_RESOLVE_2X_AVERAGE_SLOTS (4 + 4)
#define TERAKAN_META_RESOLVE_2X_AVERAGE       TERAKAN_META_RESOLVE_ADD(0, 1), TERAKAN_META_RESOLVE_HALVE

#define TERAKAN_META_RESOLVE_4X_ADDRESS_SLOTS (2 + 4 + 5 * 2)
#define TERAKAN_META_RESOLVE_4X_ADDRESSES                                                          \
   TERAKAN_META_RESOLVE_OFFSET, TERAKAN_META_RESOLVE_ADDRESS_1, TERAKAN_META_RESOLVE_ADDRESS(2), TERAKAN_META_RESOLVE_ADDRESS(3)
#define TERAKAN_META_RESOLVE_4X_FETCHES                                                            \
   TERAKAN_META_RESOLVE_FETCH_0, TERAKAN_META_RESOLVE_FETCH_I(1),                                  \
      TERAKAN_META_RESOLVE_FETCH_I(2), TERAKAN_META_RESOLVE_FETCH_I(3)
#define TERAKAN_META_RESOLVE_4X_AVERAGE_SLOTS (4 * 3 + 5)
#define TERAKAN_META_RESOLVE_4X_AVERAGE                                                            \
   TERAKAN_META_RESOLVE_ADD(0, 1), TERAKAN_META_RESOLVE_ADD(2, 3), TERAKAN_META_RESOLVE_ADD(0, 2), \
      TERAKAN_META_RESOLVE_SCALE(0x3E800000 /* 0.25f */)

#define TERAKAN_META_RESOLVE_8X_ADDRESS_SLOTS (2 + 4 + 5 * 6)
#define TERAKAN_META_RESOLVE_8X_ADDRESSES                                                          \
   TERAKAN_META_RESOLVE_OFFSET, TERAKAN_META_RESOLVE_ADDRESS_1, TERAKAN_META_RESOLVE_ADDRESS(2),                                \
      TERAKAN_META_RESOLVE_ADDRESS(3), TERAKAN_META_RESOLVE_ADDRESS(4),                            \
      TERAKAN_META_RESOLVE_ADDRESS(5), TERAKAN_META_RESOLVE_ADDRESS(6),                            \
      TERAKAN_META_RESOLVE_ADDRESS(7)
#define TERAKAN_META_RESOLVE_8X_FETCHES                                                            \
   TERAKAN_META_RESOLVE_FETCH_0, TERAKAN_META_RESOLVE_FETCH_I(1),                                  \
      TERAKAN_META_RESOLVE_FETCH_I(2), TERAKAN_META_RESOLVE_FETCH_I(3),                            \
      TERAKAN_META_RESOLVE_FETCH_I(4), TERAKAN_META_RESOLVE_FETCH_I(5),                            \
      TERAKAN_META_RESOLVE_FETCH_I(6), TERAKAN_META_RESOLVE_FETCH_I(7)
#define TERAKAN_META_RESOLVE_8X_AVERAGE_SLOTS (4 * 7 + 5)
#define TERAKAN_META_RESOLVE_8X_AVERAGE                                                            \
   TERAKAN_META_RESOLVE_ADD(0, 1), TERAKAN_META_RESOLVE_ADD(2, 3), TERAKAN_META_RESOLVE_ADD(4, 5), \
      TERAKAN_META_RESOLVE_ADD(6, 7), TERAKAN_META_RESOLVE_ADD(0, 2),                              \
      TERAKAN_META_RESOLVE_ADD(4, 6), TERAKAN_META_RESOLVE_ADD(0, 4),                              \
      TERAKAN_META_RESOLVE_SCALE(0x3E000000 /* 0.125f */)

/* R8xx: 4 control flow instructions (the export ends the program), the address clause at 4, of an
 * even number of slots, so the fetches follow it with no padding.
 * R9xx: 5 control flow instructions (the last ends the program), the address clause at 5, and one
 * slot of padding before the fetches.
 */
#define TERAKAN_META_RESOLVE_PROGRAMS(name, samples, address_slots, addresses, fetches,            \
                                      average_slots, average)                                      \
   static_assert(((address_slots) & 1) == 0, "The fetch clause must begin at an even slot");       \
   static uint32_t const name##_r8xx[] = {                                                         \
      TERAKAN_META_RESOLVE_CF_ADDRESSES(4, address_slots),                                         \
      TERAKAN_META_RESOLVE_CF_FETCHES(4 + (address_slots), samples),                               \
      TERAKAN_META_RESOLVE_CF_AVERAGE(4 + (address_slots) + 2 * (samples), average_slots),         \
      TERAKAN_META_RESOLVE_CF_EXPORT(true),                                                        \
      addresses,                                                                                   \
      fetches,                                                                                     \
      average,                                                                                     \
   };                                                                                              \
   static_assert(ARRAY_SIZE(name##_r8xx) ==                                                        \
                    2 * (4 + (address_slots) + 2 * (samples) + (average_slots)),                   \
                 "The clauses aren't of the sizes their control flow instructions say");           \
   static uint32_t const name##_r9xx[] = {                                                         \
      TERAKAN_META_RESOLVE_CF_ADDRESSES(5, address_slots),                                         \
      TERAKAN_META_RESOLVE_CF_FETCHES(6 + (address_slots), samples),                               \
      TERAKAN_META_RESOLVE_CF_AVERAGE(6 + (address_slots) + 2 * (samples), average_slots),         \
      TERAKAN_META_RESOLVE_CF_EXPORT(false),                                                       \
      TERAKAN_SHADER_CF_END_R9XX,                                                                  \
      addresses,                                                                                   \
      0,                                                                                           \
      0,                                                                                           \
      fetches,                                                                                     \
      average,                                                                                     \
   };                                                                                              \
   static_assert(ARRAY_SIZE(name##_r9xx) ==                                                        \
                    2 * (6 + (address_slots) + 2 * (samples) + (average_slots)),                   \
                 "The clauses aren't of the sizes their control flow instructions say")

TERAKAN_META_RESOLVE_PROGRAMS(terakan_meta_resolve_2x_ps, 2, TERAKAN_META_RESOLVE_2X_ADDRESS_SLOTS,
                              TERAKAN_META_RESOLVE_2X_ADDRESSES, TERAKAN_META_RESOLVE_2X_FETCHES,
                              TERAKAN_META_RESOLVE_2X_AVERAGE_SLOTS,
                              TERAKAN_META_RESOLVE_2X_AVERAGE);
TERAKAN_META_RESOLVE_PROGRAMS(terakan_meta_resolve_4x_ps, 4, TERAKAN_META_RESOLVE_4X_ADDRESS_SLOTS,
                              TERAKAN_META_RESOLVE_4X_ADDRESSES, TERAKAN_META_RESOLVE_4X_FETCHES,
                              TERAKAN_META_RESOLVE_4X_AVERAGE_SLOTS,
                              TERAKAN_META_RESOLVE_4X_AVERAGE);
TERAKAN_META_RESOLVE_PROGRAMS(terakan_meta_resolve_8x_ps, 8, TERAKAN_META_RESOLVE_8X_ADDRESS_SLOTS,
                              TERAKAN_META_RESOLVE_8X_ADDRESSES, TERAKAN_META_RESOLVE_8X_FETCHES,
                              TERAKAN_META_RESOLVE_8X_AVERAGE_SLOTS,
                              TERAKAN_META_RESOLVE_8X_AVERAGE);

/* Sample 0 alone: the offset, the fetch (at an even slot in both), and the export. */
static uint32_t const terakan_meta_resolve_sample_zero_ps_r8xx[] = {
   TERAKAN_META_RESOLVE_CF_ADDRESSES(4, 2),
   TERAKAN_META_RESOLVE_CF_FETCHES(6, 1),
   TERAKAN_META_RESOLVE_CF_EXPORT(true),
   0,
   0,
   TERAKAN_META_RESOLVE_OFFSET,
   TERAKAN_META_RESOLVE_FETCH_0,
};
static_assert(ARRAY_SIZE(terakan_meta_resolve_sample_zero_ps_r8xx) == 2 * (6 + 2),
              "The clauses aren't where their control flow instructions say");
static uint32_t const terakan_meta_resolve_sample_zero_ps_r9xx[] = {
   TERAKAN_META_RESOLVE_CF_ADDRESSES(4, 2),
   TERAKAN_META_RESOLVE_CF_FETCHES(6, 1),
   TERAKAN_META_RESOLVE_CF_EXPORT(false),
   TERAKAN_SHADER_CF_END_R9XX,
   TERAKAN_META_RESOLVE_OFFSET,
   TERAKAN_META_RESOLVE_FETCH_0,
};
static_assert(ARRAY_SIZE(terakan_meta_resolve_sample_zero_ps_r9xx) == 2 * (6 + 2),
              "The clauses aren't where their control flow instructions say");

#define TERAKAN_META_RESOLVE_STATIC_REGISTERS(gprs)                                                \
   {                                                                                               \
      .sq_pgm_resources =                                                                          \
         {                                                                                         \
            S_028844_NUM_GPRS(gprs) | TERAKAN_META_SQ_PGM_RESOURCES_COMMON,                        \
            TERAKAN_META_SQ_PGM_RESOURCES_2_COMMON,                                                \
         },                                                                                        \
      .stage =                                                                                     \
         {                                                                                         \
            .ps =                                                                                  \
               {                                                                                   \
                  .sq_pgm_exports_ps = S_02884C_EXPORT_COLORS(1),                                  \
                  .spi_ps_in_control =                                                             \
                     {                                                                             \
                        S_0286CC_NUM_INTERP(1) | S_0286CC_LINEAR_GRADIENT_ENA(1),                  \
                        S_0286D0_FIXED_PT_POSITION_ENA(1) | S_0286D0_FIXED_PT_POSITION_ADDR(0),    \
                     },                                                                            \
                  .spi_baryc_cntl = S_0286E0_LINEAR_CENTER_ENA(1),                                 \
                  .cb_shader_mask = 0xF,                                                           \
               },                                                                                  \
         },                                                                                        \
   }

#define TERAKAN_META_RESOLVE_SHADER(name, gprs)                                                    \
   struct terakan_meta_shader const name = {                                                       \
      .r8xx =                                                                                      \
         {                                                                                         \
            .program = name##_r8xx,                                                                \
            .program_size_bytes = sizeof(name##_r8xx),                                             \
            .static_registers = TERAKAN_META_RESOLVE_STATIC_REGISTERS(gprs),                       \
         },                                                                                        \
      .r9xx =                                                                                      \
         {                                                                                         \
            .program = name##_r9xx,                                                                \
            .program_size_bytes = sizeof(name##_r9xx),                                             \
            .static_registers = TERAKAN_META_RESOLVE_STATIC_REGISTERS(gprs),                       \
         },                                                                                        \
      .kcache_used = BITFIELD_BIT(TERAKAN_KCACHE_BUFFER_PUSH_CONSTANTS),                           \
      .primary_meta_srv_used = true,                                                               \
   }

TERAKAN_META_RESOLVE_SHADER(terakan_meta_resolve_sample_zero_ps, 1);
TERAKAN_META_RESOLVE_SHADER(terakan_meta_resolve_2x_ps, 2);
TERAKAN_META_RESOLVE_SHADER(terakan_meta_resolve_4x_ps, 4);
TERAKAN_META_RESOLVE_SHADER(terakan_meta_resolve_8x_ps, 8);

/* Returns whether there is something to resolve from. */
static bool
terakan_meta_resolve_shader(VkSampleCountFlagBits const samples, bool const sample_zero,
                            enum terakan_meta_shader_index * const ps_index_out)
{
   switch (samples) {
   case VK_SAMPLE_COUNT_2_BIT:
      *ps_index_out = TERAKAN_META_SHADER_RESOLVE_2X_PS;
      break;
   case VK_SAMPLE_COUNT_4_BIT:
      *ps_index_out = TERAKAN_META_SHADER_RESOLVE_4X_PS;
      break;
   case VK_SAMPLE_COUNT_8_BIT:
      *ps_index_out = TERAKAN_META_SHADER_RESOLVE_8X_PS;
      break;
   default:
      /* 1 sample, or more samples than color images can have. */
      return false;
   }
   if (sample_zero) {
      *ps_index_out = TERAKAN_META_SHADER_RESOLVE_SAMPLE_ZERO_PS;
   }
   return true;
}

static void
terakan_meta_resolve_begin(struct terakan_gfx_command_writer * const command_writer,
                           enum terakan_meta_shader_index const ps_index)
{
   static struct terakan_meta_config_draw_begin_options const meta_begin_options = {
      .vgt_primitive_type = V_008958_DI_PT_RECTLIST,
      .cb_and_db_shader_control_mode =
         TERAKAN_META_CONFIG_DRAW_BEGIN_CB_MODE_NORMAL_WITH_RTV_AND_DYNAMIC_DB_SHADER_CONTROL,
      .rasterization = {.enable = true},
   };
   terakan_meta_config_draw_begin(command_writer, &meta_begin_options);
   terakan_meta_config_draw_set_sq_pgm_vs(command_writer,
                                          TERAKAN_META_SHADER_POSITION_AND_LAYER_FROM_INDEX_VS);
   terakan_meta_config_draw_set_sq_pgm_ps(command_writer, ps_index);
}

static void
terakan_meta_resolve_draw(struct terakan_gfx_command_writer * const command_writer,
                          struct terakan_bo const * const * const dst_bo,
                          struct terakan_color_descriptor const * const dst_color,
                          struct terakan_bo const * const src_bo,
                          struct terakan_srv_descriptor const * const src_srv,
                          VkRect2D const dst_area, uint32_t const layer_count)
{
   terakan_meta_config_draw_set_cb_rtvs_and_db_shader_control(
      command_writer, 0xF, dst_bo, dst_color, NULL, TERAKAN_SHADER_DB_SHADER_CONTROL_IDENTITY);
   terakan_hw_config_sqk_set_srv_fs(&command_writer->hw_config_sqk,
                                    TERAKAN_SRV_RANGE_IMMEDIATE_CONSTANTS_OR_META_PRIMARY, src_bo,
                                    src_srv);
   terakan_meta_draw_rect(command_writer,
                          terakan_vk_rect_to_screen_rect(
                             dst_area, (struct terakan_screen_rect){
                                          .bounds = {[1] = {G_028C78_WIDTH_MAX(dst_color->dim) + 1,
                                                            G_028C78_HEIGHT_MAX(dst_color->dim) + 1}}}),
                          layer_count);
}

void
terakan_meta_resolve_color_attachment(struct terakan_gfx_command_writer * const command_writer,
                                      struct terakan_vk_image_view const * const src_view,
                                      struct terakan_vk_image_view const * const dst_view,
                                      VkRect2D const area, uint32_t const first_layer,
                                      uint32_t layer_count, bool const sample_zero)
{
   enum terakan_meta_shader_index ps_index;
   if (!terakan_meta_resolve_shader(src_view->vk.image->samples, sample_zero, &ps_index)) {
      return;
   }
   if (dst_view->vk.image->samples != VK_SAMPLE_COUNT_1_BIT ||
       !terakan_color_descriptor_is_bound(dst_view->bo, &dst_view->color) ||
       src_view->bo == NULL) {
      return;
   }

   /* The layers both views have, from `first_layer` of each (not 0 where one view of a multiview
    * render pass instance is resolved).
    */
   struct terakan_color_descriptor dst_color = dst_view->color;
   uint32_t const dst_layers =
      G_028C6C_SLICE_MAX(dst_color.view) - G_028C6C_SLICE_START(dst_color.view) + 1u;
   uint32_t const src_layers = G_030014_LAST_ARRAY(src_view->srv.srv[5]) -
                               G_030014_BASE_ARRAY(src_view->srv.srv[5]) + 1u;
   if (first_layer >= dst_layers || first_layer >= src_view->vk.layer_count ||
       first_layer >= src_layers) {
      return;
   }
   layer_count = MIN2(layer_count, dst_layers - first_layer);
   layer_count = MIN2(layer_count, src_view->vk.layer_count - first_layer);
   if (layer_count == 0) {
      return;
   }
   uint32_t const dst_first_slice = G_028C6C_SLICE_START(dst_color.view) + first_layer;
   dst_color.view = (dst_color.view & C_028C6C_SLICE_START & C_028C6C_SLICE_MAX) |
                    S_028C6C_SLICE_START(dst_first_slice) |
                    S_028C6C_SLICE_MAX(dst_first_slice + layer_count - 1u);
   dst_color.info &= C_028C70_RAT;
   struct terakan_srv_descriptor src_srv = src_view->srv;
   src_srv.srv[5] =
      (src_srv.srv[5] & C_030014_BASE_ARRAY) |
      S_030014_BASE_ARRAY(G_030014_BASE_ARRAY(src_srv.srv[5]) + first_layer);

   /* What was drawn to the multisampled attachment has to be in memory, and not in the texture
    * cache as it was before, when it's fetched.
    */
   terakan_barrier_emit_actions_unconditionally(
      command_writer, TERAKAN_BARRIER_ACTION_FLUSH_INV_CB_RTV_DATA |
                         TERAKAN_BARRIER_ACTION_FLUSH_INV_CB_RTV_META |
                         TERAKAN_BARRIER_ACTION_PARTIAL_FLUSH_CP_THROUGH_PS |
                         TERAKAN_BARRIER_ACTION_INV_TC);

   terakan_meta_resolve_begin(command_writer, ps_index);
   int32_t const constants[TERAKAN_META_RESOLVE_CONSTS_COUNT] = {};
   alignas(int32_t) char old_constants[sizeof(constants)];
   struct terakan_meta_config_push_constants_state constants_state =
      terakan_meta_config_push_constants_state_init(sizeof(old_constants), old_constants);
   terakan_meta_config_draw_update_kcache_push_constants(command_writer, &constants_state,
                                                         constants, false, true);
   terakan_meta_resolve_draw(command_writer, &dst_view->bo, &dst_color, src_view->bo, &src_srv, area,
                             layer_count);
}

/* Unlike for the attachments of a render pass instance, nothing is flushed here: making the source
 * available to transfers, and what is written here to what follows, is up to the application's
 * barriers.
 */
VKAPI_ATTR void VKAPI_CALL
terakan_vk_CmdResolveImage2(VkCommandBuffer const commandBuffer,
                            VkResolveImageInfo2 const * const pResolveImageInfo)
{
   struct terakan_gfx_command_writer * const command_writer =
      terakan_vk_command_buffer_from_handle(commandBuffer)->core.command_writer.gfx;
   struct terakan_vk_image const * const src_image =
      terakan_vk_image_from_handle(pResolveImageInfo->srcImage);
   struct terakan_vk_image const * const dst_image =
      terakan_vk_image_from_handle(pResolveImageInfo->dstImage);

   /* "If the source format is an integer type [...] a single sample's value is selected". */
   enum terakan_meta_shader_index ps_index;
   if (!terakan_meta_resolve_shader(src_image->vk.samples, vk_format_is_int(src_image->vk.format),
                                    &ps_index) ||
       dst_image->vk.samples != VK_SAMPLE_COUNT_1_BIT) {
      return;
   }

   struct terakan_image_descriptor_create_info dst_descriptor_create_info = {
      .surface = &dst_image->surface_set.aspects[0],
      .view_format = dst_image->surface_set.aspects[0].format,
   };
   terakan_vk_image_descriptor_create_info_set_image(&dst_descriptor_create_info, dst_image);
   struct terakan_image_descriptor_create_info src_descriptor_create_info = {
      .surface = &src_image->surface_set.aspects[0],
      .view_format = src_image->surface_set.aspects[0].format,
   };
   terakan_vk_image_descriptor_create_info_set_image(&src_descriptor_create_info, src_image);

   terakan_meta_resolve_begin(command_writer, ps_index);

   int32_t constants[TERAKAN_META_RESOLVE_CONSTS_COUNT] = {};
   alignas(int32_t) char old_constants[sizeof(constants)];
   struct terakan_meta_config_push_constants_state constants_state =
      terakan_meta_config_push_constants_state_init(sizeof(old_constants), old_constants);

   for (uint32_t region_index = 0; region_index < pResolveImageInfo->regionCount; ++region_index) {
      VkImageResolve2 const * const region = &pResolveImageInfo->pRegions[region_index];

      src_descriptor_create_info.subresource_range = terakan_vk_image_descriptor_subresource_range(
         region->srcSubresource.mipLevel, 1, region->srcSubresource.baseArrayLayer,
         region->srcSubresource.layerCount);
      dst_descriptor_create_info.subresource_range = terakan_vk_image_descriptor_subresource_range(
         region->dstSubresource.mipLevel, 1,
         dst_image->extent.is_3d ? (uint32_t)region->dstOffset.z
                                 : region->dstSubresource.baseArrayLayer,
         src_descriptor_create_info.subresource_range.max_depth_or_layer_count);
      /* #MemoryIntegrity */
      if (unlikely(
             !terakan_image_descriptor_subresource_range_sanitize(
                dst_image->extent, &dst_descriptor_create_info.subresource_range, false) ||
             !terakan_image_descriptor_subresource_range_sanitize(
                src_image->extent, &src_descriptor_create_info.subresource_range, false))) {
         continue;
      }
      uint16_t layers_left =
         MIN2(src_descriptor_create_info.subresource_range.max_depth_or_layer_count,
              dst_descriptor_create_info.subresource_range.max_depth_or_layer_count);
      src_descriptor_create_info.subresource_range.max_depth_or_layer_count = layers_left;

      struct terakan_srv_descriptor src_srv;
      if (unlikely(!terakan_image_create_srv_descriptor(&src_descriptor_create_info,
                                                        V_030000_SQ_TEX_DIM_2D_ARRAY_MSAA, 03210u,
                                                        &src_srv))) {
         continue;
      }

      constants[TERAKAN_META_RESOLVE_CONST_SRC_MINUS_DST_OFFSET_X] =
         region->srcOffset.x - region->dstOffset.x;
      constants[TERAKAN_META_RESOLVE_CONST_SRC_MINUS_DST_OFFSET_Y] =
         region->srcOffset.y - region->dstOffset.y;
      terakan_meta_config_draw_update_kcache_push_constants(command_writer, &constants_state,
                                                            constants, false, true);

      while (layers_left != 0) {
         dst_descriptor_create_info.subresource_range.max_depth_or_layer_count = layers_left;
         struct terakan_color_descriptor dst_color;
         uint16_t const layers = terakan_image_create_color_descriptor(
            &dst_descriptor_create_info, V_028C70_TEXTURE2DARRAY, &dst_color, NULL);
         if (unlikely(layers == 0)) {
            break;
         }
         terakan_meta_resolve_draw(
            command_writer, &dst_image->bo, &dst_color, src_image->bo, &src_srv,
            (VkRect2D){.offset = {.x = region->dstOffset.x, .y = region->dstOffset.y},
                       .extent = {.width = region->extent.width, .height = region->extent.height}},
            layers);
         dst_descriptor_create_info.subresource_range.base_z_or_array_layer += layers;
         layers_left -= layers;
         src_srv.srv[5] = (src_srv.srv[5] & C_030014_BASE_ARRAY) |
                          S_030014_BASE_ARRAY(G_030014_BASE_ARRAY(src_srv.srv[5]) + layers);
      }
   }
}
