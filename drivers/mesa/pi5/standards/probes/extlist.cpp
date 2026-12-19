// SPDX-License-Identifier: MIT
// Prints EGL client, device and per-platform display extensions (surfaceless, GBM, Wayland, X11)
// and the GL ES 3.2 / GL core extension lists, one per line with a prefix, for diffing drivers.
// Every platform display is opened with EGL_DEFAULT_DISPLAY, so Mesa connects by itself; a
// platform that is not there prints "<TAG>-VERSION none".
//   extlist
#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <GLES3/gl32.h>
#include <cstdio>
#include <cstring>
#include <sstream>
#include <string>

#ifndef EGL_PLATFORM_GBM_KHR
#define EGL_PLATFORM_GBM_KHR 0x31D7
#endif
#ifndef EGL_PLATFORM_WAYLAND_KHR
#define EGL_PLATFORM_WAYLAND_KHR 0x31D8
#endif
#ifndef EGL_PLATFORM_X11_KHR
#define EGL_PLATFORM_X11_KHR 0x31D5
#endif

static void split(const char *tag, const char *s)
{
  if (!s) { printf("%s (none)\n", tag); return; }
  std::istringstream in(s);
  std::string w;
  while (in >> w) printf("%s %s\n", tag, w.c_str());
}

static void contexts(EGLDisplay d, const char *tag)
{
  const EGLint es[] = {EGL_CONTEXT_MAJOR_VERSION, 3, EGL_CONTEXT_MINOR_VERSION, 2, EGL_NONE};
  eglBindAPI(EGL_OPENGL_ES_API);
  EGLContext c = eglCreateContext(d, EGL_NO_CONFIG_KHR, EGL_NO_CONTEXT, es);
  if (c && eglMakeCurrent(d, EGL_NO_SURFACE, EGL_NO_SURFACE, c)) {
    printf("%s-ES-VERSION %s\n", tag, glGetString(GL_VERSION));
    GLint n = 0;
    glGetIntegerv(GL_NUM_EXTENSIONS, &n);
    std::string t = std::string(tag) + "-ES";
    for (int i = 0; i < n; i++) printf("%s %s\n", t.c_str(), (const char *)glGetStringi(GL_EXTENSIONS, i));
    eglMakeCurrent(d, 0, 0, 0);
    eglDestroyContext(d, c);
  }
  if (eglBindAPI(EGL_OPENGL_API)) {
    for (int compat = 0; compat < 2; compat++) {
      const EGLint core[] = {EGL_CONTEXT_MAJOR_VERSION, 3, EGL_CONTEXT_MINOR_VERSION, compat ? 0 : 2,
                             EGL_CONTEXT_OPENGL_PROFILE_MASK,
                             compat ? EGL_CONTEXT_OPENGL_COMPATIBILITY_PROFILE_BIT : EGL_CONTEXT_OPENGL_CORE_PROFILE_BIT,
                             EGL_NONE};
      EGLContext g = eglCreateContext(d, EGL_NO_CONFIG_KHR, EGL_NO_CONTEXT, core);
      if (g && eglMakeCurrent(d, EGL_NO_SURFACE, EGL_NO_SURFACE, g)) {
        printf("%s-GL%s-VERSION %s\n", tag, compat ? "COMPAT" : "CORE", glGetString(GL_VERSION));
        eglMakeCurrent(d, 0, 0, 0);
        eglDestroyContext(d, g);
      } else {
        printf("%s-GL%s-VERSION none\n", tag, compat ? "COMPAT" : "CORE");
      }
    }
  }
}

static void devices()
{
  auto query_devices = (PFNEGLQUERYDEVICESEXTPROC)eglGetProcAddress("eglQueryDevicesEXT");
  auto device_string = (PFNEGLQUERYDEVICESTRINGEXTPROC)eglGetProcAddress("eglQueryDeviceStringEXT");
  if (!query_devices || !device_string) { printf("EGL-DEVICE (none)\n"); return; }
  EGLDeviceEXT devs[16];
  EGLint n = 0;
  if (!query_devices(16, devs, &n)) n = 0;
  for (EGLint i = 0; i < n; i++) {
    char tag[32];
    snprintf(tag, sizeof tag, "EGL-DEVICE%d", (int)i);
    const char *node = device_string(devs[i], EGL_DRM_DEVICE_FILE_EXT);
    printf("%s-NODE %s\n", tag, node ? node : "(software)");
    split(tag, device_string(devs[i], EGL_EXTENSIONS));
  }
}

static void platform(EGLenum which, const char *tag, bool with_contexts)
{
  std::string vt = std::string(tag) + "-VERSION";
  EGLDisplay d = eglGetPlatformDisplay(which, EGL_DEFAULT_DISPLAY, nullptr);
  EGLint ma, mi;
  if (d == EGL_NO_DISPLAY || !eglInitialize(d, &ma, &mi)) {
    printf("%s none (0x%x)\n", vt.c_str(), eglGetError());
    return;
  }
  printf("%s %d.%d %s\n", vt.c_str(), ma, mi, eglQueryString(d, EGL_VENDOR));
  split(tag, eglQueryString(d, EGL_EXTENSIONS));
  if (with_contexts) contexts(d, tag + 4);
  eglTerminate(d);
}

int main()
{
  setvbuf(stdout, nullptr, _IOLBF, 0);
  split("EGL-CLIENT", eglQueryString(EGL_NO_DISPLAY, EGL_EXTENSIONS));
  devices();
  platform(EGL_PLATFORM_SURFACELESS_MESA, "EGL-SURFACELESS", true);
  platform(EGL_PLATFORM_GBM_KHR, "EGL-GBM", false);
  platform(EGL_PLATFORM_WAYLAND_KHR, "EGL-WAYLAND", false);
  platform(EGL_PLATFORM_X11_KHR, "EGL-X11", false);
  return 0;
}
