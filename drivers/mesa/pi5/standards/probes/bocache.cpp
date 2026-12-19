// Pi 5 standards lane: v3d BO cache trim check (bocache.patch). Allocates and draws into six 1920x1080 RGBA8
// renderbuffers, deletes them, then after 3 s releases one small texture (the release that runs the stale walk).
// Reads the DRM fd's fdinfo memory lines (drm-total-*/drm-resident-*) at each step. With the patch the 1080p BOs
// leave the cache after the idle period; before it they stay until the 64 MB cache fills.
// Prints BOCACHE lines and BOCACHE_RESULT freed_mib=N verdict=PASS|FAIL|NODATA.
#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <GLES2/gl2.h>
#include <dirent.h>
#include <unistd.h>
#include <cstdio>
#include <cstring>
#include <string>
static long long mem_kib(const char *key) {
  DIR *d = opendir("/proc/self/fd"); dirent *e; long long total = -1;
  while (d && (e = readdir(d))) {
    char lp[64], tgt[256]; snprintf(lp, sizeof lp, "/proc/self/fd/%s", e->d_name);
    ssize_t n = readlink(lp, tgt, sizeof tgt - 1); if (n <= 0) continue; tgt[n] = 0;
    if (!strstr(tgt, "/dev/dri/")) continue;
    std::string fi = std::string("/proc/self/fdinfo/") + e->d_name; FILE *f = fopen(fi.c_str(), "r"); if (!f) continue;
    char line[256];
    while (fgets(line, sizeof line, f)) {
      if (strncmp(line, key, strlen(key))) continue;
      long long v = 0; char unit[16] = ""; sscanf(line + strlen(key), ": %lld %15s", &v, unit);
      if (!strcmp(unit, "MiB")) v *= 1024; else if (!strcmp(unit, "GiB")) v *= 1024 * 1024; else if (unit[0] == 0) v /= 1024;
      total = (total < 0 ? 0 : total) + v;
    }
    fclose(f);
  }
  if (d) closedir(d);
  return total;
}
static void show(const char *step) {
  printf("BOCACHE %s total_kib=%lld resident_kib=%lld\n", step, mem_kib("drm-total-memory"), mem_kib("drm-resident-memory"));
}
int main() {
  auto gpd = (PFNEGLGETPLATFORMDISPLAYEXTPROC)eglGetProcAddress("eglGetPlatformDisplayEXT");
  EGLDisplay d = gpd(EGL_PLATFORM_SURFACELESS_MESA, EGL_DEFAULT_DISPLAY, nullptr);
  eglInitialize(d, nullptr, nullptr); eglBindAPI(EGL_OPENGL_ES_API);
  EGLint ca[] = {EGL_CONTEXT_MAJOR_VERSION, 2, EGL_NONE};
  EGLContext c = eglCreateContext(d, EGL_NO_CONFIG_KHR, EGL_NO_CONTEXT, ca); eglMakeCurrent(d, EGL_NO_SURFACE, EGL_NO_SURFACE, c);
  printf("renderer %s\n", glGetString(GL_RENDERER));
  show("start");
  GLuint rb[6], f[6];
  glGenRenderbuffers(6, rb); glGenFramebuffers(6, f);
  for (int i = 0; i < 6; i++) {
    glBindRenderbuffer(GL_RENDERBUFFER, rb[i]); glRenderbufferStorage(GL_RENDERBUFFER, 0x8058 /* RGBA8_OES */, 1920, 1080);
    glBindFramebuffer(GL_FRAMEBUFFER, f[i]); glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_RENDERBUFFER, rb[i]);
    glViewport(0, 0, 1920, 1080); glClearColor(i / 6.f, 0, 0, 1); glClear(GL_COLOR_BUFFER_BIT);
  }
  glFinish(); show("six_1080p_live");
  long long live = mem_kib("drm-total-memory");
  glBindFramebuffer(GL_FRAMEBUFFER, 0); glDeleteFramebuffers(6, f); glDeleteRenderbuffers(6, rb); glFinish();
  show("deleted");
  sleep(3);
  GLuint t; glGenTextures(1, &t); glBindTexture(GL_TEXTURE_2D, t); unsigned char px[4] = {1, 2, 3, 4};
  glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, 1, 1, 0, GL_RGBA, GL_UNSIGNED_BYTE, px); glFinish(); glDeleteTextures(1, &t); glFinish();
  show("after_idle_release");
  long long after = mem_kib("drm-total-memory");
  if (live < 0 || after < 0) { printf("BOCACHE_RESULT freed_mib=0 verdict=NODATA (no drm-total-memory in fdinfo)\n"); return 0; }
  long long freed = (live - after) / 1024;
  printf("BOCACHE_RESULT freed_mib=%lld verdict=%s\n", freed, freed >= 40 ? "PASS" : "FAIL");
  return freed >= 40 ? 0 : 1;
}
