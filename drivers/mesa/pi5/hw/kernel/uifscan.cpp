// SPDX-License-Identifier: MIT
// Pi 5 hw lane: HVS6 UIF scanout test (LOG E15). Needs kernel/0001-vc4-hvs6-uif-scanout.patch.
// Allocates a scanout buffer on vc4 (a dumb buffer: contiguous CMA, as compositors do through
// GBM), imports it into V3D with DRM_FORMAT_MOD_BROADCOM_UIF, renders a test card into it at the
// current mode size (the layout tileprobe proved), adds it as a UIF framebuffer and shows it on the
// first connected CRTC for SECONDS, then puts the previous framebuffer back.
// The card: black, a 1-pixel white grid every 64 pixels, a red 8-pixel frame, a green diagonal
// from the top-left corner to the bottom-right corner, and a horizontal blue ramp in the top band.
// Read correctly, the diagonal is one straight line and the grid squares are square. Wrong pitch
// readings tear it into 32-pixel-wide columns or 8-line bands.
// It must run as DRM master: no compositor on the display (the owner's or the Pi session's step).
// Usage: uifscan [SECONDS=5]      show the card (DRM master, patched kernel)
//        uifscan --wb             no visible change: compose the UIF framebuffer on a free CRTC into a
//                                 writeback connector (linear) and compare every pixel with the card.
//                                 Needs DRM master too, but the display keeps showing the desktop's
//                                 last frame; the result needs nobody watching.
//        uifscan --dry            no modeset: render, check the dumb buffer's bytes against the
//                                 UIF model (black/grid/frame colours), try AddFB2, exit
#include <GLES3/gl31.h>
#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <xf86drm.h>
#include <xf86drmMode.h>
#include <drm_fourcc.h>
#include <fcntl.h>
#include <unistd.h>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cerrno>
#include <sys/mman.h>
#include <GLES2/gl2ext.h>
#include <poll.h>
#include <cmath>
#include <ctime>
#include <vector>
#include <string>
#define CHECK(x) do{if(!(x)){fprintf(stderr,"UIFSCAN FAIL line %d: %s gl=%x egl=%x errno=%s\n",__LINE__,#x,glGetError(),eglGetError(),strerror(errno));exit(2);}}while(0)

// Line-buffered, timestamped progress: a run killed by its timeout still shows the step it hung in
// (the r28 run printed nothing because stdout was a pipe and fully buffered).
static void step(const char *what) {
  struct timespec ts; clock_gettime(CLOCK_MONOTONIC, &ts);
  printf("UIFSCAN step %ld.%03ld %s\n", (long)ts.tv_sec, ts.tv_nsec / 1000000, what);
}

static GLuint sh(GLenum t, const char *src) {
  GLuint s = glCreateShader(t); glShaderSource(s, 1, &src, nullptr); glCompileShader(s);
  GLint ok = 0; glGetShaderiv(s, GL_COMPILE_STATUS, &ok); CHECK(ok); return s;
}

static int open_vc4() {
  for (int i = 0; i < 8; i++) {
    char p[32]; snprintf(p, sizeof p, "/dev/dri/card%d", i);
    int fd = open(p, O_RDWR | O_CLOEXEC);
    if (fd < 0) continue;
    drmVersionPtr v = drmGetVersion(fd);
    bool ok = v && !strcmp(v->name, "vc4");
    drmFreeVersion(v);
    if (ok) return fd;
    close(fd);
  }
  return -1;
}

// Property id by name on an object.
static uint32_t prop(int fd, uint32_t obj, uint32_t type, const char *name, uint64_t *val = nullptr) {
  drmModeObjectPropertiesPtr ps = drmModeObjectGetProperties(fd, obj, type); if (!ps) return 0;
  uint32_t id = 0;
  for (uint32_t i = 0; i < ps->count_props && !id; i++) {
    drmModePropertyPtr pp = drmModeGetProperty(fd, ps->props[i]);
    if (pp && !strcmp(pp->name, name)) { id = pp->prop_id; if (val) *val = ps->prop_values[i]; }
    drmModeFreeProperty(pp);
  }
  drmModeFreeObjectProperties(ps); return id;
}
// The card as the fragment shader computes it, for pixel (x, y) in memory order.
static void card(uint32_t W, uint32_t H, uint32_t x, uint32_t y, uint8_t rgb[3]) {
  float fx = x, fy = y, c[3] = {0, 0, 0};
  if (fmodf(fx, 64) == 0 || fmodf(fy, 64) == 0) c[0] = c[1] = c[2] = 1;
  if (fy < 64) c[2] = fx / W;
  if (fabsf(fx / W - fy / H) * W < 1.5f) { c[0] = 0; c[1] = 1; c[2] = 0; }
  if (fx < 8 || fy < 8 || fx >= W - 8.0f || fy >= H - 8.0f) { c[0] = 1; c[1] = 0; c[2] = 0; }
  for (int i = 0; i < 3; i++) rgb[i] = (uint8_t)lrintf(c[i] * 255);
}
// Compose fbid (W x H) through a free CRTC into a writeback connector; compare with the card.
static int writeback(int kfd, uint32_t fbid, uint32_t W, uint32_t H, drmModeModeInfo mode, uint32_t busy_crtc) {
  CHECK(drmSetClientCap(kfd, DRM_CLIENT_CAP_UNIVERSAL_PLANES, 1) == 0);
  CHECK(drmSetClientCap(kfd, DRM_CLIENT_CAP_ATOMIC, 1) == 0);
  CHECK(drmSetClientCap(kfd, DRM_CLIENT_CAP_WRITEBACK_CONNECTORS, 1) == 0);
  drmModeResPtr res = drmModeGetResources(kfd); CHECK(res);
  drmModeConnectorPtr wbc = nullptr; uint32_t crtc = 0; int crtc_idx = -1;
  for (int i = 0; i < res->count_connectors && !crtc; i++) {
    drmModeConnectorPtr c = drmModeGetConnector(kfd, res->connectors[i]);
    if (!c || c->connector_type != DRM_MODE_CONNECTOR_WRITEBACK || !c->count_encoders) { drmModeFreeConnector(c); continue; }
    drmModeEncoderPtr e = drmModeGetEncoder(kfd, c->encoders[0]);
    for (int k = 0; e && k < res->count_crtcs && !crtc; k++)
      if ((e->possible_crtcs & (1u << k)) && res->crtcs[k] != busy_crtc) { crtc = res->crtcs[k]; crtc_idx = k; wbc = c; }
    drmModeFreeEncoder(e);
    if (!crtc) drmModeFreeConnector(c);
  }
  if (!crtc) { printf("UIFSCAN wb: no writeback connector with a free CRTC\n"); return 4; }
  // Writeback target format.
  uint64_t fmts_blob = 0; prop(kfd, wbc->connector_id, DRM_MODE_OBJECT_CONNECTOR, "WRITEBACK_PIXEL_FORMATS", &fmts_blob);
  drmModePropertyBlobPtr fb_formats = fmts_blob ? drmModeGetPropertyBlob(kfd, (uint32_t)fmts_blob) : nullptr;
  uint32_t wfmt = 0;
  for (uint32_t i = 0; fb_formats && i < fb_formats->length / 4; i++) {
    uint32_t f = ((uint32_t *)fb_formats->data)[i];
    if (f == DRM_FORMAT_XBGR8888 || f == DRM_FORMAT_ABGR8888) { wfmt = f; break; }
    if (!wfmt && (f == DRM_FORMAT_XRGB8888 || f == DRM_FORMAT_ARGB8888)) wfmt = f;
  }
  if (!wfmt) { printf("UIFSCAN wb: no 32bpp writeback format\n"); return 4; }
  const bool bgr = wfmt == DRM_FORMAT_XRGB8888 || wfmt == DRM_FORMAT_ARGB8888;  // memory B,G,R,X
  struct drm_mode_create_dumb cd = {}; cd.width = W; cd.height = H; cd.bpp = 32;
  CHECK(drmIoctl(kfd, DRM_IOCTL_MODE_CREATE_DUMB, &cd) == 0);
  uint32_t h4[4] = {cd.handle}, p4[4] = {cd.pitch}, o4[4] = {0}, wfb = 0;
  CHECK(drmModeAddFB2(kfd, W, H, wfmt, h4, p4, o4, &wfb, 0) == 0);
  // A primary or overlay plane that can use this CRTC.
  drmModePlaneResPtr pr = drmModeGetPlaneResources(kfd); CHECK(pr); uint32_t plane = 0;
  for (uint32_t i = 0; i < pr->count_planes && !plane; i++) {
    drmModePlanePtr pl = drmModeGetPlane(kfd, pr->planes[i]);
    if (pl && (pl->possible_crtcs & (1u << crtc_idx)) && !pl->crtc_id) plane = pl->plane_id;
    drmModeFreePlane(pl);
  }
  CHECK(plane);
  uint32_t blob = 0; CHECK(drmModeCreatePropertyBlob(kfd, &mode, sizeof mode, &blob) == 0);
  int32_t fence = -1;
  drmModeAtomicReqPtr q = drmModeAtomicAlloc();
  auto add = [&](uint32_t obj, uint32_t type, const char *n, uint64_t v) {
    uint32_t id = prop(kfd, obj, type, n); CHECK(id); drmModeAtomicAddProperty(q, obj, id, v);
  };
  add(crtc, DRM_MODE_OBJECT_CRTC, "MODE_ID", blob); add(crtc, DRM_MODE_OBJECT_CRTC, "ACTIVE", 1);
  add(plane, DRM_MODE_OBJECT_PLANE, "FB_ID", fbid); add(plane, DRM_MODE_OBJECT_PLANE, "CRTC_ID", crtc);
  add(plane, DRM_MODE_OBJECT_PLANE, "SRC_X", 0); add(plane, DRM_MODE_OBJECT_PLANE, "SRC_Y", 0);
  add(plane, DRM_MODE_OBJECT_PLANE, "SRC_W", (uint64_t)W << 16); add(plane, DRM_MODE_OBJECT_PLANE, "SRC_H", (uint64_t)H << 16);
  add(plane, DRM_MODE_OBJECT_PLANE, "CRTC_X", 0); add(plane, DRM_MODE_OBJECT_PLANE, "CRTC_Y", 0);
  add(plane, DRM_MODE_OBJECT_PLANE, "CRTC_W", W); add(plane, DRM_MODE_OBJECT_PLANE, "CRTC_H", H);
  add(wbc->connector_id, DRM_MODE_OBJECT_CONNECTOR, "CRTC_ID", crtc);
  add(wbc->connector_id, DRM_MODE_OBJECT_CONNECTOR, "WRITEBACK_FB_ID", wfb);
  add(wbc->connector_id, DRM_MODE_OBJECT_CONNECTOR, "WRITEBACK_OUT_FENCE_PTR", (uint64_t)(uintptr_t)&fence);
  step("wb atomic commit (blocking)");
  int r = drmModeAtomicCommit(kfd, q, DRM_MODE_ATOMIC_ALLOW_MODESET, nullptr);
  printf("UIFSCAN wb: crtc %u plane %u writeback %u format %.4s commit rc=%d (%s)\n", crtc, plane, wbc->connector_id,
         (const char *)&wfmt, r, r ? strerror(-r) : "ok");
  drmModeAtomicFree(q);
  int result = 5;
  if (!r) {
    step("wb fence poll (2 s)");
    struct pollfd pf = {fence, POLLIN, 0}; int pr2 = fence >= 0 ? poll(&pf, 1, 2000) : -1;
    struct drm_mode_map_dumb md = {}; md.handle = cd.handle; CHECK(drmIoctl(kfd, DRM_IOCTL_MODE_MAP_DUMB, &md) == 0);
    auto *m = (const uint8_t *)mmap(nullptr, cd.size, PROT_READ, MAP_SHARED, kfd, md.offset); CHECK(m != MAP_FAILED);
    size_t ok = 0, rows_ok = 0; std::string first;
    for (uint32_t y = 0; y < H; y++) {
      size_t row = 0;
      for (uint32_t x = 0; x < W; x++) {
        const uint8_t *px = m + (size_t)y * cd.pitch + x * 4; uint8_t want[3]; card(W, H, x, y, want);
        uint8_t got[3] = {px[bgr ? 2 : 0], px[1], px[bgr ? 0 : 2]};
        bool same = abs(got[0] - want[0]) <= 1 && abs(got[1] - want[1]) <= 1 && abs(got[2] - want[2]) <= 1;
        ok += same; row += same;
        if (!same && first.empty()) { char b[96]; snprintf(b, sizeof b, "first miss (%u,%u) got %u,%u,%u want %u,%u,%u", x, y, got[0], got[1], got[2], want[0], want[1], want[2]); first = b; }
      }
      rows_ok += row == W;
    }
    printf("UIFSCAN wb: fence poll=%d; %zu of %u pixels match the card, %zu of %u rows whole %s %s\n", pr2, ok, W * H, rows_ok, H,
           ok == (size_t)W * H ? "MATCH" : "", first.c_str());
    result = ok == (size_t)W * H ? 0 : 6;
    munmap((void *)m, cd.size);
  }
  // Switch the writeback CRTC off again.
  q = drmModeAtomicAlloc();
  add(plane, DRM_MODE_OBJECT_PLANE, "FB_ID", 0); add(plane, DRM_MODE_OBJECT_PLANE, "CRTC_ID", 0);
  add(wbc->connector_id, DRM_MODE_OBJECT_CONNECTOR, "CRTC_ID", 0);
  add(crtc, DRM_MODE_OBJECT_CRTC, "MODE_ID", 0); add(crtc, DRM_MODE_OBJECT_CRTC, "ACTIVE", 0);
  r = drmModeAtomicCommit(kfd, q, DRM_MODE_ATOMIC_ALLOW_MODESET, nullptr);
  printf("UIFSCAN wb: off rc=%d\n", r); drmModeAtomicFree(q);
  if (fence >= 0) close(fence);
  drmModeRmFB(kfd, wfb); drmModeDestroyPropertyBlob(kfd, blob);
  struct drm_mode_destroy_dumb dd = {}; dd.handle = cd.handle; drmIoctl(kfd, DRM_IOCTL_MODE_DESTROY_DUMB, &dd);
  return result;
}

int main(int argc, char **argv) {
  setvbuf(stdout, nullptr, _IOLBF, 0);
  setvbuf(stderr, nullptr, _IONBF, 0);
  step(argc > 1 ? argv[1] : "show");
  const bool dry = argc > 1 && !strcmp(argv[1], "--dry");
  const bool wbmode = argc > 1 && !strcmp(argv[1], "--wb");
  int secs = argc > 1 && !dry && !wbmode ? atoi(argv[1]) : 5;
  int kfd = open_vc4(); CHECK(kfd >= 0);
  drmModeResPtr res = drmModeGetResources(kfd); CHECK(res);
  drmModeConnectorPtr conn = nullptr;
  for (int i = 0; i < res->count_connectors && !conn; i++) {
    drmModeConnectorPtr c = drmModeGetConnector(kfd, res->connectors[i]);
    if (c && c->connection == DRM_MODE_CONNECTED && c->count_modes && (c->encoder_id || wbmode || dry)) conn = c; else drmModeFreeConnector(c);
  }
  CHECK(conn);
  // With no compositor the HDMI CRTC may be off: --wb and --dry only need a mode size.
  drmModeEncoderPtr enc = conn->encoder_id ? drmModeGetEncoder(kfd, conn->encoder_id) : nullptr;
  drmModeCrtcPtr saved = enc && enc->crtc_id ? drmModeGetCrtc(kfd, enc->crtc_id) : nullptr;
  CHECK(saved || wbmode || dry);
  drmModeModeInfo mode = saved && saved->mode_valid ? saved->mode : conn->modes[0];
  const uint32_t busy = saved ? saved->crtc_id : 0;
  const uint32_t W = mode.hdisplay, H = mode.vdisplay;
  printf("UIFSCAN connector %u crtc %u mode %ux%u@%u\n", conn->connector_id, busy, W, H, mode.vrefresh);

  // Render the card on V3D (surfaceless, render node).
  step("egl init");
  auto d = eglGetPlatformDisplay(EGL_PLATFORM_SURFACELESS_MESA, EGL_DEFAULT_DISPLAY, nullptr);
  CHECK(d && eglInitialize(d, nullptr, nullptr)); CHECK(eglBindAPI(EGL_OPENGL_ES_API));
  const EGLint a[] = {EGL_CONTEXT_MAJOR_VERSION, 3, EGL_CONTEXT_MINOR_VERSION, 1, EGL_NONE};
  auto c = eglCreateContext(d, EGL_NO_CONFIG_KHR, EGL_NO_CONTEXT, a);
  CHECK(c && eglMakeCurrent(d, EGL_NO_SURFACE, EGL_NO_SURFACE, c));
  const char *vs = "#version 310 es\nvoid main(){vec2 p=vec2(float(gl_VertexID&1),float(gl_VertexID>>1))*4.0-1.0;gl_Position=vec4(p,0,1);}\n";
  char fs[1024];
  // gl_FragCoord.y counts from the bottom of the texture; row 0 of the scanout is texture row 0,
  // so flip to put the frame's top at y=0 as the display reads it.
  snprintf(fs, sizeof fs, "#version 310 es\nprecision highp float;out vec4 o;void main(){"
           "float x=floor(gl_FragCoord.x),y=floor(gl_FragCoord.y);vec3 col=vec3(0);"
           "if(mod(x,64.0)==0.0||mod(y,64.0)==0.0)col=vec3(1);"
           "if(y<64.0)col.b=x/%u.0;"
           "if(abs(x/%u.0-y/%u.0)*%u.0<1.5)col=vec3(0,1,0);"
           "if(x<8.0||y<8.0||x>=%u.0-8.0||y>=%u.0-8.0)col=vec3(1,0,0);"
           "o=vec4(col,1);}\n", W, W, H, W, W, H);
  GLuint p = glCreateProgram(); glAttachShader(p, sh(GL_VERTEX_SHADER, vs)); glAttachShader(p, sh(GL_FRAGMENT_SHADER, fs));
  glLinkProgram(p); glUseProgram(p);
  // The scanout buffer: vc4 dumb buffer, 32bpp, the UIF column height Mesa uses for H lines.
  uint32_t ub = (H + 7) / 8, in_pc = ub % 32;
  if (in_pc && in_pc < 6 && ub >= 32) ub += 6 - in_pc; else if (in_pc > 26) ub += 32 - in_pc;
  CHECK(ub % 32);  // the kernel patch refuses the XOR layout
  struct drm_mode_create_dumb cd = {}; cd.width = W; cd.height = ub * 8; cd.bpp = 32;
  CHECK(drmIoctl(kfd, DRM_IOCTL_MODE_CREATE_DUMB, &cd) == 0);
  const uint32_t stride = W * 4, off = 0;
  CHECK(cd.pitch >= stride);
  int dfd = -1; CHECK(drmPrimeHandleToFD(kfd, cd.handle, DRM_CLOEXEC | DRM_RDWR, &dfd) == 0);
  printf("UIFSCAN vc4 dumb buffer %ux%u lines, %llu bytes\n", W, ub * 8, (unsigned long long)cd.size);
  auto createImage = (PFNEGLCREATEIMAGEKHRPROC)eglGetProcAddress("eglCreateImageKHR");
  auto target = (PFNGLEGLIMAGETARGETTEXTURE2DOESPROC)eglGetProcAddress("glEGLImageTargetTexture2DOES");
  CHECK(createImage && target);
  const EGLint ia[] = {EGL_WIDTH, (EGLint)W, EGL_HEIGHT, (EGLint)H, EGL_LINUX_DRM_FOURCC_EXT, DRM_FORMAT_ABGR8888,
                       EGL_DMA_BUF_PLANE0_FD_EXT, dfd, EGL_DMA_BUF_PLANE0_OFFSET_EXT, (EGLint)off,
                       EGL_DMA_BUF_PLANE0_PITCH_EXT, (EGLint)stride,
                       EGL_DMA_BUF_PLANE0_MODIFIER_LO_EXT, (EGLint)(DRM_FORMAT_MOD_BROADCOM_UIF & 0xffffffff),
                       EGL_DMA_BUF_PLANE0_MODIFIER_HI_EXT, (EGLint)(DRM_FORMAT_MOD_BROADCOM_UIF >> 32), EGL_NONE};
  EGLImageKHR img = createImage(d, EGL_NO_CONTEXT, EGL_LINUX_DMA_BUF_EXT, nullptr, ia);
  CHECK(img != EGL_NO_IMAGE_KHR);
  GLuint vao, t, fb; glGenVertexArrays(1, &vao); glBindVertexArray(vao);
  glGenTextures(1, &t); glBindTexture(GL_TEXTURE_2D, t); target(GL_TEXTURE_2D, img);
  glGenFramebuffers(1, &fb); glBindFramebuffer(GL_FRAMEBUFFER, fb);
  glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, t, 0);
  CHECK(glCheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE);
  step("render");
  glViewport(0, 0, W, H); glDrawArrays(GL_TRIANGLES, 0, 3); glFinish();
  printf("UIFSCAN rendered into the UIF import\n");
  if (dry) {
    // Read the vc4 buffer back and check it as UIF (Mesa v3d_tiling.c, 32bpp, no XOR).
    struct drm_mode_map_dumb md = {}; md.handle = cd.handle;
    CHECK(drmIoctl(kfd, DRM_IOCTL_MODE_MAP_DUMB, &md) == 0);
    auto *m = (const uint8_t *)mmap(nullptr, cd.size, PROT_READ, MAP_SHARED, kfd, md.offset);
    CHECK(m != MAP_FAILED);
    size_t bad = 0, n = 0;
    for (uint32_t y = 0; y < H; y += 7) for (uint32_t x = 0; x < W; x += 5) {
      uint32_t mbx = x >> 3, mby = y >> 3, px = x & 7, py = y & 7;
      uint32_t o = ((mbx / 4) * ((ub - 1) * 4) + mbx + mby * 4) * 256 + (py >= 4) * 128 + (px >= 4) * 64 + ((py & 3) * 4 + (px & 3)) * 4;
      bool frame = x < 8 || y < 8 || x >= W - 8 || y >= H - 8;
      bool grid = !frame && (x % 64 == 0 || y % 64 == 0);
      const uint8_t *q = m + o; n++;
      if (frame && !(q[0] == 255 && q[1] == 0 && q[2] == 0)) bad++;
      if (grid && !(q[0] == 255 && q[1] == 255)) bad++;
    }
    printf("UIFSCAN dry readback: %zu of %zu sampled pixels differ from the UIF model\n", bad, n);
    munmap((void *)m, cd.size);
  }

  // Show it. AB24 in memory is R,G,B,A bytes = DRM ABGR8888; scan out as XBGR8888.
  uint32_t handle = cd.handle;
  uint32_t handles[4] = {handle}, pitches[4] = {(uint32_t)stride}, offsets[4] = {(uint32_t)off};
  uint64_t mods[4] = {DRM_FORMAT_MOD_BROADCOM_UIF};
  uint32_t fbid = 0;
  int r = drmModeAddFB2WithModifiers(kfd, W, H, DRM_FORMAT_XBGR8888, handles, pitches, offsets, mods, &fbid, DRM_MODE_FB_MODIFIERS);
  if (r) { printf("UIFSCAN addfb rc=%d (%s): kernel without the UIF patch?\n", r, strerror(-r)); return dry ? 0 : 3; }
  if (dry) { printf("UIFSCAN dry: addfb accepted the UIF framebuffer; no modeset\n"); drmModeRmFB(kfd, fbid); return 0; }
  FILE *pm = fopen("/sys/module/vc4/parameters/uif_pitch_mode", "r"); int m = -1;
  if (pm) { if (fscanf(pm, "%d", &m) != 1) m = -1; fclose(pm); }
  if (wbmode) {
    printf("UIFSCAN wb uif_pitch_mode=%d\n", m);
    r = writeback(kfd, fbid, W, H, mode, busy);
    drmModeRmFB(kfd, fbid);
    struct drm_mode_destroy_dumb dd = {}; dd.handle = cd.handle; drmIoctl(kfd, DRM_IOCTL_MODE_DESTROY_DUMB, &dd);
    return r;
  }
  r = drmModeSetCrtc(kfd, enc->crtc_id, fbid, 0, 0, &conn->connector_id, 1, &mode);
  printf("UIFSCAN setcrtc rc=%d uif_pitch_mode=%d showing %d s\n", r, m, secs); fflush(stdout);
  if (!r) sleep(secs);
  r = drmModeSetCrtc(kfd, saved->crtc_id, saved->buffer_id, saved->x, saved->y, &conn->connector_id, 1, &saved->mode);
  printf("UIFSCAN restore rc=%d\n", r);
  drmModeRmFB(kfd, fbid);
  struct drm_mode_destroy_dumb dd = {}; dd.handle = cd.handle; drmIoctl(kfd, DRM_IOCTL_MODE_DESTROY_DUMB, &dd);
  return 0;
}
