/* -*- mesa-c++  -*-
 * Copyright 2022 Collabora LTD
 * Author: Gert Wollny <gert.wollny@collabora.com>
 * SPDX-License-Identifier: MIT
 */

#ifndef OPTIMIZER_H
#define OPTIMIZER_H

#include "sfn_shader.h"

namespace r600 {

bool
dead_code_elimination(Shader& shader);
bool
copy_propagation_fwd(Shader& shader);
bool
copy_propagation_backward(Shader& shader);
bool
simplify_source_vectors(Shader& sh);

bool
optimize(Shader& shader);

/* Without this, fetches of only one value all write it to the x channel, so
 * that shaders with many of them may run out of registers with most of the
 * other three channels unused. To be called once, before scheduling.
 */
void
distribute_scalar_fetch_results(Shader& shader);

} // namespace r600

#endif // OPTIMIZER_H
