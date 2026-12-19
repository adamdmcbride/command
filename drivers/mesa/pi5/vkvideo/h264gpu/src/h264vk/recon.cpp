// h264gpu reconstruction front end (see recon.h).
//
// GPU data per picture (all 32-bit words, layouts mirrored in shaders/):
//  mb     48 words per macroblock, at mb_y * mb_width + mb_x:
//         0 flags | cbp << 8 | i16 mode << 16 | chroma mode << 20
//         1 qp | cqp0 << 8 | cqp1 << 16     2 slice record offset
//         3 coefficient offset or ~0         4 topleft | topright availability << 16
//         5-6 Intra4x4/8x8 modes (4 bits, decode order)
//         7-14 ref idx int8 [list][raster 4x4]   15-46 mv int16x2 [list][raster 4x4]
//         47 mb_x | mb_y << 16
//  coef   200 words per coded macroblock (int16: luma 256 in FFmpeg storage,
//         luma DC 16, Cb 64, Cr 64), or 96 words of I_PCM samples
//  slices 388-word header per slice (+ implicit weight table):
//         0 use_weight | use_weight_chroma << 2 | luma denom << 4 | chroma denom << 8
//         1 dequant set offset  2 implicit table offset  3 implicit row stride
//         4.. ref slot | parity << 8 [2][48]  100.. luma w | o << 16 [2][48]
//         196.. chroma w | o << 16 [2][48][2]
//  lists  inter MBs, intra MBs by wavefront, deblock (edge offset, count) by wavefront
//  edges  3 words: x | y << 16, kind | plane << 4 | rowmul << 6 | alpha << 16 | beta << 24, tc0 x4
//  dq     dequant sets: [6][52][16] then [6][52][64]
// SPDX-License-Identifier: BSD-2-Clause
#include "recon.h"

#include <sys/mman.h>

#include <chrono>
#include <cstring>

extern "C" {
#include "libavutil/buffer.h"
#include "libavutil/frame.h"
#include "libavutil/pixfmt.h"
}

namespace h264vk {

namespace {
constexpr uint32_t kMbWords = 48, kCoefWords = 200, kPcmWords = 96, kSliceHdr = 388;
constexpr uint32_t kDqWords = 6 * 52 * 16 + 6 * 52 * 64;
double NowMs() {
  return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now().time_since_epoch()).count();
}
uint32_t Align(uint32_t v, uint32_t a) { return (v + a - 1) / a * a; }
}  // namespace

Recon::~Recon() {
  for (Slot &s : slots_)
    if (s.cpu) munmap(s.cpu, s.cpu_size);
}

const H264GpuHooks *Recon::hooks() {
  hooks_.opaque = this;
  hooks_.slice_begin = HookSlice;
  hooks_.mb = HookMb;
  hooks_.lf_mb = HookLfMb;
  hooks_.edge = HookEdge;
  hooks_.pic_end = HookPicEnd;
  return &hooks_;
}

int Recon::SlotOf(const AVFrame *f) const {
  if (!f || !f->buf[0]) return -1;
  auto *r = static_cast<SlotRef *>(av_buffer_get_opaque(f->buf[0]));
  return r ? int(r->slot) : -1;
}

void Recon::FreeBuffer(void *opaque, uint8_t *) {
  auto *r = static_cast<SlotRef *>(opaque);
  r->self->slots_[r->slot].used = false;
  delete r;
}

int Recon::GetBuffer(AVCodecContext *avctx, AVFrame *frame, int) {
  Recon *self = static_cast<Recon *>(avctx->opaque);
  if (frame->format != AV_PIX_FMT_YUV420P && frame->format != AV_PIX_FMT_YUVJ420P) {
    self->Fail(std::string("unsupported pixel format ") + std::to_string(frame->format) + " (8-bit 4:2:0 only)");
    self->unsupported_++;
    return AVERROR_PATCHWELCOME;
  }
  const uint32_t mbw = uint32_t(frame->width + 15) / 16, mbh = uint32_t(frame->height + 15) / 16;
  std::string err;
  if (mbw != self->mbw_ || mbh != self->mbh_) {
    for (const Slot &s : self->slots_)
      if (s.used) {
        self->Fail("resolution change with pictures still referenced");
        return AVERROR_PATCHWELCOME;
      }
    for (Slot &s : self->slots_)
      if (s.cpu) munmap(s.cpu, s.cpu_size);
    self->slots_.assign(std::max<int>(avctx->refs, 1) + 6, Slot());
    self->mbw_ = mbw;
    self->mbh_ = mbh;
  }
  int slot = -1;
  for (size_t i = 0; i < self->slots_.size(); ++i)
    if (!self->slots_[i].used) {
      slot = int(i);
      break;
    }
  if (slot < 0) {
    slot = int(self->slots_.size());
    self->slots_.resize(self->slots_.size() + 4);
  }
  if (!self->be_.EnsurePool(mbw, mbh, uint32_t(self->slots_.size()), err)) {
    self->Fail(err);
    return AVERROR(ENOMEM);
  }
  Slot &s = self->slots_[slot];
  if (!s.cpu) {
    // CPU mirror of the picture layout. FFmpeg only computes addresses in
    // it (loop-filter edge positions) and reads borders it never uses, so
    // untouched anonymous pages cost nothing.
    s.ls[0] = int(Align(mbw * 16, 64));
    s.ls[1] = s.ls[2] = int(Align(mbw * 8, 64));
    s.off[0] = 0;
    s.off[1] = size_t(s.ls[0]) * mbh * 16;
    s.off[2] = s.off[1] + size_t(s.ls[1]) * mbh * 8;
    s.cpu_size = s.off[2] + size_t(s.ls[2]) * mbh * 8 + 4096;
    void *p = mmap(nullptr, s.cpu_size, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (p == MAP_FAILED) return AVERROR(ENOMEM);
    s.cpu = static_cast<uint8_t *>(p);
  }
  auto *ref = new SlotRef{self, uint32_t(slot)};
  frame->buf[0] = av_buffer_create(s.cpu, s.cpu_size, FreeBuffer, ref, 0);
  if (!frame->buf[0]) {
    delete ref;
    return AVERROR(ENOMEM);
  }
  for (int p = 0; p < 3; ++p) {
    frame->data[p] = s.cpu + s.off[p];
    frame->linesize[p] = s.ls[p];
  }
  s.used = true;
  return 0;
}

bool Recon::Map(const AVFrame *frame, View &v) {
  int slot = SlotOf(frame);
  if (slot < 0) return false;
  const Slot &s = slots_[slot];
  be_.Wait(s.seq);
  const uint32_t lw = mbw_ * 16, lh = mbh_ * 16;
  const size_t plane_off[3] = {0, size_t(lw) * lh, size_t(lw) * lh + size_t(lw / 2) * (lh / 2)};
  const uint8_t *base = be_.slot_bytes(uint32_t(slot));
  for (int p = 0; p < 3; ++p) {
    ptrdiff_t off = frame->data[p] - (s.cpu + s.off[p]);
    int x = int(off % s.ls[p]), y = int(off / s.ls[p]);
    v.stride[p] = p ? lw / 2 : lw;
    v.plane[p] = base + plane_off[p] + size_t(y) * v.stride[p] + x;
  }
  v.width = frame->width;
  v.height = frame->height;
  return true;
}

void Recon::BeginPicture(const H264GpuSlice *s) {
  fr_ = &be_.Acquire();
  cur_slot_ = SlotOf(s->cur);
  structure_ = s->picture_structure;
  pmbw_ = uint32_t(s->mb_width);
  pmbh_ = uint32_t(s->mb_height) >> (structure_ != 3 ? 1 : 0);
  std::string err;
  if (!be_.EnsureFrames(pmbw_ * pmbh_, err)) Fail(err);
  coef_words_ = 0;
  slice_words_ = 0;
  edge_count_ = 0;
  dq_sets_ = 0;
  inter_.clear();
  intra_.clear();
  lf_order_.clear();
  edge_off_.assign(pmbw_ * pmbh_, 0);
  edge_cnt_.assign(pmbw_ * pmbh_, 0);
  lf_mb_ = -1;
  active_ = true;
}

void Recon::HookSlice(void *o, const H264GpuSlice *s) {
  Recon *self = static_cast<Recon *>(o);
  if (s->bit_depth != 8 || s->chroma_format_idc > 1) {
    self->Fail("only 8-bit 4:2:0 and 4:0:0 are supported");
    self->unsupported_++;
  }
  if (self->failed()) return;
  if (!self->active_) self->BeginPicture(s);
  self->mbaff_ = s->mbaff != 0;
  self->gray_ = s->chroma_format_idc == 0;
  if (self->failed()) return;
  Frame &f = *self->fr_;
  // dequant set
  uint32_t dq = 0;
  int k;
  for (k = 0; k < int(self->dq_sets_); ++k)
    if (self->dq_keys_[k] == s->dq4) break;
  if (k == int(self->dq_sets_)) {
    if (k == 4) {
      self->Fail("more than 4 dequantisation tables in one picture");
      return;
    }
    uint32_t *d = static_cast<uint32_t *>(f.dq.host) + k * kDqWords;
    memcpy(d, s->dq4, 6 * 52 * 16 * 4);
    memcpy(d + 6 * 52 * 16, s->dq8, 6 * 52 * 64 * 4);
    self->dq_keys_[k] = s->dq4;
    self->dq_offs_[k] = uint32_t(k) * kDqWords;
    self->dq_sets_++;
  }
  dq = self->dq_offs_[k];
  const uint32_t rc0 = uint32_t(s->ref_count[0]), rc1 = uint32_t(s->ref_count[1]);
  // implicit weights [ref0][ref1][parity]; MBAFF field macroblocks use the
  // field reference indices 16.. (FFmpeg's (16 + ref) ^ (mb_y & 1))
  const uint32_t ia = s->mbaff ? 16 + 2 * rc0 : rc0, ib = s->mbaff ? 16 + 2 * rc1 : rc1;
  const uint32_t need = kSliceHdr + (s->use_weight == 2 ? ia * ib * 2 : 0);
  std::string err;
  if (!self->be_.GrowFrameBuffer(f, &Frame::slices, size_t(self->slice_words_ + need) * 4, err)) {
    self->Fail(err);
    return;
  }
  uint32_t *w = static_cast<uint32_t *>(f.slices.host) + self->slice_words_;
  memset(w, 0, kSliceHdr * 4);
  w[0] = uint32_t(s->use_weight & 3) | uint32_t(s->use_weight_chroma & 1) << 2 |
         uint32_t(s->luma_log2_weight_denom & 7) << 4 | uint32_t(s->chroma_log2_weight_denom & 7) << 8;
  w[1] = dq;
  w[2] = self->slice_words_ + kSliceHdr;
  w[3] = ib;
  for (int l = 0; l < s->list_count; ++l)
    for (int i = 0; i < 48; ++i) {
      if (!s->ref_frame[l][i]) continue;
      int slot = self->SlotOf(s->ref_frame[l][i]);
      if (slot < 0) continue;
      w[4 + l * 48 + i] = uint32_t(slot) | uint32_t(s->ref_reference[l][i] & 3) << 8;
      w[100 + l * 48 + i] = uint32_t(s->luma_weight[i][l][0] & 0xFFFF) | uint32_t(s->luma_weight[i][l][1]) << 16;
      for (int c = 0; c < 2; ++c)
        w[196 + (l * 48 + i) * 2 + c] =
            uint32_t(s->chroma_weight[i][l][c][0] & 0xFFFF) | uint32_t(s->chroma_weight[i][l][c][1]) << 16;
    }
  if (s->use_weight == 2)
    for (uint32_t a = 0; a < ia; ++a)
      for (uint32_t b = 0; b < ib; ++b)
        for (uint32_t f = 0; f < 2; ++f) w[kSliceHdr + (a * ib + b) * 2 + f] = uint32_t(s->implicit_weight[a][b][f]);
  self->cur_slice_ = self->slice_words_;
  self->slice_words_ += need;
}

void Recon::HookMb(void *o, const H264GpuMb *m) {
  Recon *self = static_cast<Recon *>(o);
  if (self->failed() || !self->active_) return;
  if (m->flags & H264GPU_MB_BYPASS) {
    self->Fail("lossless (transform bypass) macroblocks are not supported yet");
    self->unsupported_++;
    return;
  }
  Frame &f = *self->fr_;
  // In field pictures FFmpeg counts mb_y in frame rows (2 * row + bottom).
  const uint32_t mby = self->structure_ != 3 ? uint32_t(m->mb_y) >> 1 : uint32_t(m->mb_y);
  const uint32_t idx = mby * self->pmbw_ + uint32_t(m->mb_x);
  uint32_t *r = static_cast<uint32_t *>(f.mb.host) + idx * kMbWords;
  const uint32_t cbp = uint32_t(m->cbp) & 0x3F;
  // MBAFF field macroblock (in field pictures every MB is a field MB of the
  // field itself, handled by the picture layout)
  const bool fieldmb = self->mbaff_ && (m->flags & H264GPU_MB_FIELD);
  r[0] = (m->flags & (fieldmb ? 0xFF : 0xFF & ~H264GPU_MB_FIELD)) | cbp << 8 | uint32_t(m->i16_mode & 15) << 16 | uint32_t(m->chroma_mode & 15) << 20;
  r[1] = uint32_t(m->qp & 0xFF) | uint32_t(m->cqp[0] & 0xFF) << 8 | uint32_t(m->cqp[1] & 0xFF) << 16;
  r[2] = self->cur_slice_;
  r[4] = (m->topleft_avail & 0xFFFF) | (m->topright_avail & 0xFFFF) << 16;
  r[5] = r[6] = 0;
  for (int i = 0; i < 16; ++i) r[5 + (i >> 3)] |= uint32_t(m->intra4x4[i] & 15) << (4 * (i & 7));
  // MBAFF field macroblock: field reference index as FFmpeg's recon uses it
  for (int l = 0; l < 2; ++l)
    for (int q = 0; q < 4; ++q) {
      uint32_t v = 0;
      for (int b = 0; b < 4; ++b) {
        int r = m->ref[l][q * 4 + b];
        if (fieldmb && r >= 0) r = (16 + r) ^ (m->mb_y & 1);
        v |= uint32_t(uint8_t(int8_t(r))) << (8 * b);
      }
      r[7 + l * 4 + q] = v;
    }
  for (int l = 0; l < 2; ++l)
    for (int b = 0; b < 16; ++b)
      r[15 + l * 16 + b] = uint32_t(uint16_t(m->mv[l][b][0])) | uint32_t(uint16_t(m->mv[l][b][1])) << 16;
  r[47] = uint32_t(m->mb_x) | mby << 16;
  const bool pcm = m->flags & H264GPU_MB_PCM;
  const bool coded = pcm || cbp || (m->flags & H264GPU_MB_INTRA16x16);
  if (coded) {
    const uint32_t n = pcm ? kPcmWords : kCoefWords;
    std::string err;
    if (!self->be_.GrowFrameBuffer(f, &Frame::coef, size_t(self->coef_words_ + n) * 4, err)) {
      self->Fail(err);
      return;
    }
    uint32_t *c = static_cast<uint32_t *>(f.coef.host) + self->coef_words_;
    if (pcm) {
      memcpy(c, m->pcm, 384);
    } else {
      auto *c16 = reinterpret_cast<int16_t *>(c);
      memcpy(c16, m->coef, 256 * 2);
      memcpy(c16 + 256, m->luma_dc, 16 * 2);
      memcpy(c16 + 272, m->coef + 256, 64 * 2);
      memcpy(c16 + 336, m->coef + 512, 64 * 2);
    }
    r[3] = self->coef_words_;
    self->coef_words_ += n;
  } else {
    r[3] = 0xFFFFFFFFu;
  }
  if (pcm || (m->flags & H264GPU_MB_INTER))
    self->inter_.push_back(idx);
  else
    self->intra_.push_back(idx);
}

// Groups the edges of the macroblock just filtered by plane (luma, Cb, Cr),
// keeping the CPU's order inside each plane, and packs the three counts.
// Planes never share samples, so the shader filters them side by side.
void Recon::FlushLfMb() {
  if (lf_mb_ < 0 || !fr_) return;
  const uint32_t off = edge_off_[lf_mb_], n = edge_cnt_[lf_mb_];
  if (n == 0) return;
  uint32_t *e = static_cast<uint32_t *>(fr_->edges.host) + off * 3;
  edge_tmp_.assign(e, e + n * 3);
  uint32_t cnt[3] = {0, 0, 0}, k = 0;
  for (uint32_t plane = 0; plane < 3; ++plane)
    for (uint32_t i = 0; i < n; ++i)
      if (((edge_tmp_[i * 3 + 1] >> 4) & 3) == plane) {
        memcpy(e + k * 3, &edge_tmp_[i * 3], 12);
        ++k;
        ++cnt[plane];
      }
  if (cnt[0] > 255 || cnt[1] > 255 || cnt[2] > 255) {
    Fail("more than 255 edges of one plane in a macroblock");
    return;
  }
  edge_cnt_[lf_mb_] = cnt[0] | cnt[1] << 8 | cnt[2] << 16;
}

void Recon::HookLfMb(void *o, int x, int y) {
  Recon *self = static_cast<Recon *>(o);
  if (self->failed() || !self->active_) return;
  self->FlushLfMb();
  if (self->structure_ != 3) y >>= 1;
  self->lf_mb_ = y * int(self->pmbw_) + x;
  self->edge_off_[self->lf_mb_] = self->edge_count_;
  self->edge_cnt_[self->lf_mb_] = 0;
}

void Recon::HookEdge(void *o, int kind, uint8_t *pix, ptrdiff_t stride, int alpha, int beta, const int8_t *tc0) {
  Recon *self = static_cast<Recon *>(o);
  if (self->failed() || !self->active_ || self->lf_mb_ < 0) return;
  const Slot &s = self->slots_[self->cur_slot_];
  const ptrdiff_t off = pix - s.cpu;
  const int p = off < ptrdiff_t(s.off[1]) ? 0 : (off < ptrdiff_t(s.off[2]) ? 1 : 2);
  const ptrdiff_t rel = off - ptrdiff_t(s.off[p]);
  const uint32_t x = uint32_t(rel % s.ls[p]), y = uint32_t(rel / s.ls[p]);
  const uint32_t rowmul = uint32_t(stride / s.ls[p]);
  Frame &f = *self->fr_;
  std::string err;
  if (!self->be_.GrowFrameBuffer(f, &Frame::edges, size_t(self->edge_count_ + 1) * 12, err)) {
    self->Fail(err);
    return;
  }
  uint32_t *w = static_cast<uint32_t *>(f.edges.host) + self->edge_count_ * 3;
  w[0] = x | y << 16;
  w[1] = uint32_t(kind) | uint32_t(p) << 4 | rowmul << 6 | uint32_t(alpha & 0xFF) << 16 | uint32_t(beta & 0xFF) << 24;
  w[2] = tc0 ? (uint32_t(uint8_t(tc0[0])) | uint32_t(uint8_t(tc0[1])) << 8 | uint32_t(uint8_t(tc0[2])) << 16 |
                uint32_t(uint8_t(tc0[3])) << 24)
             : 0;
  self->edge_count_++;
  self->edge_cnt_[self->lf_mb_]++;
}

void Recon::HookPicEnd(void *o, AVFrame *, int) {
  Recon *self = static_cast<Recon *>(o);
  if (!self->active_) return;
  if (!self->failed()) self->FlushLfMb();
  if (!self->failed()) self->EndPicture();
  self->active_ = false;
}

void Recon::EndPicture() {
  const double t0 = NowMs();
  Frame &f = *fr_;
  uint32_t *lw = static_cast<uint32_t *>(f.lists.host);
  std::vector<Dispatch> d;
  int stage_start[kStageCount];
  uint32_t pos = 0;
  stage_start[kStageInter] = 0;
  if (!inter_.empty()) {
    memcpy(lw, inter_.data(), inter_.size() * 4);
    d.push_back({kInter, 0, uint32_t(inter_.size())});
    pos = uint32_t(inter_.size());
  }
  // Wavefront buckets: wave = mb_x + 2 * mb_y. MBAFF works on macroblock
  // pairs: wave = 2 * (mb_x + 2 * pair_row) + bottom.
  const bool pairs = mbaff_;
  auto wave_of = [&](uint32_t mb) {
    const uint32_t x = mb % pmbw_, y = mb / pmbw_;
    return pairs ? 2 * (x + 2 * (y >> 1)) + (y & 1) : x + 2 * y;
  };
  const uint32_t waves = wave_of(pmbw_ * pmbh_ - 1) + 1;
  // intra lists by wave
  std::vector<uint32_t> icnt(waves + 1, 0), dcnt(waves + 1, 0);
  for (uint32_t mb : intra_) icnt[wave_of(mb) + 1]++;
  for (uint32_t i = 1; i <= waves; ++i) icnt[i] += icnt[i - 1];
  {
    std::vector<uint32_t> fill(icnt.begin(), icnt.end() - 1);
    for (uint32_t mb : intra_) lw[pos + fill[wave_of(mb)]++] = mb;
  }
  const uint32_t ipos = pos;
  pos += uint32_t(intra_.size());
  // deblock (edge offset, count) by wave
  uint32_t nd = 0;
  for (uint32_t mb = 0; mb < pmbw_ * pmbh_; ++mb)
    if (edge_cnt_[mb]) {
      dcnt[wave_of(mb) + 1]++;
      nd++;
    }
  for (uint32_t i = 1; i <= waves; ++i) dcnt[i] += dcnt[i - 1];
  {
    std::vector<uint32_t> fill(dcnt.begin(), dcnt.end() - 1);
    for (uint32_t mb = 0; mb < pmbw_ * pmbh_; ++mb)
      if (edge_cnt_[mb]) {
        uint32_t at = pos + 2 * fill[wave_of(mb)]++;
        lw[at] = edge_off_[mb];
        lw[at + 1] = edge_cnt_[mb];
      }
  }
  const uint32_t dpos = pos;
  pos += 2 * nd;
  auto intra_wave = [&](uint32_t wv, bool barrier) {
    if (wv < waves && icnt[wv + 1] > icnt[wv])
      d.push_back({kIntra, ipos + icnt[wv], icnt[wv + 1] - icnt[wv], barrier});
  };
  auto deblock_wave = [&](uint32_t wv) {
    if (dcnt[wv + 1] > dcnt[wv]) d.push_back({kDeblock, dpos + 2 * dcnt[wv], dcnt[wv + 1] - dcnt[wv], true});
  };
  stage_start[kStageIntra] = int(d.size());
  if (!merge_) {
    for (uint32_t wv = 0; wv < waves; ++wv) intra_wave(wv, true);
    stage_start[kStageDeblock] = int(d.size());
    for (uint32_t wv = 0; wv < waves; ++wv) deblock_wave(wv);
  } else {
    // Deblocking wave t changes macroblocks of waves t-2..t only, and no intra
    // macroblock from wave t+L on reads those (its neighbours are in waves
    // >= t+L-3; MBAFF sub-waves: >= t+L-7), so the two run back to back with
    // one barrier after the pair.
    const uint32_t lag = pairs ? 8 : 4;
    for (uint32_t wv = 0; wv < lag && wv < waves; ++wv) intra_wave(wv, true);
    stage_start[kStageDeblock] = int(d.size());
    for (uint32_t wv = 0; wv < waves; ++wv) {
      const bool has_db = dcnt[wv + 1] > dcnt[wv];
      intra_wave(wv + lag, !has_db);
      deblock_wave(wv);
    }
  }
  Push p{};
  const uint32_t lwid = mbw_ * 16, lh = mbh_ * 16;
  const uint32_t base = uint32_t(cur_slot_) * be_.slot_words();
  const bool field = structure_ != 3, bottom = structure_ == 2;
  p.frame_ystride = lwid / 4;
  p.frame_cstride = lwid / 8;
  p.cb_off = lwid * lh / 4;
  p.cr_off = p.cb_off + (lwid / 2) * (lh / 2) / 4;
  p.cur_y = base + (bottom ? p.frame_ystride : 0);
  p.cur_cb = base + p.cb_off + (bottom ? p.frame_cstride : 0);
  p.cur_cr = base + p.cr_off + (bottom ? p.frame_cstride : 0);
  p.ystride = p.frame_ystride * (field ? 2 : 1);
  p.cstride = p.frame_cstride * (field ? 2 : 1);
  p.mbw = pmbw_;
  p.mbh = pmbh_;
  p.slot_words = be_.slot_words();
  p.ref_w = lwid;
  p.ref_h = lh;
  p.flags = (field ? 1u : 0u) | (bottom ? 2u : 0u) | (mbaff_ ? 4u : 0u) | (gray_ ? 8u : 0u);
  std::string err;
  if (!be_.Submit(f, p, d, stage_start, err)) Fail(err);
  slots_[cur_slot_].seq = f.seq;
  record_ms_ += NowMs() - t0;
}

}  // namespace h264vk
