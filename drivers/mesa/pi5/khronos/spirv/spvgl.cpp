// spvgl: feeds OpenGL-flavoured SPIR-V (glslang -G) to the GL driver through GL_ARB_gl_spirv
// (glShaderBinary + glSpecializeShaderARB) and links a program for each module, on a surfaceless
// EGL desktop GL context. Fragment and geometry modules are linked with a built-in SPIR-V vertex shader.
// Lines: "PASS|FAIL|SKIP <file> <reason>", final "TOTAL pass N fail N skip N".
// SPDX-License-Identifier: MIT
#include <EGL/egl.h>
#include <EGL/eglext.h>
#define GL_GLEXT_PROTOTYPES 1
#include <GL/gl.h>
#include <GL/glext.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include "vs_min_gl.h"

static PFNGLSPECIALIZESHADERARBPROC spec;

static uint32_t *load(const char *p, size_t *n) {
  FILE *f = fopen(p, "rb"); if (!f) return NULL;
  fseek(f, 0, SEEK_END); long s = ftell(f); fseek(f, 0, SEEK_SET);
  uint32_t *b = static_cast<uint32_t *>(malloc(s + 4)); if (fread(b, 1, s, f) != (size_t)s) { fclose(f); free(b); return NULL; }
  fclose(f); *n = s; return b;
}
static int entry(const uint32_t *w, size_t n, uint32_t *model, char *name) {
  if (n < 5 || w[0] != 0x07230203) return 0;
  for (size_t i = 5; i < n;) { uint32_t op = w[i] & 0xffff, len = w[i] >> 16; if (!len) return 0;
    if (op == 15) { *model = w[i+1]; strncpy(name, (const char *)&w[i+3], 63); name[63] = 0; return 1; } i += len; }
  return 0;
}
static GLuint shader(GLenum st, const void *c, size_t n, const char *ep, char *why) {
  GLuint s = glCreateShader(st);
  glShaderBinary(1, &s, GL_SHADER_BINARY_FORMAT_SPIR_V_ARB, c, (GLsizei)n);
  spec(s, ep, 0, 0, 0);
  GLint ok = 0; glGetShaderiv(s, GL_COMPILE_STATUS, &ok);
  if (!ok) { char log[256] = ""; glGetShaderInfoLog(s, sizeof log, 0, log); for (char *p = log; *p; p++) if (*p == '\n') *p = ' ';
    snprintf(why, 160, "specialize: %.140s", log); glDeleteShader(s); return 0; }
  return s;
}

int main(int argc, char **argv) {
  EGLDisplay d = eglGetPlatformDisplay(EGL_PLATFORM_SURFACELESS_MESA, EGL_DEFAULT_DISPLAY, NULL);
  if (!eglInitialize(d, 0, 0)) { puts("ERROR egl"); return 1; }
  eglBindAPI(EGL_OPENGL_API);
  EGLint ca[] = { EGL_CONTEXT_MAJOR_VERSION, 4, EGL_CONTEXT_MINOR_VERSION, 0, EGL_CONTEXT_OPENGL_PROFILE_MASK, EGL_CONTEXT_OPENGL_CORE_PROFILE_BIT, EGL_NONE };
  EGLContext c = eglCreateContext(d, EGL_NO_CONFIG_KHR, EGL_NO_CONTEXT, ca);
  if (!c || !eglMakeCurrent(d, EGL_NO_SURFACE, EGL_NO_SURFACE, c)) { puts("ERROR context"); return 1; }
  fprintf(stderr, "GL %s / %s\n", glGetString(GL_VERSION), glGetString(GL_RENDERER));
  spec = (PFNGLSPECIALIZESHADERARBPROC)eglGetProcAddress("glSpecializeShaderARB");
  if (!spec) { puts("ERROR no GL_ARB_gl_spirv"); return 1; }
  int pass = 0, fail = 0, skip = 0; char why[160];
  for (int i = 1; i < argc; i++) {
    size_t sz; uint32_t *m = load(argv[i], &sz); uint32_t em = 99; char nm[64];
    why[0] = 0;
    if (!m || !entry(m, sz / 4, &em, nm)) { printf("SKIP %s unreadable\n", argv[i]); skip++; free(m); continue; }
    GLenum st = em == 0 ? GL_VERTEX_SHADER : em == 4 ? GL_FRAGMENT_SHADER : em == 5 ? GL_COMPUTE_SHADER : em == 3 ? GL_GEOMETRY_SHADER : em == 1 ? GL_TESS_CONTROL_SHADER : em == 2 ? GL_TESS_EVALUATION_SHADER : 0;
    if (!st) { printf("SKIP %s model-%u\n", argv[i], em); skip++; free(m); continue; }
    GLuint p = glCreateProgram(), s = shader(st, m, sz, nm, why), v = 0; int ok = 0;
    if (s) {
      glAttachShader(p, s);
      if (st == GL_FRAGMENT_SHADER || st == GL_GEOMETRY_SHADER) { v = shader(GL_VERTEX_SHADER, vs_min_gl, sizeof vs_min_gl, "main", why); if (v) glAttachShader(p, v); }
      glLinkProgram(p); GLint l = 0; glGetProgramiv(p, GL_LINK_STATUS, &l);
      if (l) ok = 1; else { char log[256] = ""; glGetProgramInfoLog(p, sizeof log, 0, log); for (char *q = log; *q; q++) if (*q == '\n') *q = ' '; snprintf(why, sizeof why, "link: %.140s", log); }
    }
    GLenum e = glGetError(); if (e && ok) { ok = 0; snprintf(why, sizeof why, "glError 0x%x", e); }
    printf("%s %s %s\n", ok ? "PASS" : "FAIL", argv[i], why); fflush(stdout); ok ? pass++ : fail++;
    glDeleteProgram(p); if (s) glDeleteShader(s); if (v) glDeleteShader(v); free(m);
  }
  printf("TOTAL pass %d fail %d skip %d\n", pass, fail, skip);
  return fail ? 1 : 0;
}
