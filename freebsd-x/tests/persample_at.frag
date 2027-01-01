#version 450
/* Interpolation at the sample with its number, and at an offset. */
layout(location = 0) in vec2 pixels;
layout(location = 0) out vec4 o;
void main()
{
   o = vec4(fract(interpolateAtSample(pixels, gl_SampleID)), fract(interpolateAtOffset(pixels, vec2(0.25, -0.125)))) * 128.0 / 255.0;
}
