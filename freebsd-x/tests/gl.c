/* Tries the OpenGL driver, which shares its shader compiler with Terakan: draws off-screen, without
 * a window, and checks the colours. The shader has a texture, a uniform array with a changing index,
 * a loop and a condition, and discards a part.
 *   cc -o gl gl.c -I/usr/local/include -L<built>/src/egl -lEGL
 *   (LD_LIBRARY_PATH to the built EGL, gallium and gbm; EGL_PLATFORM=surfaceless)
 * TRY_ON_CPU=1 takes a software driver too.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <GLES3/gl3.h>

#define GL(ret, name, args) static ret (*p_##name) args;
#define FUNCTIONS \
   F(const GLubyte *, glGetString, (GLenum)) F(GLuint, glCreateShader, (GLenum)) \
   F(void, glShaderSource, (GLuint, GLsizei, const GLchar * const *, const GLint *)) F(void, glCompileShader, (GLuint)) \
   F(void, glGetShaderiv, (GLuint, GLenum, GLint *)) F(void, glGetShaderInfoLog, (GLuint, GLsizei, GLsizei *, GLchar *)) \
   F(GLuint, glCreateProgram, (void)) F(void, glAttachShader, (GLuint, GLuint)) F(void, glLinkProgram, (GLuint)) \
   F(void, glGetProgramiv, (GLuint, GLenum, GLint *)) F(void, glUseProgram, (GLuint)) \
   F(GLint, glGetUniformLocation, (GLuint, const GLchar *)) F(void, glUniform4fv, (GLint, GLsizei, const GLfloat *)) \
   F(void, glUniform1i, (GLint, GLint)) F(void, glGenTextures, (GLsizei, GLuint *)) F(void, glBindTexture, (GLenum, GLuint)) \
   F(void, glTexImage2D, (GLenum, GLint, GLint, GLsizei, GLsizei, GLint, GLenum, GLenum, const void *)) \
   F(void, glTexParameteri, (GLenum, GLenum, GLint)) F(void, glGenFramebuffers, (GLsizei, GLuint *)) \
   F(void, glBindFramebuffer, (GLenum, GLuint)) F(void, glFramebufferTexture2D, (GLenum, GLenum, GLenum, GLuint, GLint)) \
   F(GLenum, glCheckFramebufferStatus, (GLenum)) F(void, glViewport, (GLint, GLint, GLsizei, GLsizei)) \
   F(void, glClearColor, (GLfloat, GLfloat, GLfloat, GLfloat)) F(void, glClear, (GLbitfield)) \
   F(void, glDrawArrays, (GLenum, GLint, GLsizei)) F(void, glReadPixels, (GLint, GLint, GLsizei, GLsizei, GLenum, GLenum, void *)) \
   F(GLenum, glGetError, (void)) F(void, glGenVertexArrays, (GLsizei, GLuint *)) F(void, glBindVertexArray, (GLuint))
#define F GL
FUNCTIONS
#undef F

static char const vs[] = "#version 300 es\nvoid main() { vec2 p = vec2(gl_VertexID == 1 ? 3.0 : -1.0, gl_VertexID == 2 ? 3.0 : -1.0); gl_Position = vec4(p, 0.0, 1.0); }\n";
/* Columns 0..3 (16 pixels each) take colour c of the array; the lower half is from the texture;
 * the top 8 rows are discarded; the loop adds 1/255 to blue for each column. */
static char const fs[] = "#version 300 es\nprecision highp float; precision highp int;\nuniform vec4 colours[4]; uniform sampler2D tex; out vec4 o;\n"
   "void main() { ivec2 p = ivec2(gl_FragCoord.xy); int c = p.x / 16; if (p.y >= 56) discard;\n"
   " vec4 v = colours[c]; if (p.y < 32) v = texelFetch(tex, ivec2(c, 0), 0);\n"
   " for (int i = 0; i < c; ++i) v.b += 1.0 / 255.0; o = v; }\n";

static GLuint shader(GLenum type, char const * source)
{
   GLuint const s = p_glCreateShader(type);
   p_glShaderSource(s, 1, &source, NULL);
   p_glCompileShader(s);
   GLint ok = 0;
   p_glGetShaderiv(s, GL_COMPILE_STATUS, &ok);
   if (!ok) { char log[1000] = ""; p_glGetShaderInfoLog(s, sizeof(log), NULL, log); printf("FAIL  shader: %s\n", log); exit(2); }
   return s;
}

int main(void)
{
   EGLDisplay const d = eglGetPlatformDisplay(EGL_PLATFORM_SURFACELESS_MESA, EGL_DEFAULT_DISPLAY, NULL);
   if (d == EGL_NO_DISPLAY || !eglInitialize(d, NULL, NULL)) { printf("FAIL  no display (0x%x)\n", eglGetError()); return 2; }
   eglBindAPI(EGL_OPENGL_ES_API);
   EGLint const config_attributes[] = {EGL_RENDERABLE_TYPE, EGL_OPENGL_ES3_BIT, EGL_SURFACE_TYPE, 0, EGL_NONE};
   EGLConfig config; EGLint n = 0;
   if (!eglChooseConfig(d, config_attributes, &config, 1, &n) || n == 0) { printf("FAIL  no config\n"); return 2; }
   EGLint const context_attributes[] = {EGL_CONTEXT_CLIENT_VERSION, 3, EGL_NONE};
   EGLContext const c = eglCreateContext(d, config, EGL_NO_CONTEXT, context_attributes);
   if (c == EGL_NO_CONTEXT || !eglMakeCurrent(d, EGL_NO_SURFACE, EGL_NO_SURFACE, c)) { printf("FAIL  no context (0x%x)\n", eglGetError()); return 2; }
#define F(ret, name, args) p_##name = (ret (*) args)eglGetProcAddress(#name); if (!p_##name) { printf("FAIL  no " #name "\n"); return 2; }
   FUNCTIONS
#undef F
   char const * const renderer = (char const *)p_glGetString(GL_RENDERER);
   printf("device: %s, %s\n", renderer, p_glGetString(GL_VERSION));
   if ((strstr(renderer, "llvmpipe") || strstr(renderer, "softpipe")) && getenv("TRY_ON_CPU") == NULL) { printf("FAIL  that is not the card\n"); return 2; }

   GLuint const program = p_glCreateProgram();
   p_glAttachShader(program, shader(GL_VERTEX_SHADER, vs));
   p_glAttachShader(program, shader(GL_FRAGMENT_SHADER, fs));
   p_glLinkProgram(program);
   GLint linked = 0;
   p_glGetProgramiv(program, GL_LINK_STATUS, &linked);
   if (!linked) { printf("FAIL  link\n"); return 2; }

   static GLubyte const colours[4][4] = {{255, 0, 0, 255}, {0, 255, 0, 255}, {0, 0, 200, 255}, {51, 102, 153, 255}};
   static GLubyte const texels[4][4] = {{10, 20, 30, 255}, {40, 50, 60, 255}, {70, 80, 90, 255}, {100, 110, 120, 255}};
   GLfloat floats[4][4];
   for (int i = 0; i < 16; ++i) floats[i / 4][i % 4] = colours[i / 4][i % 4] / 255.0f;
   GLuint textures[2], framebuffer, array;
   p_glGenVertexArrays(1, &array);
   p_glBindVertexArray(array);
   p_glGenTextures(2, textures);
   p_glBindTexture(GL_TEXTURE_2D, textures[1]);
   p_glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, 64, 64, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);
   p_glGenFramebuffers(1, &framebuffer);
   p_glBindFramebuffer(GL_FRAMEBUFFER, framebuffer);
   p_glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, textures[1], 0);
   if (p_glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE) { printf("FAIL  framebuffer\n"); return 2; }
   p_glBindTexture(GL_TEXTURE_2D, textures[0]);
   p_glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, 4, 1, 0, GL_RGBA, GL_UNSIGNED_BYTE, texels);
   p_glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
   p_glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);

   p_glViewport(0, 0, 64, 64);
   p_glClearColor(1.0f, 1.0f, 1.0f, 1.0f);
   p_glClear(GL_COLOR_BUFFER_BIT);
   p_glUseProgram(program);
   p_glUniform4fv(p_glGetUniformLocation(program, "colours"), 4, &floats[0][0]);
   p_glUniform1i(p_glGetUniformLocation(program, "tex"), 0);
   p_glDrawArrays(GL_TRIANGLES, 0, 3);
   static GLubyte pixels[64][64][4];
   p_glReadPixels(0, 0, 64, 64, GL_RGBA, GL_UNSIGNED_BYTE, pixels);

   static char const * const parts[3] = {"texture", "uniform array", "discarded"};
   int failures = 0;
   for (int part = 0; part < 3; ++part) {
      int wrong = 0, x0 = -1, y0 = -1;
      for (int y = part == 0 ? 0 : part == 1 ? 32 : 56; y < (part == 0 ? 32 : part == 1 ? 56 : 64); ++y)
         for (int x = 0; x < 64; ++x) {
            int const k = x / 16;
            for (int i = 0; i < 4; ++i) {
               int want = part == 2 ? 255 : part == 1 ? colours[k][i] : texels[k][i];
               if (part != 2 && i == 2) want += k;
               if (abs(pixels[y][x][i] - want) > 1) { if (!wrong++) { x0 = x; y0 = y; } }
            }
         }
      if (wrong) printf("FAIL  %s: %d values wrong, first at %d,%d: %u %u %u %u\n", parts[part], wrong, x0, y0, pixels[y0][x0][0], pixels[y0][x0][1], pixels[y0][x0][2], pixels[y0][x0][3]);
      else printf("ok    %s\n", parts[part]);
      failures += wrong != 0;
   }
   GLenum const error = p_glGetError();
   if (error) { printf("FAIL  GL error 0x%x\n", error); ++failures; }
   eglMakeCurrent(d, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
   eglTerminate(d);
   printf(failures ? "FAILED: %d\n" : "all passed\n", failures);
   return failures != 0;
}
