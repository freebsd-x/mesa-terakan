#version 450
/* No alpha is written: it is 1 by alphaToOne all the same. */
layout(location = 0) out vec3 o;
void main() { o = vec3(1.0, 0.0, 0.0); }
