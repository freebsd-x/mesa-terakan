#version 450
/* Nothing of the sample: it is up to the pipeline whether there is an invocation for each. */
layout(location = 0) out vec4 o;
void main() { o = vec4(fract(gl_FragCoord.xy) * 128.0, gl_SampleMaskIn[0], 0.0) / 255.0; }
