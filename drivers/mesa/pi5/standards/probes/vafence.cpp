// SPDX-License-Identifier: MIT
// vafence: does each decoded VA frame carry a new write fence on its dmabufs?
// Decodes FILE through VA-API, exports every frame (vaExportSurfaceHandle) and reads the fence a reader would
// wait for (DMA_BUF_IOCTL_EXPORT_SYNC_FILE, READ) with SYNC_IOC_FILE_INFO. A driver that attaches a write fence
// per decode gives a new fence timestamp each time a buffer is decoded into again; without one the kernel hands
// back its shared stub fence. Prints per-frame lines and RESULT (PASS when every re-decode changed the fence).
// Usage: vafence FILE [frames=30]
#include <linux/dma-buf.h>
#include <linux/sync_file.h>
#include <sys/ioctl.h>
#include <unistd.h>
#include <va/va.h>
#include <va/va_drmcommon.h>
extern "C" {
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <libavutil/hwcontext.h>
#include <libavutil/hwcontext_vaapi.h>
}
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <string>

#define DIE(...) do { fprintf(stderr, __VA_ARGS__); fprintf(stderr, "\n"); printf("RESULT vafence FAIL\n"); exit(2); } while (0)

struct Fence { std::string driver, obj; unsigned long long ts = 0; int n = 0; };
static Fence read_fence(int dmabuf) {
  Fence f; dma_buf_export_sync_file e{}; e.flags = DMA_BUF_SYNC_READ; e.fd = -1;
  if (ioctl(dmabuf, DMA_BUF_IOCTL_EXPORT_SYNC_FILE, &e)) { f.driver = "export-failed"; return f; }
  sync_file_info info{}; sync_fence_info fi[4]{}; info.num_fences = 4; info.sync_fence_info = (uint64_t)(uintptr_t)fi;
  if (!ioctl(e.fd, SYNC_IOC_FILE_INFO, &info)) {
    f.n = info.num_fences; f.driver = info.num_fences ? fi[0].driver_name : info.name; f.obj = info.num_fences ? fi[0].obj_name : "";
    f.ts = info.num_fences ? fi[0].timestamp_ns : 0; }
  close(e.fd); return f; }

int main(int argc, char **argv) {
  if (argc < 2) DIE("usage: vafence FILE [frames]");
  const int frames = argc > 2 ? atoi(argv[2]) : 30;
  AVFormatContext *fmt = nullptr; if (avformat_open_input(&fmt, argv[1], nullptr, nullptr) < 0) DIE("open");
  avformat_find_stream_info(fmt, nullptr); const AVCodec *codec = nullptr;
  int si = av_find_best_stream(fmt, AVMEDIA_TYPE_VIDEO, -1, -1, &codec, 0); if (si < 0) DIE("no video");
  AVCodecContext *cc = avcodec_alloc_context3(codec); avcodec_parameters_to_context(cc, fmt->streams[si]->codecpar);
  AVBufferRef *hw = nullptr; if (av_hwdevice_ctx_create(&hw, AV_HWDEVICE_TYPE_VAAPI, "/dev/dri/renderD128", nullptr, 0) < 0) DIE("vaapi");
  cc->hw_device_ctx = av_buffer_ref(hw); cc->extra_hw_frames = 2;
  cc->get_format = [](AVCodecContext *, const enum AVPixelFormat *f) { for (; *f != AV_PIX_FMT_NONE; f++) if (*f == AV_PIX_FMT_VAAPI) return *f; return AV_PIX_FMT_NONE; };
  if (avcodec_open2(cc, codec, nullptr) < 0) DIE("codec open");
  VADisplay va = ((AVVAAPIDeviceContext *)((AVHWDeviceContext *)hw->data)->hwctx)->display;
  AVPacket *pkt = av_packet_alloc(); AVFrame *f = av_frame_alloc();
  std::map<VASurfaceID, unsigned long long> last; int n = 0, redecodes = 0, changed = 0, fenced = 0;
  while (n < frames) {
    int r = avcodec_receive_frame(cc, f);
    if (r == AVERROR(EAGAIN)) { if (av_read_frame(fmt, pkt) < 0) break; if (pkt->stream_index == si) avcodec_send_packet(cc, pkt); av_packet_unref(pkt); continue; }
    if (r < 0) DIE("decode %d", r);
    VASurfaceID s = (VASurfaceID)(uintptr_t)f->data[3]; vaSyncSurface(va, s);
    VADRMPRIMESurfaceDescriptor d;
    if (vaExportSurfaceHandle(va, s, VA_SURFACE_ATTRIB_MEM_TYPE_DRM_PRIME_2, VA_EXPORT_SURFACE_READ_ONLY | VA_EXPORT_SURFACE_SEPARATE_LAYERS, &d)) DIE("export");
    Fence fe = read_fence(d.objects[0].fd);
    bool is_new = fe.n && fe.ts && (!last.count(s) || last[s] != fe.ts);
    if (last.count(s)) { redecodes++; changed += is_new; }
    fenced += fe.n && fe.ts;
    printf("FRAME %d surface 0x%x fence=%s/%s ts=%llu %s\n", n, s, fe.driver.c_str(), fe.obj.c_str(), fe.ts, last.count(s) ? (is_new ? "new-since-last-decode" : "SAME-as-last-decode") : "first");
    last[s] = fe.ts;
    for (unsigned i = 0; i < d.num_objects; i++) close(d.objects[i].fd);
    av_frame_unref(f); n++; }
  printf("SUMMARY frames=%d fenced=%d surfaces=%zu redecodes=%d fence_changed=%d\n", n, fenced, last.size(), redecodes, changed);
  // A buffer decoded before its first export has no fence yet (nothing could have cached it); every re-decode must.
  bool pass = n && redecodes && changed == redecodes;
  printf("RESULT vafence %s\n", pass ? "PASS" : "FAIL");
  return pass ? 0 : 1;
}
