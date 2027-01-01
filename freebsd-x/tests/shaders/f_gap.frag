#version 450
/* Writes to the first and the third picture only, and the second time to their left halves. */
layout(push_constant) uniform Push { float again; } push;
layout(location = 0) out vec4 first;
layout(location = 2) out vec4 third;
void main() {
   if (push.again > 0.5 && gl_FragCoord.x > 16.0) discard;
   first = vec4(1.0, push.again, 0.0, 1.0);
   third = vec4(0.0, push.again, 1.0, 1.0);
}
