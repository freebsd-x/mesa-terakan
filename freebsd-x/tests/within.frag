#version 450
/* The depth and the stencil at the pixel, twice: which pair is written is up to the pipeline. The
 * depth is scaled by a push constant and by a table, which a copy made in between must not disturb.
 */
layout(input_attachment_index = 0, set = 0, binding = 0) uniform subpassInput depth;
layout(input_attachment_index = 0, set = 0, binding = 1) uniform usubpassInput stencil;
layout(push_constant) uniform Push { layout(offset = 4) float scale; } push;
layout(location = 0) out vec4 color;
const float table[8] = float[8](1.0, 0.5, 0.25, 0.75, 0.125, 0.625, 0.375, 0.875);
void main() {
   vec2 both = vec2(subpassLoad(depth).r * push.scale * table[int(gl_FragCoord.x) & 7], float(subpassLoad(stencil).r) / 255.0);
   color = both.xyxy;
}
