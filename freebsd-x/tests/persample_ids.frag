#version 450
/* What the built-ins say about the sample. */
layout(location = 0) out vec4 o;
void main() { o = vec4(gl_SampleID, gl_SamplePosition * 128.0, gl_SampleMaskIn[0]) / 255.0; }
