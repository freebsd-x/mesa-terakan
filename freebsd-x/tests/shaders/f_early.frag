#version 450
layout(early_fragment_tests) in;layout(location=0) in vec4 v;layout(location=0) out vec4 c;layout(set=0,binding=0) buffer B{uint u[];} b;void main(){c=v;atomicAdd(b.u[0],1u);}