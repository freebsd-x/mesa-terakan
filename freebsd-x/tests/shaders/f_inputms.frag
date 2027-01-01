#version 450
layout(input_attachment_index=0,set=0,binding=17) uniform subpassInputMS s;layout(location=0) out vec4 c;void main(){c=subpassLoad(s,2);}