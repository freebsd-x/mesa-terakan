/*
 * Copyright © 2024 Vitaliy Triang3l Kuzmin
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

#include "terakan_meta_impl.h"

#include "terakan_barrier.h"
#include "terakan_vk_command_buffer.h"
#include "terakan_vk_entrypoints.h"
#include "terakan_vk_image.h"

#include "util/bitscan.h"
#include "util/macros.h"
#include "util/u_endian.h"

#include <assert.h>

enum {
   /* In blocks, signed. */
   TERAKAN_META_COPY_IMAGE_CONST_SRC_MINUS_DST_OFFSET_X,
   TERAKAN_META_COPY_IMAGE_CONST_SRC_MINUS_DST_OFFSET_Y,
   /* Index of the sample to fetch, or the mip level relative to that of the source descriptor (0)
    * for single-sampled images.
    */
   TERAKAN_META_COPY_IMAGE_CONST_SRC_SAMPLE,

   TERAKAN_META_COPY_IMAGE_CONSTS_COUNT,
};

static uint32_t const terakan_meta_copy_image_ps_r8xx[] = {
   /* 0: Address offsetting. */
   S_SQ_CF_WORD0_ADDR(3) | S_SQ_CF_ALU_WORD0_KCACHE_BANK0(TERAKAN_KCACHE_BUFFER_PUSH_CONSTANTS) |
      S_SQ_CF_ALU_WORD0_KCACHE_MODE0(V_SQ_CF_KCACHE_LOCK_1),
   S_SQ_CF_ALU_WORD1_KCACHE_ADDR0(
      TERAKAN_KCACHE_DWORD_LINE(TERAKAN_META_COPY_IMAGE_CONST_SRC_MINUS_DST_OFFSET_X)) |
      S_SQ_CF_ALU_WORD1_COUNT(2) | EG_V_SQ_CF_ALU_WORD1_SQ_CF_INST_ALU,

   /* 1: Fetch from the source texture. */
   S_SQ_CF_WORD0_ADDR(6),
   S_SQ_CF_WORD1_COUNT(0) | S_SQ_CF_WORD1_BARRIER(true) | EG_V_SQ_CF_WORD1_SQ_CF_INST_TEX,

   /* 2: Export the color and end the program. */
   S_SQ_CF_ALLOC_EXPORT_WORD0_TYPE(V_SQ_CF_ALLOC_EXPORT_WORD0_SQ_EXPORT_PIXEL) |
      S_SQ_CF_ALLOC_EXPORT_WORD0_ARRAY_BASE(0) | S_SQ_CF_ALLOC_EXPORT_WORD0_RW_GPR(0),
   S_SQ_CF_ALLOC_EXPORT_WORD1_SWIZ_SEL_X(TERASCALE_SWIZZLE_X) |
      S_SQ_CF_ALLOC_EXPORT_WORD1_SWIZ_SEL_Y(TERASCALE_SWIZZLE_Y) |
      S_SQ_CF_ALLOC_EXPORT_WORD1_SWIZ_SEL_Z(TERASCALE_SWIZZLE_Z) |
      S_SQ_CF_ALLOC_EXPORT_WORD1_SWIZ_SEL_W(TERASCALE_SWIZZLE_W) |
      S_SQ_CF_ALLOC_EXPORT_WORD1_BARRIER(true) | S_SQ_CF_ALLOC_EXPORT_WORD1_END_OF_PROGRAM(true) |
      EG_V_SQ_CF_ALLOC_EXPORT_WORD1_SQ_CF_INST_EXPORT_DONE,

   /* 3: ALU clause. */

   /* +0-2: Apply the address offset to R0.XY, and place the sample index in R0.W.
    * Cycle 0: X = R0, Y = R0.
    */
   TERAKAN_KCACHE_DWORD_WORD0_SRC1(0, TERAKAN_META_COPY_IMAGE_CONST_SRC_MINUS_DST_OFFSET_X) |
      TERAKAN_SHADER_OP2(false, 0, 'X', ADD_INT, EG, 0, 'X', 0, 0, VEC_012),
   TERAKAN_KCACHE_DWORD_WORD0_SRC1(0, TERAKAN_META_COPY_IMAGE_CONST_SRC_MINUS_DST_OFFSET_Y) |
      TERAKAN_SHADER_OP2(false, 0, 'Y', ADD_INT, EG, 0, 'Y', 0, 0, VEC_012),
   TERAKAN_KCACHE_DWORD_WORD0_SRC01(0, TERAKAN_META_COPY_IMAGE_CONST_SRC_SAMPLE) |
      TERAKAN_SHADER_OP1(true, 0, 'W', MOV, EG, 0, 0, VEC_012),

   /* 6-7: Fetch from the source texture to R0. */
   S_SQ_TEX_WORD0_TEX_INST(3) |
      S_SQ_TEX_WORD0_RESOURCE_ID(TERAKAN_SRV_RANGE_IMMEDIATE_CONSTANTS_OR_META_PRIMARY) |
      S_SQ_TEX_WORD0_SRC_GPR(0),
   S_SQ_TEX_WORD1_DST_GPR(0) | S_SQ_TEX_WORD1_DST_SEL_X(TERASCALE_SWIZZLE_X) |
      S_SQ_TEX_WORD1_DST_SEL_Y(TERASCALE_SWIZZLE_Y) |
      S_SQ_TEX_WORD1_DST_SEL_Z(TERASCALE_SWIZZLE_Z) | S_SQ_TEX_WORD1_DST_SEL_W(TERASCALE_SWIZZLE_W),
   S_SQ_TEX_WORD2_SRC_SEL_X(TERASCALE_SWIZZLE_X) | S_SQ_TEX_WORD2_SRC_SEL_Y(TERASCALE_SWIZZLE_Y) |
      S_SQ_TEX_WORD2_SRC_SEL_Z(TERASCALE_SWIZZLE_Z) | S_SQ_TEX_WORD2_SRC_SEL_W(TERASCALE_SWIZZLE_W),
   0,
};

static uint32_t const terakan_meta_copy_image_ps_r9xx[] = {
   /* 0: Address offsetting. */
   S_SQ_CF_WORD0_ADDR(4) | S_SQ_CF_ALU_WORD0_KCACHE_BANK0(TERAKAN_KCACHE_BUFFER_PUSH_CONSTANTS) |
      S_SQ_CF_ALU_WORD0_KCACHE_MODE0(V_SQ_CF_KCACHE_LOCK_1),
   S_SQ_CF_ALU_WORD1_KCACHE_ADDR0(
      TERAKAN_KCACHE_DWORD_LINE(TERAKAN_META_COPY_IMAGE_CONST_SRC_MINUS_DST_OFFSET_X)) |
      S_SQ_CF_ALU_WORD1_COUNT(2) | EG_V_SQ_CF_ALU_WORD1_SQ_CF_INST_ALU,

   /* 1: Fetch from the source texture. */
   S_SQ_CF_WORD0_ADDR(8),
   S_SQ_CF_WORD1_COUNT(0) | S_SQ_CF_WORD1_BARRIER(true) | EG_V_SQ_CF_WORD1_SQ_CF_INST_TEX,

   /* 2: Export the color. */
   S_SQ_CF_ALLOC_EXPORT_WORD0_TYPE(V_SQ_CF_ALLOC_EXPORT_WORD0_SQ_EXPORT_PIXEL) |
      S_SQ_CF_ALLOC_EXPORT_WORD0_ARRAY_BASE(0) | S_SQ_CF_ALLOC_EXPORT_WORD0_RW_GPR(0),
   S_SQ_CF_ALLOC_EXPORT_WORD1_SWIZ_SEL_X(TERASCALE_SWIZZLE_X) |
      S_SQ_CF_ALLOC_EXPORT_WORD1_SWIZ_SEL_Y(TERASCALE_SWIZZLE_Y) |
      S_SQ_CF_ALLOC_EXPORT_WORD1_SWIZ_SEL_Z(TERASCALE_SWIZZLE_Z) |
      S_SQ_CF_ALLOC_EXPORT_WORD1_SWIZ_SEL_W(TERASCALE_SWIZZLE_W) |
      S_SQ_CF_ALLOC_EXPORT_WORD1_BARRIER(true) |
      EG_V_SQ_CF_ALLOC_EXPORT_WORD1_SQ_CF_INST_EXPORT_DONE,

   /* 3: End the program. */
   TERAKAN_SHADER_CF_END_R9XX,

   /* 4: ALU clause. */

   /* +0-2: Apply the address offset to R0.XY, and place the sample index in R0.W.
    * Cycle 0: X = R0, Y = R0.
    */
   TERAKAN_KCACHE_DWORD_WORD0_SRC1(0, TERAKAN_META_COPY_IMAGE_CONST_SRC_MINUS_DST_OFFSET_X) |
      TERAKAN_SHADER_OP2(false, 0, 'X', ADD_INT, EG, 0, 'X', 0, 0, VEC_012),
   TERAKAN_KCACHE_DWORD_WORD0_SRC1(0, TERAKAN_META_COPY_IMAGE_CONST_SRC_MINUS_DST_OFFSET_Y) |
      TERAKAN_SHADER_OP2(false, 0, 'Y', ADD_INT, EG, 0, 'Y', 0, 0, VEC_012),
   TERAKAN_KCACHE_DWORD_WORD0_SRC01(0, TERAKAN_META_COPY_IMAGE_CONST_SRC_SAMPLE) |
      TERAKAN_SHADER_OP1(true, 0, 'W', MOV, EG, 0, 0, VEC_012),

   /* 7 (alignment padding), 8-9: Fetch from the source texture to R0. */
   0,
   0,
   S_SQ_TEX_WORD0_TEX_INST(3) |
      S_SQ_TEX_WORD0_RESOURCE_ID(TERAKAN_SRV_RANGE_IMMEDIATE_CONSTANTS_OR_META_PRIMARY) |
      S_SQ_TEX_WORD0_SRC_GPR(0),
   S_SQ_TEX_WORD1_DST_GPR(0) | S_SQ_TEX_WORD1_DST_SEL_X(TERASCALE_SWIZZLE_X) |
      S_SQ_TEX_WORD1_DST_SEL_Y(TERASCALE_SWIZZLE_Y) |
      S_SQ_TEX_WORD1_DST_SEL_Z(TERASCALE_SWIZZLE_Z) | S_SQ_TEX_WORD1_DST_SEL_W(TERASCALE_SWIZZLE_W),
   S_SQ_TEX_WORD2_SRC_SEL_X(TERASCALE_SWIZZLE_X) | S_SQ_TEX_WORD2_SRC_SEL_Y(TERASCALE_SWIZZLE_Y) |
      S_SQ_TEX_WORD2_SRC_SEL_Z(TERASCALE_SWIZZLE_Z) | S_SQ_TEX_WORD2_SRC_SEL_W(TERASCALE_SWIZZLE_W),
   0,
};

struct terakan_meta_shader const terakan_meta_copy_image_ps = {
   .r8xx =
      {
         .program = terakan_meta_copy_image_ps_r8xx,
         .program_size_bytes = sizeof(terakan_meta_copy_image_ps_r8xx),
         .static_registers =
            {
               .sq_pgm_resources =
                  {
                     S_028844_NUM_GPRS(1) | TERAKAN_META_SQ_PGM_RESOURCES_COMMON,
                     TERAKAN_META_SQ_PGM_RESOURCES_2_COMMON,
                  },
               .stage =
                  {
                     .ps =
                        {
                           .sq_pgm_exports_ps = S_02884C_EXPORT_COLORS(1),
                           .spi_ps_in_control =
                              {
                                 S_0286CC_NUM_INTERP(1) | S_0286CC_LINEAR_GRADIENT_ENA(1),
                                 S_0286D0_FIXED_PT_POSITION_ENA(1) |
                                    S_0286D0_FIXED_PT_POSITION_ADDR(0),
                              },
                           .spi_baryc_cntl = S_0286E0_LINEAR_CENTER_ENA(1),
                           .cb_shader_mask = 0xF,
                        },
                  },
            },
      },
   .r9xx =
      {
         .program = terakan_meta_copy_image_ps_r9xx,
         .program_size_bytes = sizeof(terakan_meta_copy_image_ps_r9xx),
         .static_registers =
            {
               .sq_pgm_resources =
                  {
                     S_028844_NUM_GPRS(1) | TERAKAN_META_SQ_PGM_RESOURCES_COMMON,
                     TERAKAN_META_SQ_PGM_RESOURCES_2_COMMON,
                  },
               .stage =
                  {
                     .ps =
                        {
                           .sq_pgm_exports_ps = S_02884C_EXPORT_COLORS(1),
                           .spi_ps_in_control =
                              {
                                 S_0286CC_NUM_INTERP(1) | S_0286CC_LINEAR_GRADIENT_ENA(1),
                                 S_0286D0_FIXED_PT_POSITION_ENA(1) |
                                    S_0286D0_FIXED_PT_POSITION_ADDR(0),
                              },
                           .spi_baryc_cntl = S_0286E0_LINEAR_CENTER_ENA(1),
                           .cb_shader_mask = 0xF,
                        },
                  },
            },
      },
   .kcache_used = BITFIELD_BIT(TERAKAN_KCACHE_BUFFER_PUSH_CONSTANTS),
   .primary_meta_srv_used = true,
};

/* Writes what is fetched through the depth buffer. `DB_SHADER_CONTROL` chooses whether the exported
 * value is used as the depth or as the stencil reference.
 */
static uint32_t const terakan_meta_copy_image_to_db_ps_r8xx[] = {
   /* 0: Address offsetting. */
   S_SQ_CF_WORD0_ADDR(3) | S_SQ_CF_ALU_WORD0_KCACHE_BANK0(TERAKAN_KCACHE_BUFFER_PUSH_CONSTANTS) |
      S_SQ_CF_ALU_WORD0_KCACHE_MODE0(V_SQ_CF_KCACHE_LOCK_1),
   S_SQ_CF_ALU_WORD1_KCACHE_ADDR0(
      TERAKAN_KCACHE_DWORD_LINE(TERAKAN_META_COPY_IMAGE_CONST_SRC_MINUS_DST_OFFSET_X)) |
      S_SQ_CF_ALU_WORD1_COUNT(2) | EG_V_SQ_CF_ALU_WORD1_SQ_CF_INST_ALU,

   /* 1: Fetch from the source texture. */
   S_SQ_CF_WORD0_ADDR(6),
   S_SQ_CF_WORD1_COUNT(0) | S_SQ_CF_WORD1_BARRIER(true) | EG_V_SQ_CF_WORD1_SQ_CF_INST_TEX,

   /* 2: Export the value as both the depth and the stencil reference and end the program. */
   S_SQ_CF_ALLOC_EXPORT_WORD0_TYPE(V_SQ_CF_ALLOC_EXPORT_WORD0_SQ_EXPORT_PIXEL) |
      S_SQ_CF_ALLOC_EXPORT_WORD0_ARRAY_BASE(61) | S_SQ_CF_ALLOC_EXPORT_WORD0_RW_GPR(0),
   S_SQ_CF_ALLOC_EXPORT_WORD1_SWIZ_SEL_X(TERASCALE_SWIZZLE_X) |
      S_SQ_CF_ALLOC_EXPORT_WORD1_SWIZ_SEL_Y(TERASCALE_SWIZZLE_X) |
      S_SQ_CF_ALLOC_EXPORT_WORD1_SWIZ_SEL_Z(TERASCALE_SWIZZLE_MASK) |
      S_SQ_CF_ALLOC_EXPORT_WORD1_SWIZ_SEL_W(TERASCALE_SWIZZLE_MASK) |
      S_SQ_CF_ALLOC_EXPORT_WORD1_BARRIER(true) | S_SQ_CF_ALLOC_EXPORT_WORD1_END_OF_PROGRAM(true) |
      EG_V_SQ_CF_ALLOC_EXPORT_WORD1_SQ_CF_INST_EXPORT_DONE,

   /* 3: ALU clause. */

   /* +0-2: Apply the address offset to R0.XY, and place the sample index in R0.W.
    * Cycle 0: X = R0, Y = R0.
    */
   TERAKAN_KCACHE_DWORD_WORD0_SRC1(0, TERAKAN_META_COPY_IMAGE_CONST_SRC_MINUS_DST_OFFSET_X) |
      TERAKAN_SHADER_OP2(false, 0, 'X', ADD_INT, EG, 0, 'X', 0, 0, VEC_012),
   TERAKAN_KCACHE_DWORD_WORD0_SRC1(0, TERAKAN_META_COPY_IMAGE_CONST_SRC_MINUS_DST_OFFSET_Y) |
      TERAKAN_SHADER_OP2(false, 0, 'Y', ADD_INT, EG, 0, 'Y', 0, 0, VEC_012),
   TERAKAN_KCACHE_DWORD_WORD0_SRC01(0, TERAKAN_META_COPY_IMAGE_CONST_SRC_SAMPLE) |
      TERAKAN_SHADER_OP1(true, 0, 'W', MOV, EG, 0, 0, VEC_012),

   /* 6-7: Fetch from the source texture to R0. */
   S_SQ_TEX_WORD0_TEX_INST(3) |
      S_SQ_TEX_WORD0_RESOURCE_ID(TERAKAN_SRV_RANGE_IMMEDIATE_CONSTANTS_OR_META_PRIMARY) |
      S_SQ_TEX_WORD0_SRC_GPR(0),
   S_SQ_TEX_WORD1_DST_GPR(0) | S_SQ_TEX_WORD1_DST_SEL_X(TERASCALE_SWIZZLE_X) |
      S_SQ_TEX_WORD1_DST_SEL_Y(TERASCALE_SWIZZLE_Y) |
      S_SQ_TEX_WORD1_DST_SEL_Z(TERASCALE_SWIZZLE_Z) | S_SQ_TEX_WORD1_DST_SEL_W(TERASCALE_SWIZZLE_W),
   S_SQ_TEX_WORD2_SRC_SEL_X(TERASCALE_SWIZZLE_X) | S_SQ_TEX_WORD2_SRC_SEL_Y(TERASCALE_SWIZZLE_Y) |
      S_SQ_TEX_WORD2_SRC_SEL_Z(TERASCALE_SWIZZLE_Z) | S_SQ_TEX_WORD2_SRC_SEL_W(TERASCALE_SWIZZLE_W),
   0,
};

static uint32_t const terakan_meta_copy_image_to_db_ps_r9xx[] = {
   /* 0: Address offsetting. */
   S_SQ_CF_WORD0_ADDR(4) | S_SQ_CF_ALU_WORD0_KCACHE_BANK0(TERAKAN_KCACHE_BUFFER_PUSH_CONSTANTS) |
      S_SQ_CF_ALU_WORD0_KCACHE_MODE0(V_SQ_CF_KCACHE_LOCK_1),
   S_SQ_CF_ALU_WORD1_KCACHE_ADDR0(
      TERAKAN_KCACHE_DWORD_LINE(TERAKAN_META_COPY_IMAGE_CONST_SRC_MINUS_DST_OFFSET_X)) |
      S_SQ_CF_ALU_WORD1_COUNT(2) | EG_V_SQ_CF_ALU_WORD1_SQ_CF_INST_ALU,

   /* 1: Fetch from the source texture. */
   S_SQ_CF_WORD0_ADDR(8),
   S_SQ_CF_WORD1_COUNT(0) | S_SQ_CF_WORD1_BARRIER(true) | EG_V_SQ_CF_WORD1_SQ_CF_INST_TEX,

   /* 2: Export the value as both the depth and the stencil reference. */
   S_SQ_CF_ALLOC_EXPORT_WORD0_TYPE(V_SQ_CF_ALLOC_EXPORT_WORD0_SQ_EXPORT_PIXEL) |
      S_SQ_CF_ALLOC_EXPORT_WORD0_ARRAY_BASE(61) | S_SQ_CF_ALLOC_EXPORT_WORD0_RW_GPR(0),
   S_SQ_CF_ALLOC_EXPORT_WORD1_SWIZ_SEL_X(TERASCALE_SWIZZLE_X) |
      S_SQ_CF_ALLOC_EXPORT_WORD1_SWIZ_SEL_Y(TERASCALE_SWIZZLE_X) |
      S_SQ_CF_ALLOC_EXPORT_WORD1_SWIZ_SEL_Z(TERASCALE_SWIZZLE_MASK) |
      S_SQ_CF_ALLOC_EXPORT_WORD1_SWIZ_SEL_W(TERASCALE_SWIZZLE_MASK) |
      S_SQ_CF_ALLOC_EXPORT_WORD1_BARRIER(true) |
      EG_V_SQ_CF_ALLOC_EXPORT_WORD1_SQ_CF_INST_EXPORT_DONE,

   /* 3: End the program. */
   TERAKAN_SHADER_CF_END_R9XX,

   /* 4: ALU clause. */

   /* +0-2: Apply the address offset to R0.XY, and place the sample index in R0.W.
    * Cycle 0: X = R0, Y = R0.
    */
   TERAKAN_KCACHE_DWORD_WORD0_SRC1(0, TERAKAN_META_COPY_IMAGE_CONST_SRC_MINUS_DST_OFFSET_X) |
      TERAKAN_SHADER_OP2(false, 0, 'X', ADD_INT, EG, 0, 'X', 0, 0, VEC_012),
   TERAKAN_KCACHE_DWORD_WORD0_SRC1(0, TERAKAN_META_COPY_IMAGE_CONST_SRC_MINUS_DST_OFFSET_Y) |
      TERAKAN_SHADER_OP2(false, 0, 'Y', ADD_INT, EG, 0, 'Y', 0, 0, VEC_012),
   TERAKAN_KCACHE_DWORD_WORD0_SRC01(0, TERAKAN_META_COPY_IMAGE_CONST_SRC_SAMPLE) |
      TERAKAN_SHADER_OP1(true, 0, 'W', MOV, EG, 0, 0, VEC_012),

   /* 7 (alignment padding), 8-9: Fetch from the source texture to R0. */
   0,
   0,
   S_SQ_TEX_WORD0_TEX_INST(3) |
      S_SQ_TEX_WORD0_RESOURCE_ID(TERAKAN_SRV_RANGE_IMMEDIATE_CONSTANTS_OR_META_PRIMARY) |
      S_SQ_TEX_WORD0_SRC_GPR(0),
   S_SQ_TEX_WORD1_DST_GPR(0) | S_SQ_TEX_WORD1_DST_SEL_X(TERASCALE_SWIZZLE_X) |
      S_SQ_TEX_WORD1_DST_SEL_Y(TERASCALE_SWIZZLE_Y) |
      S_SQ_TEX_WORD1_DST_SEL_Z(TERASCALE_SWIZZLE_Z) | S_SQ_TEX_WORD1_DST_SEL_W(TERASCALE_SWIZZLE_W),
   S_SQ_TEX_WORD2_SRC_SEL_X(TERASCALE_SWIZZLE_X) | S_SQ_TEX_WORD2_SRC_SEL_Y(TERASCALE_SWIZZLE_Y) |
      S_SQ_TEX_WORD2_SRC_SEL_Z(TERASCALE_SWIZZLE_Z) | S_SQ_TEX_WORD2_SRC_SEL_W(TERASCALE_SWIZZLE_W),
   0,
};

struct terakan_meta_shader const terakan_meta_copy_image_to_db_ps = {
   .r8xx =
      {
         .program = terakan_meta_copy_image_to_db_ps_r8xx,
         .program_size_bytes = sizeof(terakan_meta_copy_image_to_db_ps_r8xx),
         .static_registers =
            {
               .sq_pgm_resources =
                  {
                     S_028844_NUM_GPRS(1) | TERAKAN_META_SQ_PGM_RESOURCES_COMMON,
                     TERAKAN_META_SQ_PGM_RESOURCES_2_COMMON,
                  },
               .stage =
                  {
                     .ps =
                        {
                           .sq_pgm_exports_ps = S_02884C_EXPORT_Z(1),
                           .spi_ps_in_control =
                              {
                                 S_0286CC_NUM_INTERP(1) | S_0286CC_LINEAR_GRADIENT_ENA(1),
                                 S_0286D0_FIXED_PT_POSITION_ENA(1) |
                                    S_0286D0_FIXED_PT_POSITION_ADDR(0),
                              },
                           .spi_baryc_cntl = S_0286E0_LINEAR_CENTER_ENA(1),
                           .cb_shader_mask = 0x0,
                        },
                  },
            },
      },
   .r9xx =
      {
         .program = terakan_meta_copy_image_to_db_ps_r9xx,
         .program_size_bytes = sizeof(terakan_meta_copy_image_to_db_ps_r9xx),
         .static_registers =
            {
               .sq_pgm_resources =
                  {
                     S_028844_NUM_GPRS(1) | TERAKAN_META_SQ_PGM_RESOURCES_COMMON,
                     TERAKAN_META_SQ_PGM_RESOURCES_2_COMMON,
                  },
               .stage =
                  {
                     .ps =
                        {
                           .sq_pgm_exports_ps = S_02884C_EXPORT_Z(1),
                           .spi_ps_in_control =
                              {
                                 S_0286CC_NUM_INTERP(1) | S_0286CC_LINEAR_GRADIENT_ENA(1),
                                 S_0286D0_FIXED_PT_POSITION_ENA(1) |
                                    S_0286D0_FIXED_PT_POSITION_ADDR(0),
                              },
                           .spi_baryc_cntl = S_0286E0_LINEAR_CENTER_ENA(1),
                           .cb_shader_mask = 0x0,
                        },
                  },
            },
      },
   .kcache_used = BITFIELD_BIT(TERAKAN_KCACHE_BUFFER_PUSH_CONSTANTS),
   .primary_meta_srv_used = true,
};

/* Copies between depth / stencil images whose samples are stored in the order of the depth buffer, so
 * they can't be written via the color buffer. The formats of the images are the same, as without
 * `VK_KHR_maintenance8` depth and stencil can be copied only between the same formats.
 *
 * Only sample 0 is copied to a single-sampled image (to resolve to it).
 */
static void
terakan_meta_copy_multisampled_image_to_db(
   struct terakan_gfx_command_writer * const command_writer,
   struct terakan_vk_image const * const dst_image, struct terakan_vk_image const * const src_image,
   uint32_t const region_count, VkImageCopy2 const * const regions)
{
   unsigned const samples_log2 = dst_image->extent.samples_log2;

   struct terakan_image_descriptor_create_info dst_descriptor_create_info = {};
   terakan_vk_image_descriptor_create_info_set_image(&dst_descriptor_create_info, dst_image);
   struct terakan_image_descriptor_create_info src_descriptor_create_info = {};
   terakan_vk_image_descriptor_create_info_set_image(&src_descriptor_create_info, src_image);

   command_writer->post_depth_stencil_image_copy_write_barrier_actions |=
      TERAKAN_BARRIER_ACTION_FLUSH_INV_DB_DATA | TERAKAN_BARRIER_ACTION_FLUSH_INV_DB_META |
      TERAKAN_BARRIER_ACTION_PARTIAL_FLUSH_CP_THROUGH_PS;

   struct terakan_meta_config_draw_begin_options const meta_begin_options = {
      .vgt_primitive_type = V_008958_DI_PT_RECTLIST,
      .cb_and_db_shader_control_mode = TERAKAN_META_CONFIG_DRAW_BEGIN_CB_MODE_DYNAMIC,
      .rasterization =
         {
            .enable = true,
            .db_explicit = true,
            .msaa_num_samples_log2 = samples_log2,
            .msaa_num_anchor_samples_log2 = samples_log2,
         },
   };
   terakan_meta_config_draw_begin(command_writer, &meta_begin_options);
   terakan_meta_config_draw_set_cb_color_control_for_mode(command_writer, V_028808_CB_DISABLE);
   /* `CB_TARGET_MASK` must be zeroed even with the color buffer disabled, so the kernel driver doesn't
    * validate what is bound, which may be UAVs of a dispatch, as RTVs using the previous mask.
    */
   terakan_app_config_draw_set_pending(
      &command_writer->app_config_draw,
      TERAKAN_APP_CONFIG_DRAW_ENTRY_CB_COLOR_RTV_AND_BLEND_CONTROL);
   terakan_hw_config_draw_set_cb_target_mask(&command_writer->hw_config_draw, 0b0);
   terakan_meta_config_draw_set_sq_pgm_vs(command_writer,
                                          TERAKAN_META_SHADER_POSITION_AND_LAYER_FROM_INDEX_VS);
   terakan_meta_config_draw_set_sq_pgm_ps(command_writer, TERAKAN_META_SHADER_COPY_IMAGE_TO_DB_PS);

   int32_t constants[TERAKAN_META_COPY_IMAGE_CONSTS_COUNT] = {};
   alignas(int32_t) char old_constants[sizeof(constants)];
   struct terakan_meta_config_push_constants_state constants_state =
      terakan_meta_config_push_constants_state_init(sizeof(old_constants), old_constants);

   for (uint32_t region_index = 0; region_index < region_count; ++region_index) {
      VkImageCopy2 const * const region = &regions[region_index];

      /* Multisampled images are two-dimensional. */
      src_descriptor_create_info.subresource_range = terakan_vk_image_descriptor_subresource_range(
         region->srcSubresource.mipLevel, 1, region->srcSubresource.baseArrayLayer,
         region->srcSubresource.layerCount);
      dst_descriptor_create_info.subresource_range = terakan_vk_image_descriptor_subresource_range(
         region->dstSubresource.mipLevel, 1, region->dstSubresource.baseArrayLayer,
         src_descriptor_create_info.subresource_range.max_depth_or_layer_count);
      if (unlikely(!terakan_image_descriptor_subresource_range_sanitize(
                      dst_image->extent, &dst_descriptor_create_info.subresource_range, false) ||
                   !terakan_image_descriptor_subresource_range_sanitize(
                      src_image->extent, &src_descriptor_create_info.subresource_range, false))) {
         continue;
      }
      uint16_t const layer_count =
         MIN2(src_descriptor_create_info.subresource_range.max_depth_or_layer_count,
              dst_descriptor_create_info.subresource_range.max_depth_or_layer_count);
      src_descriptor_create_info.subresource_range.max_depth_or_layer_count = layer_count;
      dst_descriptor_create_info.subresource_range.max_depth_or_layer_count = layer_count;

      constants[TERAKAN_META_COPY_IMAGE_CONST_SRC_MINUS_DST_OFFSET_X] =
         region->srcOffset.x - region->dstOffset.x;
      constants[TERAKAN_META_COPY_IMAGE_CONST_SRC_MINUS_DST_OFFSET_Y] =
         region->srcOffset.y - region->dstOffset.y;

      /* Both aspects are bound if the image has them, as their tiling is set up together. */
      struct terakan_image_surface const * dst_stencil_surface = NULL;
      if (dst_image->vk.aspects & VK_IMAGE_ASPECT_STENCIL_BIT) {
         dst_stencil_surface = &dst_image->surface_set.aspects[terakan_vk_image_aspect_surface_index(
            dst_image->vk.aspects, VK_IMAGE_ASPECT_STENCIL_BIT)];
      }
      if (dst_image->vk.aspects & VK_IMAGE_ASPECT_DEPTH_BIT) {
         uint8_t const first_drawn_apart_level =
            dst_image->surface_set.depth_first_drawn_apart_level;
         dst_descriptor_create_info.surface =
            first_drawn_apart_level != 0 &&
                  dst_descriptor_create_info.subresource_range.base_mip_level >=
                     first_drawn_apart_level
               ? &dst_image->surface_set.depth_drawn_apart
               : &dst_image->surface_set.aspects[terakan_vk_image_aspect_surface_index(
                    dst_image->vk.aspects, VK_IMAGE_ASPECT_DEPTH_BIT)];
         dst_descriptor_create_info.view_format = dst_descriptor_create_info.surface->format;
      }
      struct terakan_depth_stencil_descriptor dst_descriptor;
      if (unlikely(!terakan_image_create_depth_stencil_descriptor(
             &dst_descriptor_create_info, dst_stencil_surface, &dst_descriptor))) {
         continue;
      }
      terakan_meta_config_draw_set_db_depth_stencil_buffer(command_writer, dst_image->bo,
                                                           &dst_descriptor);

      u_foreach_bit (aspect_bit_index, region->dstSubresource.aspectMask &
                                          region->srcSubresource.aspectMask & dst_image->vk.aspects &
                                          src_image->vk.aspects &
                                          (VK_IMAGE_ASPECT_DEPTH_BIT | VK_IMAGE_ASPECT_STENCIL_BIT)) {
         VkImageAspectFlagBits const aspect =
            (VkImageAspectFlagBits)((VkImageAspectFlags)1 << aspect_bit_index);

         src_descriptor_create_info.surface =
            &src_image->surface_set
                .aspects[terakan_vk_image_aspect_surface_index(src_image->vk.aspects, aspect)];
         src_descriptor_create_info.view_format = src_descriptor_create_info.surface->format;
         struct terakan_srv_descriptor src_descriptor;
         if (unlikely(!terakan_image_create_srv_descriptor(&src_descriptor_create_info,
                                                           V_030000_SQ_TEX_DIM_2D_ARRAY_MSAA,
                                                           03210u, &src_descriptor))) {
            continue;
         }
         terakan_hw_config_sqk_set_srv_fs(&command_writer->hw_config_sqk,
                                          TERAKAN_SRV_RANGE_IMMEDIATE_CONSTANTS_OR_META_PRIMARY,
                                          src_image->bo, &src_descriptor);

         uint32_t db_shader_control = S_02880C_Z_ORDER(V_02880C_EARLY_Z_THEN_LATE_Z) |
                                      S_02880C_DB_SOURCE_FORMAT(V_02880C_EXPORT_DB_TWO);
         if (aspect == VK_IMAGE_ASPECT_DEPTH_BIT) {
            db_shader_control |= S_02880C_Z_EXPORT_ENABLE(1);
            terakan_meta_config_draw_set_db_depth_control(
               command_writer, S_028800_Z_ENABLE(true) | S_028800_Z_WRITE_ENABLE(true) |
                                  S_028800_ZFUNC(V_028800_STENCILFUNC_ALWAYS));
         } else {
            db_shader_control |= S_02880C_STENCIL_EXPORT_ENABLE(1);
            terakan_meta_config_draw_set_db_stencilrefmask(command_writer, false,
                                                           S_028430_STENCILWRITEMASK(0xFF));
            terakan_meta_config_draw_set_db_depth_control(
               command_writer, S_028800_STENCIL_ENABLE(1) |
                                  S_028800_STENCILFUNC(V_028800_STENCILFUNC_ALWAYS) |
                                  S_028800_STENCILFAIL(V_028800_STENCIL_REPLACE) |
                                  S_028800_STENCILZPASS(V_028800_STENCIL_REPLACE) |
                                  S_028800_STENCILZFAIL(V_028800_STENCIL_REPLACE));
         }
         terakan_meta_config_draw_set_db_shader_control(command_writer, db_shader_control);

         for (uint32_t sample = 0; sample < (uint32_t)1 << samples_log2; ++sample) {
            constants[TERAKAN_META_COPY_IMAGE_CONST_SRC_SAMPLE] = (int32_t)sample;
            terakan_meta_config_draw_update_kcache_push_constants(command_writer, &constants_state,
                                                                  constants, false, true);
            terakan_hw_config_draw_set_pa_sc_aa_mask(&command_writer->hw_config_draw,
                                                     (uint16_t)BITFIELD_BIT(sample));
            terakan_meta_draw_rect(
               command_writer,
               terakan_vk_rect_to_screen_rect(
                  (VkRect2D){.offset = {.x = region->dstOffset.x, .y = region->dstOffset.y},
                             .extent = {.width = region->extent.width,
                                        .height = region->extent.height}},
                  (struct terakan_screen_rect){.bounds = {
                                                   [1] = {u_minify(dst_image->vk.extent.width,
                                                                   region->dstSubresource.mipLevel),
                                                          u_minify(dst_image->vk.extent.height,
                                                                   region->dstSubresource.mipLevel)}}}),
               layer_count);
         }
      }
   }
}

VKAPI_ATTR void VKAPI_CALL
terakan_vk_CmdCopyImage2(VkCommandBuffer const commandBuffer,
                         VkCopyImageInfo2 const * const pCopyImageInfo)
{
   struct terakan_gfx_command_writer * const command_writer =
      terakan_vk_command_buffer_from_handle(commandBuffer)->core.command_writer.gfx;

   struct terakan_vk_image const * const dst_image =
      terakan_vk_image_from_handle(pCopyImageInfo->dstImage);

   if (TERASCALE_FORMATS_EXPAND_3X &
       BITFIELD64_BIT(dst_image->surface_set.aspects[0].format.format)) {
      terakan_meta_copy_expand_3x_image(command_writer, pCopyImageInfo);
      return;
   }

   struct terakan_vk_image const * const src_image =
      terakan_vk_image_from_handle(pCopyImageInfo->srcImage);

   /* Multisampled color images have no FMask, every sample is stored in full, so they are copied
    * sample by sample: each is fetched by its index, and written with only it in the sample mask.
    * Prior to R9xx, the rasterization sample count is also that of the render target.
    */
   unsigned const samples_log2 = dst_image->extent.samples_log2;
   if (unlikely(samples_log2 != src_image->extent.samples_log2)) {
      return;
   }

   /* The samples of a pixel are stored together in the surfaces used by the depth buffer, and apart
    * in all others.
    */
   if (samples_log2 != 0u &&
       (terakan_vk_image_usage_of_all_aspects(&dst_image->vk) &
        VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT) != 0) {
      terakan_meta_copy_multisampled_image_to_db(command_writer, dst_image, src_image,
                                                 pCopyImageInfo->regionCount,
                                                 pCopyImageInfo->pRegions);
      return;
   }

   struct terakan_image_descriptor_create_info dst_descriptor_create_info = {};
   terakan_vk_image_descriptor_create_info_set_image(&dst_descriptor_create_info, dst_image);
   struct terakan_image_descriptor_create_info src_descriptor_create_info = {};
   terakan_vk_image_descriptor_create_info_set_image(&src_descriptor_create_info, src_image);

   terakan_meta_image_copy_src_format_change(command_writer, src_image);

   /* Depth / stencil images are written via the color buffer too. */
   enum terakan_barrier_action_flags const post_copy_barrier_actions =
      TERAKAN_BARRIER_ACTION_FLUSH_INV_CB_RTV_DATA |
      TERAKAN_BARRIER_ACTION_PARTIAL_FLUSH_CP_THROUGH_PS;
   command_writer->post_color_image_copy_write_barrier_actions |= post_copy_barrier_actions;
   command_writer->post_depth_stencil_image_copy_write_barrier_actions |= post_copy_barrier_actions;

   struct terakan_meta_config_draw_begin_options const meta_begin_options = {
      .vgt_primitive_type = V_008958_DI_PT_RECTLIST,
      .cb_and_db_shader_control_mode =
         TERAKAN_META_CONFIG_DRAW_BEGIN_CB_MODE_NORMAL_WITH_RTV_AND_DYNAMIC_DB_SHADER_CONTROL,
      .rasterization =
         {
            .enable = true,
            .msaa_num_samples_log2 = samples_log2,
            .msaa_num_anchor_samples_log2 = samples_log2,
         },
   };
   terakan_meta_config_draw_begin(command_writer, &meta_begin_options);
   terakan_meta_config_draw_set_sq_pgm_vs(command_writer,
                                          TERAKAN_META_SHADER_POSITION_AND_LAYER_FROM_INDEX_VS);
   terakan_meta_config_draw_set_sq_pgm_ps(command_writer, TERAKAN_META_SHADER_COPY_IMAGE_PS);

   int32_t constants[TERAKAN_META_COPY_IMAGE_CONSTS_COUNT] = {};
   alignas(int32_t) char old_constants[sizeof(constants)];
   struct terakan_meta_config_push_constants_state constants_state =
      terakan_meta_config_push_constants_state_init(sizeof(old_constants), old_constants);

   for (uint32_t region_index = 0; region_index < pCopyImageInfo->regionCount; ++region_index) {
      VkImageCopy2 const * const region = &pCopyImageInfo->pRegions[region_index];

      /* Section 49.1.7. "Format Compatibility Classes" of the Vulkan 1.3.283 specification says:
       *
       *     "Copy operations are able to copy between size-compatible formats in different
       *     resources to enable manipulation of data in different formats. The extent used in these
       *     copy operations always matches the source image, and is resized to the expectations of
       *     the block extents noted above for the destination image."
       *
       * The offset must be block-aligned, but offset + extent is limited to the extent of the
       * subresource, which is not block-aligned.
       */
      VkOffset3D const dst_offset_blocks =
         vk_image_offset_to_elements(&dst_image->vk, region->dstOffset);
      VkOffset3D const src_offset_blocks =
         vk_image_offset_to_elements(&src_image->vk, region->srcOffset);
      VkExtent3D const extent_blocks = vk_image_extent_to_elements(&src_image->vk, region->extent);
      VkRect2D const dst_region_rect = {
         .offset = {.x = dst_offset_blocks.x, .y = dst_offset_blocks.y},
         .extent = {.width = extent_blocks.width, .height = extent_blocks.height}};

      constants[TERAKAN_META_COPY_IMAGE_CONST_SRC_MINUS_DST_OFFSET_X] =
         src_offset_blocks.x - dst_region_rect.offset.x;
      constants[TERAKAN_META_COPY_IMAGE_CONST_SRC_MINUS_DST_OFFSET_Y] =
         src_offset_blocks.y - dst_region_rect.offset.y;

      u_foreach_bit (dst_aspect_bit_index, region->dstSubresource.aspectMask) {
         VkImageAspectFlagBits const dst_aspect =
            (VkImageAspectFlagBits)((VkImageAspectFlags)1 << dst_aspect_bit_index);
         int const dst_surface_index =
            terakan_vk_image_aspect_surface_index(dst_image->vk.aspects, dst_aspect);
         /* According to the valid usage rules, the only case where the copy aspect masks may
          * contain multiple aspects is copying between two depth / stencil images. In other cases,
          * only one aspect may be copied, though it may differ between the source and the
          * destination.
          */
         int const src_surface_index = terakan_vk_image_aspect_surface_index(
            src_image->vk.aspects, region->srcSubresource.aspectMask & dst_aspect
                                      ? dst_aspect
                                      : region->srcSubresource.aspectMask);
         if (unlikely(dst_surface_index < 0 || src_surface_index < 0)) {
            continue;
         }
         dst_descriptor_create_info.surface = &dst_image->surface_set.aspects[dst_surface_index];
         dst_descriptor_create_info.view_format = terakan_meta_transfer_image_block_format(
            terascale_format_bytes_per_block[dst_descriptor_create_info.surface->format.format]);
         src_descriptor_create_info.surface = &src_image->surface_set.aspects[src_surface_index];
         src_descriptor_create_info.view_format = terakan_meta_transfer_image_block_format(
            terascale_format_bytes_per_block[src_descriptor_create_info.surface->format.format]);
#if UTIL_ARCH_BIG_ENDIAN
         if (terakan_vk_image_is_little_endian(
             terakan_vk_image_usage_of_all_aspects(&dst_image->vk))) {
            dst_descriptor_create_info.view_format.host_endian_swap =
               dst_descriptor_create_info.surface->format.host_endian_swap;
         }
         if (terakan_vk_image_is_little_endian(
             terakan_vk_image_usage_of_all_aspects(&src_image->vk))) {
            src_descriptor_create_info.view_format.host_endian_swap =
               src_descriptor_create_info.surface->format.host_endian_swap;
         }
         if (dst_descriptor_create_info.view_format.host_endian_swap ==
             src_descriptor_create_info.view_format.host_endian_swap) {
            dst_descriptor_create_info.view_format.host_endian_swap = TERASCALE_ENDIAN_SWAP_NONE;
            src_descriptor_create_info.view_format.host_endian_swap = TERASCALE_ENDIAN_SWAP_NONE;
         }
#endif

         src_descriptor_create_info.subresource_range =
            terakan_vk_image_descriptor_subresource_range(
               region->srcSubresource.mipLevel, 1,
               src_image->extent.is_3d ? (uint32_t)region->srcOffset.z
                                       : region->srcSubresource.baseArrayLayer,
               src_image->extent.is_3d ? region->extent.depth : region->srcSubresource.layerCount);
         dst_descriptor_create_info.subresource_range =
            terakan_vk_image_descriptor_subresource_range(
               region->dstSubresource.mipLevel, 1,
               dst_image->extent.is_3d ? (uint32_t)region->dstOffset.z
                                       : region->dstSubresource.baseArrayLayer,
               src_descriptor_create_info.subresource_range.max_depth_or_layer_count);
         if (unlikely(
                !terakan_image_descriptor_subresource_range_sanitize(
                   dst_image->extent, &dst_descriptor_create_info.subresource_range, false) ||
                !terakan_image_descriptor_subresource_range_sanitize(
                   src_image->extent, &src_descriptor_create_info.subresource_range, false))) {
            continue;
         }
         /* To avoid sanitizing the subresource range at every slice subrange iteration for
          * #MemoryIntegrity.
          */
         src_descriptor_create_info.subresource_range.max_depth_or_layer_count =
            MIN2(src_descriptor_create_info.subresource_range.max_depth_or_layer_count,
                 dst_descriptor_create_info.subresource_range.max_depth_or_layer_count);
         dst_descriptor_create_info.subresource_range.max_depth_or_layer_count =
            src_descriptor_create_info.subresource_range.max_depth_or_layer_count;

         struct terakan_srv_descriptor src_descriptor;
         if (unlikely(!terakan_image_create_srv_descriptor(&src_descriptor_create_info,
                                                           samples_log2 != 0u
                                                              ? V_030000_SQ_TEX_DIM_2D_ARRAY_MSAA
                                                              : V_030000_SQ_TEX_DIM_2D_ARRAY,
                                                           03210u, &src_descriptor))) {
            continue;
         }

         do {
            struct terakan_color_descriptor dst_descriptor;
            uint16_t const dst_descriptor_slices = terakan_image_create_color_descriptor(
               &dst_descriptor_create_info, V_028C70_TEXTURE2DARRAY, &dst_descriptor, NULL);
            if (unlikely(dst_descriptor_slices == 0)) {
               break;
            }
            terakan_meta_config_draw_set_cb_rtvs_and_db_shader_control(
               command_writer, 0xF, &dst_image->bo, &dst_descriptor, NULL,
               TERAKAN_SHADER_DB_SHADER_CONTROL_IDENTITY);

            terakan_hw_config_sqk_set_srv_fs(&command_writer->hw_config_sqk,
                                             TERAKAN_SRV_RANGE_IMMEDIATE_CONSTANTS_OR_META_PRIMARY,
                                             src_image->bo, &src_descriptor);

            for (uint32_t sample = 0; sample < (uint32_t)1 << samples_log2; ++sample) {
               constants[TERAKAN_META_COPY_IMAGE_CONST_SRC_SAMPLE] = (int32_t)sample;
               terakan_meta_config_draw_update_kcache_push_constants(
                  command_writer, &constants_state, constants, false, true);
               terakan_hw_config_draw_set_pa_sc_aa_mask(&command_writer->hw_config_draw,
                                                        (uint16_t)BITFIELD_BIT(sample));
               terakan_meta_draw_rect(
                  command_writer,
                  terakan_vk_rect_to_screen_rect(
                     dst_region_rect,
                     (struct terakan_screen_rect){
                        .bounds = {[1] = {G_028C78_WIDTH_MAX(dst_descriptor.dim) + 1,
                                          G_028C78_HEIGHT_MAX(dst_descriptor.dim) + 1}}}),
                  dst_descriptor_slices);
            }

            dst_descriptor_create_info.subresource_range.base_z_or_array_layer +=
               dst_descriptor_slices;
            dst_descriptor_create_info.subresource_range.max_depth_or_layer_count -=
               dst_descriptor_slices;
            src_descriptor.srv[5] = (src_descriptor.srv[5] & C_030014_BASE_ARRAY) |
                                    S_030014_BASE_ARRAY(G_030014_BASE_ARRAY(src_descriptor.srv[5]) +
                                                        dst_descriptor_slices);
         } while (dst_descriptor_create_info.subresource_range.max_depth_or_layer_count != 0);
      }
   }

   terakan_meta_image_copy_src_format_change(command_writer, src_image);
}

void
terakan_meta_copy_depth_drawn_apart(struct terakan_gfx_command_writer * const command_writer,
                                    struct terakan_vk_image const * const image,
                                    uint8_t const level, uint16_t const first_layer,
                                    uint16_t const layer_count, bool const back)
{
   struct terakan_image_surface const * const in_image =
      &image->surface_set.aspects[terakan_vk_image_aspect_surface_index(
         image->vk.aspects, VK_IMAGE_ASPECT_DEPTH_BIT)];
   struct terakan_image_surface const * const apart = &image->surface_set.depth_drawn_apart;

   struct terakan_image_descriptor_create_info dst_descriptor_create_info = {
      .surface = back ? in_image : apart,
      .view_format = terakan_meta_transfer_image_block_format(
         terascale_format_bytes_per_block[in_image->format.format]),
      .subresource_range = {.base_mip_level = level,
                            .max_level_count = 1,
                            .base_z_or_array_layer = first_layer,
                            .max_depth_or_layer_count = layer_count},
   };
   terakan_vk_image_descriptor_create_info_set_image(&dst_descriptor_create_info, image);
   struct terakan_color_descriptor dst_descriptor;
   uint16_t const slices = terakan_image_create_color_descriptor(
      &dst_descriptor_create_info, V_028C70_TEXTURE2DARRAY, &dst_descriptor, NULL);

   /* The texture hardware works out the pitch of all mip levels but the first by itself, so what is
    * apart is fetched as an image with only one level.
    */
   struct terakan_image_descriptor_create_info src_descriptor_create_info =
      dst_descriptor_create_info;
   src_descriptor_create_info.surface = back ? apart : in_image;
   struct terakan_image_surface apart_alone;
   if (back) {
      apart_alone = *apart;
      apart_alone.levels[0] = apart->levels[level];
      src_descriptor_create_info.surface = &apart_alone;
      src_descriptor_create_info.image_extent.width =
         (uint16_t)apart_alone.levels[0].aligned_extent_surfels[0];
      src_descriptor_create_info.image_extent.height =
         (uint16_t)apart_alone.levels[0].aligned_extent_surfels[1];
      src_descriptor_create_info.image_extent.levels = 1;
      src_descriptor_create_info.subresource_range.base_mip_level = 0;
   }
   struct terakan_srv_descriptor src_descriptor;
   if (unlikely(slices < layer_count ||
                !terakan_image_create_srv_descriptor(&src_descriptor_create_info,
                                                     V_030000_SQ_TEX_DIM_2D_ARRAY, 03210u,
                                                     &src_descriptor))) {
      return;
   }

   /* What was drawn to has to be in memory, and not in the texture cache as it was before. */
   terakan_barrier_emit_actions_unconditionally(
      command_writer,
      TERAKAN_BARRIER_ACTION_FLUSH_INV_DB_DATA | TERAKAN_BARRIER_ACTION_FLUSH_INV_DB_META |
         TERAKAN_BARRIER_ACTION_FLUSH_INV_CB_RTV_DATA |
         TERAKAN_BARRIER_ACTION_PARTIAL_FLUSH_CP_THROUGH_PS | TERAKAN_BARRIER_ACTION_INV_TC);

   static struct terakan_meta_config_draw_begin_options const meta_begin_options = {
      .vgt_primitive_type = V_008958_DI_PT_RECTLIST,
      .cb_and_db_shader_control_mode =
         TERAKAN_META_CONFIG_DRAW_BEGIN_CB_MODE_NORMAL_WITH_RTV_AND_DYNAMIC_DB_SHADER_CONTROL,
      .rasterization = {.enable = true},
   };
   terakan_meta_config_draw_begin(command_writer, &meta_begin_options);
   terakan_meta_config_draw_set_sq_pgm_vs(command_writer,
                                          TERAKAN_META_SHADER_POSITION_AND_LAYER_FROM_INDEX_VS);
   terakan_meta_config_draw_set_sq_pgm_ps(command_writer, TERAKAN_META_SHADER_COPY_IMAGE_PS);
   int32_t const constants[TERAKAN_META_COPY_IMAGE_CONSTS_COUNT] = {};
   alignas(int32_t) char old_constants[sizeof(constants)];
   struct terakan_meta_config_push_constants_state constants_state =
      terakan_meta_config_push_constants_state_init(sizeof(old_constants), old_constants);
   terakan_meta_config_draw_update_kcache_push_constants(command_writer, &constants_state,
                                                         constants, false, true);
   terakan_meta_config_draw_set_cb_rtvs_and_db_shader_control(
      command_writer, 0xF, &image->bo, &dst_descriptor, NULL,
      TERAKAN_SHADER_DB_SHADER_CONTROL_IDENTITY);
   terakan_hw_config_sqk_set_srv_fs(&command_writer->hw_config_sqk,
                                    TERAKAN_SRV_RANGE_IMMEDIATE_CONSTANTS_OR_META_PRIMARY,
                                    image->bo, &src_descriptor);
   terakan_meta_draw_rect(
      command_writer,
      (struct terakan_screen_rect){.bounds = {[1] = {G_028C78_WIDTH_MAX(dst_descriptor.dim) + 1,
                                                     G_028C78_HEIGHT_MAX(dst_descriptor.dim) + 1}}},
      layer_count);

   /* The application's barriers are for the depth buffer, not for this. */
   terakan_barrier_emit_actions_unconditionally(
      command_writer, TERAKAN_BARRIER_ACTION_FLUSH_INV_CB_RTV_DATA |
                         TERAKAN_BARRIER_ACTION_PARTIAL_FLUSH_CP_THROUGH_PS);
}

void
terakan_meta_resolve_depth_stencil_attachment(
   struct terakan_gfx_command_writer * const command_writer,
   struct terakan_vk_image_view const * const src_view,
   struct terakan_vk_image_view const * const dst_view, VkImageAspectFlagBits const aspect,
   VkRect2D const area, uint32_t const first_layer, uint32_t layer_count)
{
   struct terakan_vk_image const * const src_image =
      container_of(src_view->vk.image, struct terakan_vk_image const, vk);
   struct terakan_vk_image const * const dst_image =
      container_of(dst_view->vk.image, struct terakan_vk_image const, vk);
   if (src_image->extent.samples_log2 == 0u || dst_image->extent.samples_log2 != 0u ||
       src_image->bo == NULL || dst_image->bo == NULL ||
       !(src_image->vk.aspects & dst_image->vk.aspects & aspect) ||
       first_layer >= src_view->vk.layer_count || first_layer >= dst_view->vk.layer_count) {
      return;
   }
   layer_count = MIN3(layer_count, src_view->vk.layer_count - first_layer,
                      dst_view->vk.layer_count - first_layer);
   uint32_t const dst_level = dst_view->vk.base_mip_level;
   uint32_t const dst_layer = dst_view->vk.base_array_layer + first_layer;

   uint8_t const first_drawn_apart_level = dst_image->surface_set.depth_first_drawn_apart_level;
   bool const drawn_apart = aspect == VK_IMAGE_ASPECT_DEPTH_BIT && first_drawn_apart_level != 0 &&
                            dst_level >= first_drawn_apart_level;
   if (drawn_apart) {
      /* For what is outside the area. */
      terakan_meta_copy_depth_drawn_apart(command_writer, dst_image, (uint8_t)dst_level,
                                          (uint16_t)dst_layer, (uint16_t)layer_count, false);
   }

   /* What was drawn to the multisampled attachment has to be in memory, and not in the texture
    * cache as it was before, when it's fetched.
    */
   terakan_barrier_emit_actions_unconditionally(
      command_writer,
      TERAKAN_BARRIER_ACTION_FLUSH_INV_DB_DATA | TERAKAN_BARRIER_ACTION_FLUSH_INV_DB_META |
         TERAKAN_BARRIER_ACTION_FLUSH_INV_CB_RTV_DATA |
         TERAKAN_BARRIER_ACTION_PARTIAL_FLUSH_CP_THROUGH_PS | TERAKAN_BARRIER_ACTION_INV_TC);

   VkImageCopy2 const region = {
      .sType = VK_STRUCTURE_TYPE_IMAGE_COPY_2,
      .srcSubresource = {.aspectMask = aspect,
                         .mipLevel = src_view->vk.base_mip_level,
                         .baseArrayLayer = src_view->vk.base_array_layer + first_layer,
                         .layerCount = layer_count},
      .srcOffset = {.x = area.offset.x, .y = area.offset.y},
      .dstSubresource = {.aspectMask = aspect,
                         .mipLevel = dst_level,
                         .baseArrayLayer = dst_layer,
                         .layerCount = layer_count},
      .dstOffset = {.x = area.offset.x, .y = area.offset.y},
      .extent = {.width = area.extent.width, .height = area.extent.height, .depth = 1},
   };
   terakan_meta_copy_multisampled_image_to_db(command_writer, dst_image, src_image, 1, &region);

   if (drawn_apart) {
      terakan_meta_copy_depth_drawn_apart(command_writer, dst_image, (uint8_t)dst_level,
                                          (uint16_t)dst_layer, (uint16_t)layer_count, true);
   }

   /* For the application, resolving is writing to a color attachment even for depth and stencil, so
    * its barriers won't flush the depth buffer.
    */
   command_writer->pending_barrier_actions |=
      TERAKAN_BARRIER_ACTION_FLUSH_INV_DB_DATA | TERAKAN_BARRIER_ACTION_FLUSH_INV_DB_META |
      TERAKAN_BARRIER_ACTION_FLUSH_INV_CB_RTV_DATA |
      TERAKAN_BARRIER_ACTION_PARTIAL_FLUSH_CP_THROUGH_PS | TERAKAN_BARRIER_ACTION_INV_TC;
}
