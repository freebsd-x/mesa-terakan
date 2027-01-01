#version 450
/* Instance 0 covers everything; 1 is the upper left half. */
void main() {
   vec2 p = vec2(gl_VertexIndex == 1, gl_VertexIndex == 2);
   gl_Position = vec4(p * (gl_InstanceIndex == 0 ? 4.0 : 2.0) - 1.0, 0.0, 1.0);
}
