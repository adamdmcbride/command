// SPDX-License-Identifier: MIT
// vaplane: does the compositor put a VA-API decoder frame (SAND128 NV12 / P030 dma-buf) on a display plane?
// A fullscreen Wayland client: VA decode -> vaExportSurfaceHandle -> zwp_linux_dmabuf_v1 wl_buffer (no GL),
// committed once per frame callback. It prints:
//   FEEDBACK tranche ... : the formats/modifiers the compositor offers (default and surface feedback, v4), and
//     whether P030/NV12 + SAND128 is in a scanout tranche;
//   PRESENTED ... zero_copy=N : wp_presentation feedback, where ZERO_COPY means the buffer was scanned out
//     directly (no compositing), and the presented frame rate.
// Takes no DRM master and changes no compositor setting.
//   WAYLAND_DISPLAY=/run/command-kde/kde02 vaplane FILE [frames]
// VAPLANE_TFU=1: the client route for compositors that can't import SAND (kwin, P030). Each decoded SAND128
//   frame is detiled by the V3D TFU into a linear NV12 / P010 v3d BO from a small pool of exported dmabufs,
//   and that linear buffer is what the compositor gets. Prints the TFU time per frame.
// Build: wayland-scanner client-header/private-code for xdg-shell, linux-dmabuf-unstable-v1, presentation-time.
#include <drm_fourcc.h>
#include <va/va.h>
#include <va/va_drmcommon.h>
#include <wayland-client.h>
#include "xdg-shell-client-protocol.h"
#include "linux-dmabuf-unstable-v1-client-protocol.h"
#include "presentation-time-client-protocol.h"
extern "C" {
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <libavutil/hwcontext.h>
#include <libavutil/hwcontext_vaapi.h>
}
#include <sys/mman.h>
#include <fcntl.h>
#include <xf86drm.h>
#include <drm/v3d_drm.h>
#include <unistd.h>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <vector>

#define DIE(...) do { fprintf(stderr, __VA_ARGS__); fprintf(stderr, "\n"); exit(2); } while (0)
static wl_compositor *comp; static xdg_wm_base *wm; static zwp_linux_dmabuf_v1 *dmabuf; static wp_presentation *pres;
static bool configured, closed;
static int presented, zero_copy, discarded, released;
static double first_t = -1, last_t;
static int g_committed; static uint32_t g_format; static uint64_t g_modifier; // what this client sends
// V3D job runtime per queue from sysfs (kwin's own fdinfo is not readable: kwin is non-dumpable).
// Compositing a video frame costs bin/render/TFU time; a scanned-out frame costs none.
struct Gpu { double bin = 0, render = 0, tfu = 0; bool ok = false; };
static Gpu gpu_stats() {
  Gpu g; FILE *f = fopen("/sys/devices/platform/axi/1002000000.gpu/gpu_stats", "r"); if (!f) return g;
  char q[32]; unsigned long long ts, jobs, rt; char line[256]; fgets(line, sizeof line, f);
  while (fscanf(f, "%31s %llu %llu %llu", q, &ts, &jobs, &rt) == 4) {
    if (!strcmp(q, "bin")) g.bin = rt / 1e6; else if (!strcmp(q, "render")) g.render = rt / 1e6; else if (!strcmp(q, "tfu")) g.tfu = rt / 1e6; }
  fclose(f); g.ok = true; return g; }

// ---- dmabuf feedback (v4) ----
struct Fmt { uint32_t format, pad; uint64_t modifier; };
struct FB { const char *name; Fmt *table = nullptr; size_t n = 0; uint32_t flags = 0; std::vector<uint16_t> idx; int tranche = 0;
  int scanout_tranches = 0; bool scanout_ours = false, scanout_now = false, ours_now = false; int updates = 0; };
struct FB;
static void fb_done(void *d, zwp_linux_dmabuf_feedback_v1 *);
static void fb_table(void *d, zwp_linux_dmabuf_feedback_v1 *, int32_t fd, uint32_t size) {
  FB *f = (FB *)d; f->table = (Fmt *)mmap(nullptr, size, PROT_READ, MAP_PRIVATE, fd, 0); f->n = size / sizeof(Fmt); close(fd);
  if (f->table == MAP_FAILED) { f->table = nullptr; f->n = 0; } }
static void fb_main(void *, zwp_linux_dmabuf_feedback_v1 *, wl_array *) {}
static void fb_tdevice(void *, zwp_linux_dmabuf_feedback_v1 *, wl_array *) {}
static void fb_tformats(void *d, zwp_linux_dmabuf_feedback_v1 *, wl_array *a) {
  FB *f = (FB *)d; f->idx.clear(); const uint16_t *p = (const uint16_t *)a->data; for (size_t i = 0; i < a->size / 2; i++) f->idx.push_back(p[i]); }
static void fb_tflags(void *d, zwp_linux_dmabuf_feedback_v1 *, uint32_t fl) { ((FB *)d)->flags = fl; }
static void fb_tdone(void *d, zwp_linux_dmabuf_feedback_v1 *) {
  FB *f = (FB *)d; int sand = 0, nv12s = 0, p030s = 0, nv12l = 0, p010l = 0;
  for (uint16_t i : f->idx) { if (i >= f->n) continue; const Fmt &e = f->table[i];
    bool s = fourcc_mod_broadcom_mod(e.modifier) == DRM_FORMAT_MOD_BROADCOM_SAND128; sand += s;
    if (s && e.format == DRM_FORMAT_NV12) nv12s++; if (s && e.format == DRM_FORMAT_P030) p030s++;
    if (e.format == DRM_FORMAT_NV12 && e.modifier == DRM_FORMAT_MOD_LINEAR) nv12l++;
    if (e.format == DRM_FORMAT_P010 && e.modifier == DRM_FORMAT_MOD_LINEAR) p010l++; }
  const bool scan = f->flags & ZWP_LINUX_DMABUF_FEEDBACK_V1_TRANCHE_FLAGS_SCANOUT; bool ours = false;
  for (uint16_t i : f->idx) if (i < f->n && f->table[i].format == g_format && f->table[i].modifier == g_modifier) ours = true;
  if (scan) { f->scanout_now = true; if (ours) f->ours_now = true; }
  if (scan && !ours) { // the formats kwin would put on a plane, when this client's own is not among them
    printf("SCANOUT_OFFER %s frame=%d:", f->name, g_committed); int k = 0;
    for (uint16_t i : f->idx) if (i < f->n && k++ < 12) printf(" %.4s/0x%016llx", (const char *)&f->table[i].format, (unsigned long long)f->table[i].modifier);
    printf("\n"); }
  printf("FEEDBACK %s frame=%d tranche=%d scanout=%d formats=%zu sand128=%d nv12_sand128=%d p030_sand128=%d nv12_linear=%d p010_linear=%d\n",
         f->name, g_committed, f->tranche++, !!(f->flags & ZWP_LINUX_DMABUF_FEEDBACK_V1_TRANCHE_FLAGS_SCANOUT), f->idx.size(), sand, nv12s, p030s, nv12l, p010l);
  f->flags = 0; }
static void fb_done(void *d, zwp_linux_dmabuf_feedback_v1 *) {
  FB *f = (FB *)d; f->updates++; f->scanout_tranches += f->scanout_now; f->scanout_ours = f->ours_now;
  printf("FEEDBACK_DONE %s update=%d frame=%d scanout_tranche=%d ours_in_scanout=%d\n", f->name, f->updates, g_committed, f->scanout_now, f->ours_now);
  f->tranche = 0; f->scanout_now = f->ours_now = false; }
static const zwp_linux_dmabuf_feedback_v1_listener fb_l = {fb_done, fb_table, fb_main, fb_tdone, fb_tdevice, fb_tformats, fb_tflags};

// ---- registry / shell ----
static void reg_global(void *, wl_registry *r, uint32_t name, const char *iface, uint32_t ver) {
  if (!strcmp(iface, wl_compositor_interface.name)) comp = (wl_compositor *)wl_registry_bind(r, name, &wl_compositor_interface, 4);
  else if (!strcmp(iface, xdg_wm_base_interface.name)) wm = (xdg_wm_base *)wl_registry_bind(r, name, &xdg_wm_base_interface, 1);
  else if (!strcmp(iface, zwp_linux_dmabuf_v1_interface.name) && ver >= 4) dmabuf = (zwp_linux_dmabuf_v1 *)wl_registry_bind(r, name, &zwp_linux_dmabuf_v1_interface, 4);
  else if (!strcmp(iface, wp_presentation_interface.name)) pres = (wp_presentation *)wl_registry_bind(r, name, &wp_presentation_interface, 1); }
static void reg_remove(void *, wl_registry *, uint32_t) {}
static const wl_registry_listener reg_l = {reg_global, reg_remove};
static void wm_ping(void *, xdg_wm_base *b, uint32_t s) { xdg_wm_base_pong(b, s); }
static const xdg_wm_base_listener wm_l = {wm_ping};
static void xs_conf(void *, xdg_surface *s, uint32_t serial) { xdg_surface_ack_configure(s, serial); configured = true; }
static const xdg_surface_listener xs_l = {xs_conf};
static int conf_w, conf_h;
static void tl_conf(void *, xdg_toplevel *, int32_t w, int32_t h, wl_array *) { if (w) conf_w = w; if (h) conf_h = h; }
static void tl_close(void *, xdg_toplevel *) { closed = true; }
static const xdg_toplevel_listener tl_l = {tl_conf, tl_close};

// ---- presentation ----
static void pf_sync(void *, struct wp_presentation_feedback *, wl_output *) {}
static void pf_presented(void *, struct wp_presentation_feedback *f, uint32_t hi, uint32_t lo, uint32_t ns, uint32_t, uint32_t, uint32_t, uint32_t flags) {
  double t = double((uint64_t(hi) << 32) | lo) + ns * 1e-9; if (first_t < 0) first_t = t; last_t = t;
  presented++; if (flags & WP_PRESENTATION_FEEDBACK_KIND_ZERO_COPY) zero_copy++;
  if (presented <= 3 || presented % 60 == 0) printf("PRESENTED n=%d flags=0x%x zero_copy=%d\n", presented, flags, !!(flags & WP_PRESENTATION_FEEDBACK_KIND_ZERO_COPY));
  wp_presentation_feedback_destroy(f); }
static void pf_discarded(void *, struct wp_presentation_feedback *f) { discarded++; wp_presentation_feedback_destroy(f); }
static const wp_presentation_feedback_listener pf_l = {pf_sync, pf_presented, pf_discarded};
static bool frame_ready = true;
static void cb_done(void *, wl_callback *c, uint32_t) { frame_ready = true; wl_callback_destroy(c); }
static const wl_callback_listener cb_l = {cb_done};

// TFU route: SAND128 plane -> raster R8/RG8 (NV12) or R10X6/RG10X6 (P030 -> P010), as hw/probes/tfuprobe.cpp.
struct Tfu {
  int fd = -1; uint32_t sync = 0; double ms = 0; int jobs = 0;
  struct Out { uint32_t handle = 0, offset = 0; int dmabuf = -1; wl_buffer *buf = nullptr; bool busy = false; };
  Out out[4]; uint32_t w = 0, h = 0, fourcc = 0, pitch = 0, chroma = 0;
  void open_node() {
    fd = open("/dev/dri/renderD128", O_RDWR | O_CLOEXEC); if (fd < 0) DIE("renderD128");
    drmVersionPtr v = drmGetVersion(fd); if (!v || strcmp(v->name, "v3d")) DIE("renderD128 is not v3d"); drmFreeVersion(v);
    if (drmSyncobjCreate(fd, 0, &sync)) DIE("syncobj"); }
  void alloc(uint32_t W, uint32_t H, bool ten) {
    w = W; h = H; fourcc = ten ? DRM_FORMAT_P010 : DRM_FORMAT_NV12; pitch = W * (ten ? 2 : 1);
    chroma = (pitch * H + 4095) & ~4095u;
    for (Out &o : out) { drm_v3d_create_bo c{}; c.size = chroma + pitch * ((H + 1) / 2);
      if (drmIoctl(fd, DRM_IOCTL_V3D_CREATE_BO, &c)) DIE("create_bo"); o.handle = c.handle; o.offset = c.offset;
      if (drmPrimeHandleToFD(fd, o.handle, DRM_CLOEXEC | DRM_RDWR, &o.dmabuf)) DIE("prime export"); } }
  bool submit(uint32_t src, uint32_t src_off, uint32_t col_h, const Out &o, uint32_t dst_off, uint32_t W, uint32_t H, uint32_t otype, bool ten) {
    drm_v3d_submit_tfu t{};
    t.icfg = (15u << 28) | (1u << 23) | (otype << 16) | ((ten ? 3u : 1u) << 8);
    t.iia = src_off; t.iis = col_h; t.ioa = o.offset + dst_off; t.ios = (H << 16) | W;
    t.bo_handles[0] = o.handle; t.bo_handles[1] = src; t.out_sync = sync; t.v71.ioc = W << 16;
    return !drmIoctl(fd, DRM_IOCTL_V3D_SUBMIT_TFU, &t); }
  // Detiles one exported SAND128 frame into out[i].
  void run(const VADRMPRIMESurfaceDescriptor &d, Out &o, bool ten) {
    auto t0 = std::chrono::steady_clock::now();
    uint32_t hs[2], offs[2];
    for (int p = 0; p < 2; p++) { int dfd = d.objects[d.layers[0].object_index[p]].fd;
      if (drmPrimeFDToHandle(fd, dfd, &hs[p])) DIE("prime import");
      drm_v3d_get_bo_offset g{}; g.handle = hs[p]; if (drmIoctl(fd, DRM_IOCTL_V3D_GET_BO_OFFSET, &g)) DIE("bo offset");
      offs[p] = g.offset + d.layers[0].offset[p]; }
    if (!submit(hs[0], offs[0], d.layers[0].pitch[0], o, 0, w, h, ten ? 118 : 0, ten) ||
        !submit(hs[1], offs[1], d.layers[0].pitch[1], o, chroma, (w + 1) / 2, (h + 1) / 2, ten ? 117 : 2, ten)) DIE("submit_tfu");
    if (drmSyncobjWait(fd, &sync, 1, INT64_MAX, DRM_SYNCOBJ_WAIT_FLAGS_WAIT_ALL, nullptr)) DIE("tfu wait");
    for (int p = 0; p < 2; p++) if (p == 0 || hs[1] != hs[0]) { drm_gem_close c{}; c.handle = hs[p]; drmIoctl(fd, DRM_IOCTL_GEM_CLOSE, &c); }
    ms += std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count(); jobs++; }
};
static void out_release(void *data, wl_buffer *) { ((Tfu::Out *)data)->busy = false; }
static const wl_buffer_listener out_l = {out_release};

// Each in-flight wl_buffer holds its decoded frame and exported fds until the compositor releases it.
struct Held { wl_buffer *buf; AVFrame *frame; VADRMPRIMESurfaceDescriptor d; bool done = false; };
static void buf_release(void *data, wl_buffer *) { ((Held *)data)->done = true; released++; }
static const wl_buffer_listener buf_l = {buf_release};

static enum AVPixelFormat pick(AVCodecContext *, const enum AVPixelFormat *f) {
  for (; *f != AV_PIX_FMT_NONE; f++) if (*f == AV_PIX_FMT_VAAPI) return *f; DIE("no VAAPI format"); }

int main(int argc, char **argv) {
  if (argc < 2) DIE("usage: vaplane FILE [frames]");
  const int want = argc > 2 ? atoi(argv[2]) : 120;
  wl_display *dpy = wl_display_connect(nullptr); if (!dpy) DIE("wayland connect failed (WAYLAND_DISPLAY=%s)", getenv("WAYLAND_DISPLAY"));
  wl_registry *reg = wl_display_get_registry(dpy); wl_registry_add_listener(reg, &reg_l, nullptr); wl_display_roundtrip(dpy);
  if (!comp || !wm || !dmabuf) DIE("missing globals comp=%p wm=%p dmabuf_v4=%p", (void *)comp, (void *)wm, (void *)dmabuf);
  printf("GLOBALS presentation=%d\n", !!pres);
  xdg_wm_base_add_listener(wm, &wm_l, nullptr);
  FB deff{"default"}; zwp_linux_dmabuf_feedback_v1 *df = zwp_linux_dmabuf_v1_get_default_feedback(dmabuf);
  zwp_linux_dmabuf_feedback_v1_add_listener(df, &fb_l, &deff); wl_display_roundtrip(dpy);

  wl_surface *surf = wl_compositor_create_surface(comp);
  FB surff{"surface"}; zwp_linux_dmabuf_feedback_v1 *sf = zwp_linux_dmabuf_v1_get_surface_feedback(dmabuf, surf);
  zwp_linux_dmabuf_feedback_v1_add_listener(sf, &fb_l, &surff);
  xdg_surface *xs = xdg_wm_base_get_xdg_surface(wm, surf); xdg_surface_add_listener(xs, &xs_l, nullptr);
  xdg_toplevel *tl = xdg_surface_get_toplevel(xs); xdg_toplevel_add_listener(tl, &tl_l, nullptr);
  xdg_toplevel_set_title(tl, "Command vaplane probe"); xdg_toplevel_set_fullscreen(tl, nullptr);
  wl_surface_commit(surf);
  while (!configured) if (wl_display_dispatch(dpy) < 0) DIE("dispatch");
  printf("CONFIGURED %dx%d\n", conf_w, conf_h);

  AVFormatContext *fmt = nullptr; if (avformat_open_input(&fmt, argv[1], nullptr, nullptr) < 0) DIE("open %s", argv[1]);
  avformat_find_stream_info(fmt, nullptr); const AVCodec *codec = nullptr;
  int si = av_find_best_stream(fmt, AVMEDIA_TYPE_VIDEO, -1, -1, &codec, 0); if (si < 0) DIE("no video");
  AVCodecContext *cc = avcodec_alloc_context3(codec); avcodec_parameters_to_context(cc, fmt->streams[si]->codecpar);
  AVBufferRef *hw = nullptr;
  if (av_hwdevice_ctx_create(&hw, AV_HWDEVICE_TYPE_VAAPI, "/dev/dri/renderD128", nullptr, 0) < 0) DIE("vaapi device");
  cc->hw_device_ctx = av_buffer_ref(hw); cc->get_format = pick; cc->extra_hw_frames = 8;
  if (avcodec_open2(cc, codec, nullptr) < 0) DIE("codec open");
  VADisplay va = ((AVVAAPIDeviceContext *)((AVHWDeviceContext *)hw->data)->hwctx)->display;
  const bool use_tfu = getenv("VAPLANE_TFU") && atoi(getenv("VAPLANE_TFU")); Tfu tfu; if (use_tfu) tfu.open_node();

  std::deque<Held *> held; AVPacket *pkt = av_packet_alloc(); AVFrame *f = av_frame_alloc();
  int committed = 0, failed = 0; bool eof = false; std::vector<AVPacket *> loop;
  auto t0 = std::chrono::steady_clock::now(); Gpu g0; auto t30 = t0; int p30 = 0;
  while (committed < want && !closed) {
    // Next decoded frame (the clip loops from the start when it ends).
    int rr = avcodec_receive_frame(cc, f);
    if (rr == AVERROR(EAGAIN)) {
      if (av_read_frame(fmt, pkt) < 0) { av_seek_frame(fmt, si, 0, AVSEEK_FLAG_BACKWARD); avcodec_flush_buffers(cc); eof = true; continue; }
      if (pkt->stream_index == si) avcodec_send_packet(cc, pkt); av_packet_unref(pkt); continue; }
    if (rr < 0) DIE("decode %d", rr);
    VASurfaceID s = (VASurfaceID)(uintptr_t)f->data[3]; vaSyncSurface(va, s);
    Held *h = new Held{}; h->frame = av_frame_clone(f); av_frame_unref(f);
    if (vaExportSurfaceHandle(va, s, VA_SURFACE_ATTRIB_MEM_TYPE_DRM_PRIME_2, VA_EXPORT_SURFACE_READ_ONLY | VA_EXPORT_SURFACE_COMPOSED_LAYERS, &h->d) != VA_STATUS_SUCCESS) DIE("export");
    const VADRMPRIMESurfaceDescriptor &d = h->d;
    if (use_tfu) {
      bool ten = d.layers[0].drm_format == DRM_FORMAT_P030;
      if (!tfu.w) { tfu.alloc(cc->width, cc->height, ten);
        g_format = tfu.fourcc; g_modifier = DRM_FORMAT_MOD_LINEAR;
        printf("TFU route: %.4s SAND128 -> %.4s LINEAR %ux%u pitch %u chroma at %u, pool %zu\n", (const char *)&d.layers[0].drm_format,
               (const char *)&tfu.fourcc, tfu.w, tfu.h, tfu.pitch, tfu.chroma, sizeof tfu.out / sizeof tfu.out[0]);
        for (Tfu::Out &o : tfu.out) { zwp_linux_buffer_params_v1 *pr = zwp_linux_dmabuf_v1_create_params(dmabuf);
          zwp_linux_buffer_params_v1_add(pr, o.dmabuf, 0, 0, tfu.pitch, 0, 0);
          zwp_linux_buffer_params_v1_add(pr, o.dmabuf, 1, tfu.chroma, tfu.pitch, 0, 0);
          o.buf = zwp_linux_buffer_params_v1_create_immed(pr, tfu.w, tfu.h, tfu.fourcc, 0); zwp_linux_buffer_params_v1_destroy(pr);
          if (!o.buf) DIE("create_immed (linear) failed"); wl_buffer_add_listener(o.buf, &out_l, &o); } }
      Tfu::Out *o = nullptr;
      while (!closed) { for (Tfu::Out &c : tfu.out) if (!c.busy) { o = &c; break; } if (o) break;
        if (wl_display_dispatch(dpy) < 0) DIE("dispatch (compositor rejected the buffer?)"); }
      if (!o) break;
      tfu.run(d, *o, ten);
      for (unsigned i = 0; i < d.num_objects; i++) close(d.objects[i].fd); av_frame_free(&h->frame); delete h;
      while (!frame_ready && !closed) if (wl_display_dispatch(dpy) < 0) DIE("dispatch (compositor rejected the buffer?)");
      frame_ready = false; o->busy = true;
      wl_surface_attach(surf, o->buf, 0, 0); wl_surface_damage_buffer(surf, 0, 0, INT32_MAX, INT32_MAX);
      wl_callback *cb = wl_surface_frame(surf); wl_callback_add_listener(cb, &cb_l, nullptr);
      if (pres) { struct wp_presentation_feedback *pf = wp_presentation_feedback(pres, surf); wp_presentation_feedback_add_listener(pf, &pf_l, nullptr); }
      wl_surface_commit(surf); committed++; g_committed = committed;
      if (committed == 30) { g0 = gpu_stats(); t30 = std::chrono::steady_clock::now(); p30 = presented; }
      wl_display_flush(dpy); continue;
    }
    if (committed == 0) {
      g_format = d.layers[0].drm_format; g_modifier = d.objects[d.layers[0].object_index[0]].drm_format_modifier;
      printf("EXPORT %ux%u fourcc=%.4s planes=%u", d.width, d.height, (const char *)&d.layers[0].drm_format, d.layers[0].num_planes);
      for (unsigned p = 0; p < d.layers[0].num_planes; p++) { unsigned o = d.layers[0].object_index[p];
        printf(" | p%u obj=%u off=%u pitch=%u mod=0x%016llx", p, o, d.layers[0].offset[p], d.layers[0].pitch[p], (unsigned long long)d.objects[o].drm_format_modifier); }
      printf("\n"); }
    zwp_linux_buffer_params_v1 *pr = zwp_linux_dmabuf_v1_create_params(dmabuf);
    for (unsigned p = 0; p < d.layers[0].num_planes; p++) { unsigned o = d.layers[0].object_index[p]; uint64_t m = d.objects[o].drm_format_modifier;
      zwp_linux_buffer_params_v1_add(pr, d.objects[o].fd, p, d.layers[0].offset[p], d.layers[0].pitch[p], m >> 32, m & 0xffffffff); }
    h->buf = zwp_linux_buffer_params_v1_create_immed(pr, d.width, d.height, d.layers[0].drm_format, 0);
    zwp_linux_buffer_params_v1_destroy(pr);
    if (!h->buf) { failed++; DIE("create_immed failed"); }
    wl_buffer_add_listener(h->buf, &buf_l, h);
    while (!frame_ready && !closed) if (wl_display_dispatch(dpy) < 0) DIE("dispatch (compositor rejected the buffer?)");
    frame_ready = false;
    wl_surface_attach(surf, h->buf, 0, 0); wl_surface_damage_buffer(surf, 0, 0, INT32_MAX, INT32_MAX);
    wl_callback *cb = wl_surface_frame(surf); wl_callback_add_listener(cb, &cb_l, nullptr);
    if (pres) { struct wp_presentation_feedback *pf = wp_presentation_feedback(pres, surf); wp_presentation_feedback_add_listener(pf, &pf_l, nullptr); }
    wl_surface_commit(surf); committed++; g_committed = committed; held.push_back(h);
    if (committed == 30) { g0 = gpu_stats(); t30 = std::chrono::steady_clock::now(); p30 = presented; } // after kwin settles
    wl_display_flush(dpy);
    // Free released buffers (in order; a released one is no longer read by the compositor).
    while (!held.empty() && held.front()->done) { Held *o = held.front(); held.pop_front(); wl_buffer_destroy(o->buf);
      for (unsigned i = 0; i < o->d.num_objects; i++) close(o->d.objects[i].fd); av_frame_free(&o->frame); delete o; }
    if (held.size() > 6) wl_display_roundtrip(dpy);
  }
  for (int i = 0; i < 10 && presented + discarded < committed; i++) wl_display_roundtrip(dpy);
  Gpu g1 = gpu_stats(); auto t1 = std::chrono::steady_clock::now();
  double wall = std::chrono::duration<double>(t1 - t0).count();
  { double sec = std::chrono::duration<double>(t1 - t30).count(); int n = presented - p30;
    if (g0.ok && g1.ok && n > 0)
      printf("GPU from frame 30: %.2fs %d frames presented, v3d busy per frame bin=%.2fms render=%.2fms tfu=%.2fms (%.0f%% of the time)\n",
             sec, n, (g1.bin - g0.bin) / n, (g1.render - g0.render) / n, (g1.tfu - g0.tfu) / n,
             100.0 * ((g1.bin - g0.bin) + (g1.render - g0.render) + (g1.tfu - g0.tfu)) / (1000.0 * sec)); }
  if (use_tfu && tfu.jobs) printf("TFU detile %d frames, %.2f ms per frame (submit to done, both planes)\n", tfu.jobs, tfu.ms / tfu.jobs);
  printf("SCANOUT surface_updates=%d surface_scanout_tranches=%d ours_in_scanout=%d\n", surff.updates, surff.scanout_tranches, surff.scanout_ours);
  double span = last_t - first_t;
  printf("RESULT vaplane committed=%d presented=%d discarded=%d zero_copy=%d released=%d failed=%d wall=%.2fs present_fps=%.1f looped=%d\n",
         committed, presented, discarded, zero_copy, released, failed, wall, presented > 1 ? (presented - 1) / span : 0.0, eof);
  return 0;
}
