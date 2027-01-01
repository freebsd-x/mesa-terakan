#version 450
layout(location=0) in vec4 v;layout(location=0) out vec4 c;void main(){c=v;gl_SampleMask[0]=int(v.x);}