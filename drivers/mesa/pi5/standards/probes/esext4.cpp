// Pi 5 standards lane: GPU checks for NV_explicit_attrib_location, NV_shadow_samplers_cube, NV_texture_npot_2D_mipmap and
// OES_compressed_ETC1_RGB8_sub_texture, from GLSL ES 1.00 shaders on an ES 2 context. Prints ESEXT4 pass=N fail=M skip=K.
#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <GLES3/gl32.h>
#include <GLES2/gl2ext.h>
#include <cstdio>
#include <cstring>
#include <cstdlib>
#include <vector>
static int np, nf, ns;
static void res(const char *n, bool ok, const char *d) { printf("%s %s %s\n", ok ? "PASS" : "FAIL", n, d); ok ? np++ : nf++; }
static bool has(const char *e) { const char *s = (const char *)glGetString(GL_EXTENSIONS); return s && strstr(s, e); }
static GLuint prog(const char *vs, const char *fs, char *log) {
  GLuint p = glCreateProgram(); log[0] = 0;
  for (int i = 0; i < 2; i++) {
    GLuint s = glCreateShader(i ? GL_FRAGMENT_SHADER : GL_VERTEX_SHADER); glShaderSource(s, 1, i ? &fs : &vs, nullptr); glCompileShader(s);
    GLint ok; glGetShaderiv(s, GL_COMPILE_STATUS, &ok); if (!ok) glGetShaderInfoLog(s, 512, nullptr, log + strlen(log));
    glAttachShader(p, s);
  }
  glLinkProgram(p); GLint ok; glGetProgramiv(p, GL_LINK_STATUS, &ok); if (!ok) { strcat(log, "link failed"); return 0; }
  return p;
}
static GLuint fbo1x1() {
  GLuint t, f; glGenTextures(1, &t); glBindTexture(GL_TEXTURE_2D, t); glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, 4, 4, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
  glGenFramebuffers(1, &f); glBindFramebuffer(GL_FRAMEBUFFER, f); glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, t, 0);
  glViewport(0, 0, 4, 4); return f;
}
static void px(unsigned char *o) { glReadPixels(1, 1, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, o); }
static const float quad[] = {-1, -1, 1, -1, -1, 1, 1, 1};

int main() {
  auto gpd = (PFNEGLGETPLATFORMDISPLAYEXTPROC)eglGetProcAddress("eglGetPlatformDisplayEXT");
  EGLDisplay d = gpd(EGL_PLATFORM_SURFACELESS_MESA, EGL_DEFAULT_DISPLAY, nullptr);
  eglInitialize(d, nullptr, nullptr); eglBindAPI(EGL_OPENGL_ES_API);
  EGLint ca[] = {EGL_CONTEXT_MAJOR_VERSION, 2, EGL_NONE};
  EGLContext c = eglCreateContext(d, EGL_NO_CONFIG_KHR, EGL_NO_CONTEXT, ca); eglMakeCurrent(d, EGL_NO_SURFACE, EGL_NO_SURFACE, c);
  printf("renderer %s | %s\n", glGetString(GL_RENDERER), glGetString(GL_VERSION));
  char log[2048], dd[2400]; unsigned char o[4];
  fbo1x1();

  // NV_explicit_attrib_location: the attribute lands at location 3 and draws from it.
  if (!has("GL_NV_explicit_attrib_location")) { printf("SKIP explicit_attrib_location\n"); ns++; } else {
    GLuint p = prog("#extension GL_NV_explicit_attrib_location : require\nlayout(location = 3) attribute vec2 pos; void main(){ gl_Position = vec4(pos,0.,1.); }",
                    "precision mediump float; void main(){ gl_FragColor = vec4(0.,1.,0.,1.); }", log);
    GLint loc = p ? glGetAttribLocation(p, "pos") : -9;
    if (p) { glUseProgram(p); glClearColor(1, 0, 0, 1); glClear(GL_COLOR_BUFFER_BIT); glVertexAttribPointer(3, 2, GL_FLOAT, GL_FALSE, 0, quad); glEnableVertexAttribArray(3); glDrawArrays(GL_TRIANGLE_STRIP, 0, 4); glDisableVertexAttribArray(3); px(o); }
    snprintf(dd, sizeof dd, "location=%d pixel=%d,%d,%d err=0x%x %s", loc, o[0], o[1], o[2], glGetError(), log);
    res("nv_explicit_attrib_location", p && loc == 3 && o[1] > 250 && o[0] < 5, dd);
  }

  // NV_shadow_samplers_cube: a depth cube map with every face at 0.5; refs 0.25 / 0.75 give 0 / 1 with LEQUAL.
  if (!has("GL_NV_shadow_samplers_cube")) { printf("SKIP shadow_samplers_cube\n"); ns++; } else {
    GLuint ct; glGenTextures(1, &ct); glActiveTexture(GL_TEXTURE1); glBindTexture(GL_TEXTURE_CUBE_MAP, ct);
    glTexStorage2D(GL_TEXTURE_CUBE_MAP, 1, GL_DEPTH_COMPONENT16, 4, 4);
    std::vector<unsigned short> dz(16, 32768);
    for (int f = 0; f < 6; f++) glTexSubImage2D(GL_TEXTURE_CUBE_MAP_POSITIVE_X + f, 0, 0, 0, 4, 4, GL_DEPTH_COMPONENT, GL_UNSIGNED_SHORT, dz.data());
    glTexParameteri(GL_TEXTURE_CUBE_MAP, GL_TEXTURE_COMPARE_MODE, GL_COMPARE_REF_TO_TEXTURE);
    glTexParameteri(GL_TEXTURE_CUBE_MAP, GL_TEXTURE_COMPARE_FUNC, GL_LEQUAL);
    glTexParameteri(GL_TEXTURE_CUBE_MAP, GL_TEXTURE_MIN_FILTER, GL_NEAREST); glTexParameteri(GL_TEXTURE_CUBE_MAP, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    GLuint p = prog("attribute vec2 pos; void main(){ gl_Position = vec4(pos,0.,1.); }",
                    "#extension GL_NV_shadow_samplers_cube : require\nprecision mediump float; uniform samplerCubeShadow s; uniform float r; uniform vec3 dir;\n"
                    "void main(){ gl_FragColor = vec4(shadowCubeNV(s, vec4(dir, r)), 0., 0., 1.); }", log);
    int got[4] = {-1, -1, -1, -1}, k = 0; bool ok;
    if (p) {
      glUseProgram(p); glUniform1i(glGetUniformLocation(p, "s"), 1);
      glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 0, quad); glEnableVertexAttribArray(0);
      float dirs[2][3] = {{1, 0.1f, 0.1f}, {0.1f, -0.2f, -1}};
      for (auto &dv : dirs) for (float r : {0.25f, 0.75f}) {
        glUniform3fv(glGetUniformLocation(p, "dir"), 1, dv); glUniform1f(glGetUniformLocation(p, "r"), r);
        glDrawArrays(GL_TRIANGLE_STRIP, 0, 4); px(o); got[k++] = o[0];
      }
    }
    // LEQUAL compares ref <= texel: 0.25 <= 0.5 -> 1, 0.75 <= 0.5 -> 0.
    ok = p && got[0] > 250 && got[1] < 5 && got[2] > 250 && got[3] < 5;
    snprintf(dd, sizeof dd, "+x(0.25,0.75)=%d,%d -z=%d,%d err=0x%x %s", got[0], got[1], got[2], got[3], glGetError(), log);
    res("nv_shadow_samplers_cube", ok, dd);
    glActiveTexture(GL_TEXTURE0);
  }

  // NV_texture_npot_2D_mipmap: a 6x6 texture with a full mip chain is complete and samples its 1x1 level.
  if (!has("GL_NV_texture_npot_2D_mipmap")) { printf("SKIP npot_2D_mipmap\n"); ns++; } else {
    GLuint t; glGenTextures(1, &t); glBindTexture(GL_TEXTURE_2D, t);
    std::vector<unsigned char> l0(6 * 6 * 4, 0), l1(3 * 3 * 4, 0), l2(4, 0);
    for (size_t i = 0; i < l2.size(); i += 4) { l2[i + 2] = 255; l2[i + 3] = 255; }
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, 6, 6, 0, GL_RGBA, GL_UNSIGNED_BYTE, l0.data());
    glTexImage2D(GL_TEXTURE_2D, 1, GL_RGBA, 3, 3, 0, GL_RGBA, GL_UNSIGNED_BYTE, l1.data());
    glTexImage2D(GL_TEXTURE_2D, 2, GL_RGBA, 1, 1, 0, GL_RGBA, GL_UNSIGNED_BYTE, l2.data());
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST_MIPMAP_NEAREST); glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    GLuint p = prog("attribute vec2 pos; void main(){ gl_Position = vec4(pos,0.,1.); }",
                    "precision mediump float; uniform sampler2D t; void main(){ gl_FragColor = texture2D(t, vec2(.5), 8.0); }", log);
    if (p) { glUseProgram(p); glUniform1i(glGetUniformLocation(p, "t"), 0); glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 0, quad); glEnableVertexAttribArray(0); glDrawArrays(GL_TRIANGLE_STRIP, 0, 4); px(o); }
    snprintf(dd, sizeof dd, "pixel=%d,%d,%d err=0x%x %s", o[0], o[1], o[2], glGetError(), log);
    res("nv_texture_npot_2D_mipmap", p && o[2] > 250, dd);
  }

  // OES_compressed_ETC1_RGB8_sub_texture: an 8x8 ETC1 texture of red blocks; one 4x4 block replaced by green.
  if (!has("GL_OES_compressed_ETC1_RGB8_sub_texture")) { printf("SKIP etc1_sub_texture\n"); ns++; } else {
    auto blk = [](int r, int g, int b, unsigned char *o) { o[0] = r << 4 | r; o[1] = g << 4 | g; o[2] = b << 4 | b; o[3] = 0; o[4] = o[5] = o[6] = o[7] = 0; };
    unsigned char red[32], green[8]; for (int i = 0; i < 4; i++) blk(15, 0, 0, red + 8 * i); blk(0, 15, 0, green);
    GLuint t; glGenTextures(1, &t); glBindTexture(GL_TEXTURE_2D, t);
    glCompressedTexImage2D(GL_TEXTURE_2D, 0, GL_ETC1_RGB8_OES, 8, 8, 0, 32, red); GLenum e1 = glGetError();
    glCompressedTexSubImage2D(GL_TEXTURE_2D, 0, 4, 4, 4, 4, GL_ETC1_RGB8_OES, 8, green); GLenum e2 = glGetError();
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST); glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    GLuint p = prog("attribute vec2 pos; void main(){ gl_Position = vec4(pos,0.,1.); }",
                    "precision mediump float; uniform sampler2D t; uniform vec2 uv; void main(){ gl_FragColor = texture2D(t, uv); }", log);
    unsigned char a[4] = {0}, b[4] = {0};
    if (p) {
      glUseProgram(p); glUniform1i(glGetUniformLocation(p, "t"), 0); glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 0, quad); glEnableVertexAttribArray(0);
      glUniform2f(glGetUniformLocation(p, "uv"), 0.25f, 0.25f); glDrawArrays(GL_TRIANGLE_STRIP, 0, 4); px(a);
      glUniform2f(glGetUniformLocation(p, "uv"), 0.75f, 0.75f); glDrawArrays(GL_TRIANGLE_STRIP, 0, 4); px(b);
    }
    snprintf(dd, sizeof dd, "untouched=%d,%d,%d replaced=%d,%d,%d err_img=0x%x err_sub=0x%x %s", a[0], a[1], a[2], b[0], b[1], b[2], e1, e2, log);
    res("oes_etc1_sub_texture", p && !e1 && !e2 && a[0] > 240 && a[1] < 10 && b[1] > 240 && b[0] < 10, dd);
  }
  printf("ESEXT4 pass=%d fail=%d skip=%d\n", np, nf, ns);
  return nf ? 1 : 0;
}
