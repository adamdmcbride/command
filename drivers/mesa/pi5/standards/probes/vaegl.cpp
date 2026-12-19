// vaegl: VA-API decode -> vaExportSurfaceHandle (DMA-BUF + modifier) -> EGL_EXT_image_dma_buf_import
// -> GL texture, the zero-copy display path a player uses. Checks the imported planes against the
// CPU download (av_hwframe_transfer_data, already bitexact with software decode) and times the loop.
//   vaegl FILE [check_frames] [timed_frames] [glonly_iterations]
// Prints: EXPORT fourcc/modifier/planes, CHECK frame plane bad, RESULT ... and TIMING fps.
#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <GLES3/gl3.h>
#include <GLES2/gl2ext.h>
#include <drm_fourcc.h>
#include <va/va.h>
#include <va/va_drmcommon.h>
extern "C" {
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <libavutil/hwcontext.h>
#include <libavutil/hwcontext_vaapi.h>
}
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <unistd.h>
#include <vector>

#define DIE(...) do { fprintf(stderr, __VA_ARGS__); fprintf(stderr, "\n"); exit(2); } while (0)
static PFNEGLCREATEIMAGEKHRPROC create_image;
static PFNEGLDESTROYIMAGEKHRPROC destroy_image;
static PFNGLEGLIMAGETARGETTEXTURE2DOESPROC image_target;
static EGLDisplay dpy;

static enum AVPixelFormat pick(AVCodecContext *, const enum AVPixelFormat *f) {
  for (; *f != AV_PIX_FMT_NONE; f++) if (*f == AV_PIX_FMT_VAAPI) return *f;
  DIE("no VAAPI format offered");
}

// One EGLImage over plane p of a composed export, as a single-plane format.
static EGLImageKHR plane_image(const VADRMPRIMESurfaceDescriptor &d, unsigned p, uint32_t fourcc,
                               unsigned w, unsigned h) {
  unsigned obj = d.layers[0].object_index[p];
  uint64_t mod = d.objects[obj].drm_format_modifier;
  EGLint a[] = {EGL_WIDTH, (EGLint)w, EGL_HEIGHT, (EGLint)h, EGL_LINUX_DRM_FOURCC_EXT, (EGLint)fourcc,
                EGL_DMA_BUF_PLANE0_FD_EXT, d.objects[obj].fd,
                EGL_DMA_BUF_PLANE0_OFFSET_EXT, (EGLint)d.layers[0].offset[p],
                EGL_DMA_BUF_PLANE0_PITCH_EXT, (EGLint)d.layers[0].pitch[p],
                EGL_DMA_BUF_PLANE0_MODIFIER_LO_EXT, (EGLint)(mod & 0xffffffff),
                EGL_DMA_BUF_PLANE0_MODIFIER_HI_EXT, (EGLint)(mod >> 32), EGL_NONE};
  return create_image(dpy, EGL_NO_CONTEXT, EGL_LINUX_DMA_BUF_EXT, nullptr, a);
}

// Whole NV12/P030 surface as one external image (what a player samples).
static EGLImageKHR full_image(const VADRMPRIMESurfaceDescriptor &d, unsigned w, unsigned h) {
  std::vector<EGLint> a = {EGL_WIDTH, (EGLint)w, EGL_HEIGHT, (EGLint)h, EGL_LINUX_DRM_FOURCC_EXT,
                           (EGLint)d.layers[0].drm_format};
  const EGLint keys[2][5] = {
      {EGL_DMA_BUF_PLANE0_FD_EXT, EGL_DMA_BUF_PLANE0_OFFSET_EXT, EGL_DMA_BUF_PLANE0_PITCH_EXT,
       EGL_DMA_BUF_PLANE0_MODIFIER_LO_EXT, EGL_DMA_BUF_PLANE0_MODIFIER_HI_EXT},
      {EGL_DMA_BUF_PLANE1_FD_EXT, EGL_DMA_BUF_PLANE1_OFFSET_EXT, EGL_DMA_BUF_PLANE1_PITCH_EXT,
       EGL_DMA_BUF_PLANE1_MODIFIER_LO_EXT, EGL_DMA_BUF_PLANE1_MODIFIER_HI_EXT}};
  for (unsigned p = 0; p < d.layers[0].num_planes && p < 2; p++) {
    unsigned obj = d.layers[0].object_index[p];
    uint64_t mod = d.objects[obj].drm_format_modifier;
    EGLint v[5] = {d.objects[obj].fd, (EGLint)d.layers[0].offset[p], (EGLint)d.layers[0].pitch[p],
                   (EGLint)(mod & 0xffffffff), (EGLint)(mod >> 32)};
    for (int k = 0; k < 5; k++) { a.push_back(keys[p][k]); a.push_back(v[k]); }
  }
  a.push_back(EGL_NONE);
  return create_image(dpy, EGL_NO_CONTEXT, EGL_LINUX_DMA_BUF_EXT, nullptr, a.data());
}

static GLuint shader(GLenum t, const char *s) {
  GLuint o = glCreateShader(t); glShaderSource(o, 1, &s, nullptr); glCompileShader(o);
  GLint ok = 0; glGetShaderiv(o, GL_COMPILE_STATUS, &ok);
  if (!ok) { char m[1024]; glGetShaderInfoLog(o, sizeof m, nullptr, m); DIE("compile: %s", m); }
  return o;
}
static GLuint program(const char *fs) {
  static const char *vs = "#version 300 es\nout vec2 uv;\nvoid main(){vec2 p=vec2(gl_VertexID&1,gl_VertexID>>1);"
                          "uv=p;gl_Position=vec4(p*2.0-1.0,0.0,1.0);}\n";
  GLuint p = glCreateProgram(); glAttachShader(p, shader(GL_VERTEX_SHADER, vs));
  glAttachShader(p, shader(GL_FRAGMENT_SHADER, fs)); glLinkProgram(p);
  GLint ok = 0; glGetProgramiv(p, GL_LINK_STATUS, &ok); if (!ok) DIE("link failed");
  return p;
}

int main(int argc, char **argv) {
  if (argc < 2) DIE("usage: vaegl FILE [check_frames] [timed_frames]");
  int check = argc > 2 ? atoi(argv[2]) : 3, timed = argc > 3 ? atoi(argv[3]) : 0, glonly = argc > 4 ? atoi(argv[4]) : 60;
  using clk = std::chrono::steady_clock; auto since = [](clk::time_point t) { return std::chrono::duration<double>(clk::now() - t).count(); };
  double t_decode = 0, t_export = 0, t_gl = 0;
  AVFormatContext *fmt = nullptr;
  if (avformat_open_input(&fmt, argv[1], nullptr, nullptr) < 0) DIE("open %s", argv[1]);
  avformat_find_stream_info(fmt, nullptr);
  const AVCodec *codec = nullptr;
  int si = av_find_best_stream(fmt, AVMEDIA_TYPE_VIDEO, -1, -1, &codec, 0);
  if (si < 0) DIE("no video");
  AVCodecContext *cc = avcodec_alloc_context3(codec);
  avcodec_parameters_to_context(cc, fmt->streams[si]->codecpar);
  AVBufferRef *hw = nullptr;
  if (av_hwdevice_ctx_create(&hw, AV_HWDEVICE_TYPE_VAAPI, "/dev/dri/renderD128", nullptr, 0) < 0) DIE("vaapi device");
  cc->hw_device_ctx = av_buffer_ref(hw); cc->get_format = pick;
  if (avcodec_open2(cc, codec, nullptr) < 0) DIE("codec open");
  VADisplay va = ((AVVAAPIDeviceContext *)((AVHWDeviceContext *)hw->data)->hwctx)->display;

  dpy = eglGetPlatformDisplay(EGL_PLATFORM_SURFACELESS_MESA, EGL_DEFAULT_DISPLAY, nullptr);
  if (!dpy || !eglInitialize(dpy, nullptr, nullptr)) DIE("egl init");
  const char *ext = eglQueryString(dpy, EGL_EXTENSIONS);
  printf("EGL dma_buf_import=%d modifiers=%d\n", !!strstr(ext, "EGL_EXT_image_dma_buf_import "),
         !!strstr(ext, "EGL_EXT_image_dma_buf_import_modifiers"));
  eglBindAPI(EGL_OPENGL_ES_API);
  const EGLint ca[] = {EGL_CONTEXT_MAJOR_VERSION, 3, EGL_CONTEXT_MINOR_VERSION, 2, EGL_NONE};
  EGLContext ctx = eglCreateContext(dpy, EGL_NO_CONFIG_KHR, EGL_NO_CONTEXT, ca);
  if (!ctx || !eglMakeCurrent(dpy, EGL_NO_SURFACE, EGL_NO_SURFACE, ctx)) DIE("egl context");
  create_image = (PFNEGLCREATEIMAGEKHRPROC)eglGetProcAddress("eglCreateImageKHR");
  destroy_image = (PFNEGLDESTROYIMAGEKHRPROC)eglGetProcAddress("eglDestroyImageKHR");
  image_target = (PFNGLEGLIMAGETARGETTEXTURE2DOESPROC)eglGetProcAddress("glEGLImageTargetTexture2DOES");
  GLuint copy = program("#version 300 es\nprecision highp float;\nuniform highp sampler2D t;\nin vec2 uv;\n"
                        "layout(location=0) out highp vec4 o;\nvoid main(){o=texelFetch(t,ivec2(gl_FragCoord.xy),0);}\n");
  GLuint ext_prog = program("#version 300 es\n#extension GL_OES_EGL_image_external_essl3 : require\n"
                            "precision highp float;\nuniform samplerExternalOES t;\nin vec2 uv;\n"
                            "layout(location=0) out vec4 o;\nvoid main(){o=texture(t,uv);}\n");
  GLuint vao; glGenVertexArrays(1, &vao); glBindVertexArray(vao);

  AVPacket *pkt = av_packet_alloc(); AVFrame *f = av_frame_alloc(), *sw = av_frame_alloc();
  int n = 0, bad_total = 0, imported = 0, failed_import = 0, checked = 0;
  unsigned W = 0, H = 0; GLuint fbo = 0, rb = 0;
  VADRMPRIMESurfaceDescriptor last{}; bool last_valid = false;
  auto t0 = std::chrono::steady_clock::now(); int timed_n = 0; bool timing = false;
  while (av_read_frame(fmt, pkt) >= 0) {
    if (pkt->stream_index != si) { av_packet_unref(pkt); continue; }
    avcodec_send_packet(cc, pkt); av_packet_unref(pkt);
    for (;;) {
      auto td = clk::now(); int rr = avcodec_receive_frame(cc, f); if (timing) t_decode += since(td); if (rr != 0) break;
      VASurfaceID s = (VASurfaceID)(uintptr_t)f->data[3];
      W = f->width; H = f->height;
      if (!fbo) {
        glGenRenderbuffers(1, &rb); glBindRenderbuffer(GL_RENDERBUFFER, rb);
        glRenderbufferStorage(GL_RENDERBUFFER, GL_RGBA8, W, H);
        glGenFramebuffers(1, &fbo); glBindFramebuffer(GL_FRAMEBUFFER, fbo);
        glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_RENDERBUFFER, rb);
        glViewport(0, 0, W, H);
      }
      VADRMPRIMESurfaceDescriptor d{};
      auto ts = clk::now(); vaSyncSurface(va, s); if (timing) t_decode += since(ts);
      auto te = clk::now();
      VAStatus st = vaExportSurfaceHandle(va, s, VA_SURFACE_ATTRIB_MEM_TYPE_DRM_PRIME_2,
                                          VA_EXPORT_SURFACE_READ_ONLY | VA_EXPORT_SURFACE_COMPOSED_LAYERS, &d);
      if (st != VA_STATUS_SUCCESS) DIE("vaExportSurfaceHandle: %s", vaErrorStr(st));
      if (timing) t_export += since(te);
      if (n == 0) {
        printf("EXPORT %ux%u fourcc=%.4s objects=%u layers=%u planes=%u\n", d.width, d.height,
               (char *)&d.layers[0].drm_format, d.num_objects, d.num_layers, d.layers[0].num_planes);
        for (unsigned i = 0; i < d.num_objects; i++)
          printf("EXPORT object%u size=%u modifier=0x%016llx (sand128=%d col_height=%llu)\n", i, d.objects[i].size,
                 (unsigned long long)d.objects[i].drm_format_modifier,
                 fourcc_mod_broadcom_mod(d.objects[i].drm_format_modifier) == DRM_FORMAT_MOD_BROADCOM_SAND128,
                 (unsigned long long)fourcc_mod_broadcom_param(d.objects[i].drm_format_modifier));
        for (unsigned p = 0; p < d.layers[0].num_planes; p++)
          printf("EXPORT plane%u object=%u offset=%u pitch=%u\n", p, d.layers[0].object_index[p],
                 d.layers[0].offset[p], d.layers[0].pitch[p]);
      }
      bool ten = d.layers[0].drm_format == DRM_FORMAT_P030;
      if (checked < check && !ten) {
        // Byte check: luma as R8, chroma as GR88, each copied texel-for-texel into the FBO.
        av_frame_unref(sw); sw->format = AV_PIX_FMT_NV12;
        if (av_hwframe_transfer_data(sw, f, 0) < 0) DIE("download");
        for (unsigned p = 0; p < 2; p++) {
          unsigned pw = p ? W / 2 : W, ph = p ? H / 2 : H;
          EGLImageKHR img = plane_image(d, p, p ? DRM_FORMAT_GR88 : DRM_FORMAT_R8, pw, ph);
          if (!img) { printf("CHECK frame=%d plane=%u import_failed egl=0x%x\n", n, p, eglGetError()); failed_import++; continue; }
          GLuint tex; glGenTextures(1, &tex); glBindTexture(GL_TEXTURE_2D, tex); image_target(GL_TEXTURE_2D, img);
          glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST); glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
          glUseProgram(copy); glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
          std::vector<uint8_t> px((size_t)W * H * 4);
          glReadPixels(0, 0, W, H, GL_RGBA, GL_UNSIGNED_BYTE, px.data());
          int bad = 0;
          for (unsigned y = 0; y < ph; y++) for (unsigned x = 0; x < pw; x++) {
            const uint8_t *g = &px[((size_t)y * W + x) * 4], *r = sw->data[p] + (size_t)y * sw->linesize[p];
            if (p ? (g[0] != r[2 * x] || g[1] != r[2 * x + 1]) : g[0] != r[x]) bad++;
          }
          printf("CHECK frame=%d plane=%u gl=0x%x bad=%d of %u\n", n, p, glGetError(), bad, pw * ph);
          bad_total += bad; glDeleteTextures(1, &tex); destroy_image(dpy, img);
        }
        checked++;
      }
      // Player path: whole surface as one external texture.
      auto tg = clk::now();
      EGLImageKHR img = full_image(d, W, H);
      if (img) {
        imported++;
        GLuint tex; glGenTextures(1, &tex); glBindTexture(GL_TEXTURE_EXTERNAL_OES, tex);
        image_target(GL_TEXTURE_EXTERNAL_OES, img);
        glUseProgram(ext_prog); glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
        if (n == 0) {
          uint8_t c[4]; glReadPixels(W / 2, H / 2, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, c);
          printf("EXTERNAL frame0 centre rgba=%u,%u,%u,%u gl=0x%x\n", c[0], c[1], c[2], c[3], glGetError());
          if (ten) {
            av_frame_unref(sw); sw->format = AV_PIX_FMT_P010;
            if (av_hwframe_transfer_data(sw, f, 0) < 0) DIE("download p010");
          }
          if (sw->data[0]) {
            // Pixel centres sample the stored chroma exactly at even x,y: compare there.
            std::vector<uint8_t> px((size_t)W * H * 4);
            glReadPixels(0, 0, W, H, GL_RGBA, GL_UNSIGNED_BYTE, px.data());
            int worst = 0; double sum = 0; int cnt = 0;
            for (unsigned y = 0; y < H; y += 8) for (unsigned x = 0; x < W; x += 8) {
              // uv=(x+0.5)/W samples texel x; the FBO row y is image row y (no flip in this draw).
              double Y, U, V;
              if (ten) {  // P010: 10 significant bits in the top of each 16-bit word; scale to 8-bit code values.
                const uint16_t *yr = (const uint16_t *)(sw->data[0] + (size_t)y * sw->linesize[0]);
                const uint16_t *cr = (const uint16_t *)(sw->data[1] + (size_t)(y / 2) * sw->linesize[1]);
                Y = (yr[x] >> 6) / 4.0; U = (cr[x & ~1u] >> 6) / 4.0; V = (cr[(x & ~1u) + 1] >> 6) / 4.0;
              } else {
                Y = sw->data[0][(size_t)y * sw->linesize[0] + x]; U = sw->data[1][(size_t)(y / 2) * sw->linesize[1] + (x & ~1u)];
                V = sw->data[1][(size_t)(y / 2) * sw->linesize[1] + (x & ~1u) + 1];
              }
              double yy = 1.164 * (Y - 16), r = yy + 1.596 * (V - 128), g = yy - 0.392 * (U - 128) - 0.813 * (V - 128), b = yy + 2.017 * (U - 128);
              double e[3] = {r, g, b};
              for (int k = 0; k < 3; k++) {
                double v = e[k] < 0 ? 0 : e[k] > 255 ? 255 : e[k];
                int d = abs((int)px[((size_t)y * W + x) * 4 + k] - (int)(v + 0.5));
                worst = d > worst ? d : worst; sum += d; cnt++;
              }
            }
            printf("EXTERNAL frame0 %s vs BT.601-limited of the download: mean_abs=%.2f max_abs=%d\n", ten ? "P030" : "NV12", sum / cnt, worst);
            if (ten) { checked++; bad_total += sum / cnt > 3.0; }
          }
        }
        glFlush(); glDeleteTextures(1, &tex); destroy_image(dpy, img);
      } else if (n == 0) printf("EXTERNAL import_failed egl=0x%x\n", eglGetError());
      if (timing) t_gl += since(tg);
      if (last_valid) for (unsigned i = 0; i < last.num_objects; i++) close(last.objects[i].fd);
      last = d; last_valid = true;
      n++;
      if (n == check && timed) { glFinish(); t0 = std::chrono::steady_clock::now(); timing = true; }
      else if (timing) timed_n++;
      if (timing && timed_n >= timed) goto done;
      av_frame_unref(f);
    }
  }
done:
  glFinish();
  if (timing && timed_n) {
    double s = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
    printf("TIMING decode+export+import+draw frames=%d seconds=%.3f fps=%.1f\n", timed_n, s, timed_n / s);
    printf("TIMING cpu_ms_per_frame decode_wait=%.2f export=%.2f gl_submit=%.2f\n", 1e3 * t_decode / timed_n,
           1e3 * t_export / timed_n, 1e3 * t_gl / timed_n);
  }
  // GL alone: re-import and draw the last decoded surface (a player redrawing a frame), GPU-bound.
  if (glonly && last_valid) {
    glFinish(); auto tg = clk::now();
    for (int i = 0; i < glonly; i++) {
      EGLImageKHR img = full_image(last, W, H); if (!img) break;
      GLuint tex; glGenTextures(1, &tex); glBindTexture(GL_TEXTURE_EXTERNAL_OES, tex);
      image_target(GL_TEXTURE_EXTERNAL_OES, img); glUseProgram(ext_prog); glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
      glFlush(); glDeleteTextures(1, &tex); destroy_image(dpy, img);
    }
    glFinish(); double s = since(tg);
    printf("TIMING gl_only import+detile+draw iterations=%d fps=%.1f\n", glonly, glonly / s);
  }
  printf("RESULT vaegl frames=%d checked=%d bad=%d import_failed=%d external_imported=%d\n", n, checked, bad_total,
         failed_import, imported);
  return 0;
}
