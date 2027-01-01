#version 450
/* Counts the runs, and the samples they are for. */
layout(push_constant) uniform Push { int which; } push;
layout(set = 0, binding = 0) buffer Counts { uint counts[]; };
void main() {
   atomicAdd(counts[push.which * 2], 1u);
   atomicAdd(counts[push.which * 2 + 1], uint(bitCount(gl_SampleMaskIn[0])));
}
