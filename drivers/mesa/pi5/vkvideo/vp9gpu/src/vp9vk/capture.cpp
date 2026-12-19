// Turns libvpx's parsed blocks into GPU records. The control flow mirrors
// libvpx's decode_block() / dec_build_inter_predictors_sb() /
// vp9_filter_block_plane_ss00/ss11() line by line so that token decoding,
// prediction geometry and loop-filter decisions stay identical.
// SPDX-License-Identifier: BSD-3-Clause
#include "vp9vk/capture_internal.h"

#include <algorithm>
#include <cstring>

namespace vp9gpu {

void FrameWork::Reset(int sb_cols_, int sb_rows_) {
  decoded = show = false;
  show_slot = slot = -1;
  ref_slot[0] = ref_slot[1] = ref_slot[2] = -1;
  sb_cols = sb_cols_;
  sb_rows = sb_rows_;
  inter.clear();
  for (auto &t : tx) t.clear();
  coef.clear();
  resid_words = 0;
  sb_intra.resize(size_t(sb_cols) * sb_rows * 3);
  for (auto &v : sb_intra) v.clear();
  intra.clear();
  chains.clear();
  chain_steps.clear();
  lf = false;
  lf_cells.assign(size_t(sb_cols) * sb_rows * 192, 0);
  lf_list.clear();
  lf_steps.clear();
}

namespace {

// Copies the block's dequantised coefficients (libvpx leaves them in raster
// order in pd->dqcoeff) and clears them as libvpx's inverse transform does.
uint32_t TakeCoefs(FrameWork &fw, tran_low_t *dq, const ScanOrder *sc, int eob) {
  uint32_t n = 0;
  for (int c = 0; c < eob; ++c) {
    const int pos = sc->scan[c];
    if (dq[pos] != 0) {
      fw.coef.push_back(pos);
      fw.coef.push_back(dq[pos]);
      dq[pos] = 0;
      ++n;
    }
  }
  return n;
}

// Adds a transform record; returns the residual offset (intra) or 0.
uint32_t AddTx(FrameWork &fw, int plane, int x, int y, TX_SIZE tx, int type, bool lossless,
               bool intra, tran_low_t *dq, const ScanOrder *sc, int eob) {
  const uint32_t first = uint32_t(fw.coef.size() / 2);
  const uint32_t n = TakeCoefs(fw, dq, sc, eob);
  const int side = 4 << tx;
  uint32_t res = 0;
  if (intra) {
    res = fw.resid_words;
    fw.resid_words += uint32_t(side * side);
  }
  auto &v = fw.tx[tx];
  v.push_back(uint32_t(x) | uint32_t(y) << 16);
  v.push_back(uint32_t(plane) | uint32_t(tx == TX_32X32 ? 0 : type) << 2 |
              uint32_t(lossless) << 4 | uint32_t(intra) << 5 | n << 8);
  v.push_back(first);
  v.push_back(res);
  return res;
}

void AddInter(FrameWork &fw, MACROBLOCKD *xd, int plane, int bw, int bh, int x, int y,
              int w, int h, int mi_x, int mi_y, int filter, const MV mvs[2],
              const struct scale_factors *const sfs[2], const int is_scaled[2],
              const int refk[2], int nref) {
  const struct macroblockd_plane *const pd = &xd->plane[plane];
  const int bx = (-xd->mb_to_left_edge >> (3 + pd->subsampling_x)) + x;
  const int by = (-xd->mb_to_top_edge >> (3 + pd->subsampling_y)) + y;
  fw.inter.push_back(uint32_t(bx) | uint32_t(by) << 16);
  fw.inter.push_back(uint32_t(w) | uint32_t(h) << 8 | uint32_t(plane) << 16 |
                     uint32_t(filter) << 18 | uint32_t(nref == 2) << 20);
  for (int r = 0; r < 2; ++r) {
    if (r >= nref) {
      fw.inter.push_back(0);
      fw.inter.push_back(0);
      fw.inter.push_back(0);
      continue;
    }
    const struct scale_factors *const sf = sfs[r];
    const MV *const mv = &mvs[r];
    MV32 scaled_mv;
    int x0, y0, xs, ys;
    if (is_scaled[r]) {
      const MV mv_q4 = clamp_mv_to_umv_border_sb(xd, mv, bw, bh, pd->subsampling_x,
                                                 pd->subsampling_y);
      const int x_start = (-xd->mb_to_left_edge >> (3 + pd->subsampling_x));
      const int y_start = (-xd->mb_to_top_edge >> (3 + pd->subsampling_y));
      x0 = sf->scale_value_x(x_start + x, sf);
      y0 = sf->scale_value_y(y_start + y, sf);
      scaled_mv = vp9_scale_mv(&mv_q4, mi_x + x, mi_y + y, sf);
      xs = sf->x_step_q4;
      ys = sf->y_step_q4;
    } else {
      x0 = bx;
      y0 = by;
      scaled_mv.row = mv->row * (1 << (1 - pd->subsampling_y));
      scaled_mv.col = mv->col * (1 << (1 - pd->subsampling_x));
      xs = ys = 16;
    }
    const int subpel_x = scaled_mv.col & SUBPEL_MASK;
    const int subpel_y = scaled_mv.row & SUBPEL_MASK;
    x0 += scaled_mv.col >> SUBPEL_BITS;
    y0 += scaled_mv.row >> SUBPEL_BITS;
    fw.inter.push_back(uint32_t(x0));
    fw.inter.push_back(uint32_t(y0));
    fw.inter.push_back(uint32_t(subpel_x) | uint32_t(subpel_y) << 4 | uint32_t(xs) << 8 |
                       uint32_t(ys) << 16 | uint32_t(refk[r]) << 24);
  }
}

}  // namespace

void CaptureBlock(FrameWork &fw, VP9Decoder *pbi, TileWorkerData *twd, int mi_row, int mi_col,
                  BLOCK_SIZE bsize, int /*bwl*/, int /*bhl*/) {
  VP9_COMMON *const cm = &pbi->common;
  MACROBLOCKD *const xd = &twd->xd;
  MODE_INFO *const mi = xd->mi[0];
  const int less8x8 = bsize < BLOCK_8X8;
  const int sb = (mi_row >> 3) * fw.sb_cols + (mi_col >> 3);

  if (!is_inter_block(mi)) {
    for (int plane = 0; plane < MAX_MB_PLANE; ++plane) {
      struct macroblockd_plane *const pd = &xd->plane[plane];
      const TX_SIZE tx_size = plane ? get_uv_tx_size(mi, pd) : mi->tx_size;
      const int num_4x4_w = pd->n4_w;
      const int num_4x4_h = pd->n4_h;
      const int step = (1 << tx_size);
      const int max_blocks_wide =
          num_4x4_w + (xd->mb_to_right_edge >= 0 ? 0
                                                 : xd->mb_to_right_edge >> (5 + pd->subsampling_x));
      const int max_blocks_high =
          num_4x4_h + (xd->mb_to_bottom_edge >= 0
                           ? 0
                           : xd->mb_to_bottom_edge >> (5 + pd->subsampling_y));
      xd->max_blocks_wide = xd->mb_to_right_edge >= 0 ? 0 : max_blocks_wide;
      xd->max_blocks_high = xd->mb_to_bottom_edge >= 0 ? 0 : max_blocks_high;
      const int px = (mi_col * MI_SIZE) >> pd->subsampling_x;
      const int py = (mi_row * MI_SIZE) >> pd->subsampling_y;
      auto &chain = fw.sb_intra[size_t(sb) * 3 + plane];
      for (int row = 0; row < max_blocks_high; row += step) {
        for (int col = 0; col < max_blocks_wide; col += step) {
          PREDICTION_MODE mode = (plane == 0) ? mi->mode : mi->uv_mode;
          if (mi->sb_type < BLOCK_8X8 && plane == 0) mode = mi->bmi[(row << 1) + col].as_mode;
          const int have_top = row || (xd->above_mi != nullptr);
          const int have_left = col || (xd->left_mi != nullptr);
          const int have_right = (col + step) < (1 << pd->n4_wl);
          uint32_t has_res = 0, res = 0;
          if (!mi->skip) {
            const TX_TYPE tx_type =
                (plane || xd->lossless) ? DCT_DCT : intra_mode_to_tx_type_lookup[mode];
            const ScanOrder *sc = (plane || xd->lossless) ? &vp9_default_scan_orders[tx_size]
                                                          : &vp9_scan_orders[tx_size][tx_type];
            const int eob =
                vp9_decode_block_tokens(twd, plane, sc, col, row, tx_size, mi->segment_id);
            if (eob > 0) {
              res = AddTx(fw, plane, px + 4 * col, py + 4 * row, tx_size, tx_type, xd->lossless,
                          true, pd->dqcoeff, sc, eob);
              has_res = 1;
            }
          }
          chain.push_back(uint32_t(px + 4 * col) | uint32_t(py + 4 * row) << 16);
          chain.push_back(uint32_t(plane) | uint32_t(tx_size) << 2 | uint32_t(mode) << 4 |
                          uint32_t(have_top) << 8 | uint32_t(have_left) << 9 |
                          uint32_t(have_right) << 10 | has_res << 11);
          chain.push_back(res);
          chain.push_back(0);
        }
      }
    }
    return;
  }

  // Inter prediction (dec_build_inter_predictors_sb).
  {
    const int mi_x = mi_col * MI_SIZE;
    const int mi_y = mi_row * MI_SIZE;
    const int is_compound = has_second_ref(mi);
    const int nref = 1 + is_compound;
    const struct scale_factors *sfs[2] = {nullptr, nullptr};
    int is_scaled[2] = {0, 0}, refk[2] = {0, 0};
    for (int ref = 0; ref < nref; ++ref) {
      const MV_REFERENCE_FRAME frame = mi->ref_frame[ref];
      RefBuffer *ref_buf = &cm->frame_refs[frame - LAST_FRAME];
      const struct scale_factors *const sf = &ref_buf->sf;
      if (!vp9_is_valid_scale(sf))
        vpx_internal_error(xd->error_info, VPX_CODEC_UNSUP_BITSTREAM,
                           "Reference frame has invalid dimensions");
      sfs[ref] = sf;
      is_scaled[ref] = vp9_is_scaled(sf);
      refk[ref] = frame - LAST_FRAME;
      xd->block_refs[ref] = ref_buf;
    }
    const int filter = mi->interp_filter;
    if (bsize < BLOCK_8X8) {
      for (int plane = 0; plane < MAX_MB_PLANE; ++plane) {
        struct macroblockd_plane *const pd = &xd->plane[plane];
        const int num_4x4_w = pd->n4_w;
        const int num_4x4_h = pd->n4_h;
        const int n4w_x4 = 4 * num_4x4_w;
        const int n4h_x4 = 4 * num_4x4_h;
        int i = 0;
        for (int y = 0; y < num_4x4_h; ++y) {
          for (int x = 0; x < num_4x4_w; ++x) {
            MV mvs[2];
            for (int ref = 0; ref < nref; ++ref) mvs[ref] = average_split_mvs(pd, mi, ref, i);
            ++i;
            AddInter(fw, xd, plane, n4w_x4, n4h_x4, 4 * x, 4 * y, 4, 4, mi_x, mi_y, filter, mvs,
                     sfs, is_scaled, refk, nref);
          }
        }
      }
    } else {
      MV mvs[2];
      for (int ref = 0; ref < nref; ++ref) mvs[ref] = mi->mv[ref].as_mv;
      for (int plane = 0; plane < MAX_MB_PLANE; ++plane) {
        struct macroblockd_plane *const pd = &xd->plane[plane];
        const int n4w_x4 = 4 * pd->n4_w;
        const int n4h_x4 = 4 * pd->n4_h;
        AddInter(fw, xd, plane, n4w_x4, n4h_x4, 0, 0, n4w_x4, n4h_x4, mi_x, mi_y, filter, mvs,
                 sfs, is_scaled, refk, nref);
      }
    }
  }

  // Residual (reconstruct_inter_block).
  if (!mi->skip) {
    int eobtotal = 0;
    for (int plane = 0; plane < MAX_MB_PLANE; ++plane) {
      struct macroblockd_plane *const pd = &xd->plane[plane];
      const TX_SIZE tx_size = plane ? get_uv_tx_size(mi, pd) : mi->tx_size;
      const int num_4x4_w = pd->n4_w;
      const int num_4x4_h = pd->n4_h;
      const int step = (1 << tx_size);
      const int max_blocks_wide =
          num_4x4_w + (xd->mb_to_right_edge >= 0 ? 0
                                                 : xd->mb_to_right_edge >> (5 + pd->subsampling_x));
      const int max_blocks_high =
          num_4x4_h + (xd->mb_to_bottom_edge >= 0
                           ? 0
                           : xd->mb_to_bottom_edge >> (5 + pd->subsampling_y));
      xd->max_blocks_wide = xd->mb_to_right_edge >= 0 ? 0 : max_blocks_wide;
      xd->max_blocks_high = xd->mb_to_bottom_edge >= 0 ? 0 : max_blocks_high;
      const int px = (mi_col * MI_SIZE) >> pd->subsampling_x;
      const int py = (mi_row * MI_SIZE) >> pd->subsampling_y;
      const ScanOrder *sc = &vp9_default_scan_orders[tx_size];
      for (int row = 0; row < max_blocks_high; row += step) {
        for (int col = 0; col < max_blocks_wide; col += step) {
          const int eob =
              vp9_decode_block_tokens(twd, plane, sc, col, row, tx_size, mi->segment_id);
          if (eob > 0)
            AddTx(fw, plane, px + 4 * col, py + 4 * row, tx_size, DCT_DCT, xd->lossless, false,
                  pd->dqcoeff, sc, eob);
          eobtotal += eob;
        }
      }
    }
    if (!less8x8 && eobtotal == 0) mi->skip = 1;  // skip loopfilter
  }
}

// ---- loop filter -----------------------------------------------------------
namespace {

struct Cell {
  uint8_t vt = 0, vi = 0, ht = 0, hi = 0, vl = 0, vil = 0, hl = 0, hil = 0;
  uint32_t Pack() const {
    return uint32_t(vt) | uint32_t(vi) << 2 | uint32_t(ht) << 3 | uint32_t(hi) << 5 |
           uint32_t(vl) << 6 | uint32_t(vil) << 12 | uint32_t(hl) << 18 | uint32_t(hil) << 24;
  }
};

// filter_selectively_vert_row2, recording instead of filtering.
void VertRow2(int ss, unsigned m16, unsigned m8, unsigned m4, unsigned mint, const uint8_t *lfl,
              Cell *row0, Cell *row1) {
  const unsigned cutoff = ss ? 0xff : 0xffff;
  const int fwd = ss ? 4 : 8;
  const unsigned dual_one = 1u | (1u << fwd);
  Cell *rows[2] = {row0, row1};
  int col = 0;
  for (unsigned mask = (m16 | m8 | m4 | mint) & cutoff; mask; mask = (mask & ~dual_one) >> 1) {
    if (mask & dual_one) {
      const uint8_t lv[2] = {lfl[0], lfl[fwd]};
      auto set = [&](unsigned m, uint8_t type, bool share) {
        if (!(m & dual_one)) return;
        if ((m & dual_one) == dual_one) {
          for (int k = 0; k < 2; ++k) {
            rows[k][col].vt = type;
            rows[k][col].vl = share ? lv[0] : lv[k];
          }
        } else {
          const int k = !(m & 1);
          rows[k][col].vt = type;
          rows[k][col].vl = lv[k];
        }
      };
      set(m16, 3, true);  // vpx_lpf_vertical_16_dual uses the first row's level
      set(m8, 2, false);
      set(m4, 1, false);
      if (mint & dual_one) {
        for (int k = 0; k < 2; ++k) {
          if (mint & (k ? (1u << fwd) : 1u)) {
            rows[k][col].vi = 1;
            rows[k][col].vil = lv[k];
          }
        }
      }
    }
    ++col;
    ++lfl;
    m16 >>= 1;
    m8 >>= 1;
    m4 >>= 1;
    mint >>= 1;
  }
}

// filter_selectively_horiz, recording instead of filtering.
void Horiz(unsigned m16, unsigned m8, unsigned m4, unsigned mint, const uint8_t *lfl, Cell *row) {
  int col = 0;
  int count;
  for (unsigned mask = m16 | m8 | m4 | mint; mask; mask >>= count) {
    count = 1;
    if (mask & 1) {
      const uint8_t l = lfl[0];
      auto edge = [&](int c, uint8_t type, uint8_t lv) {
        row[c].ht = type;
        row[c].hl = lv;
      };
      auto in = [&](int c, uint8_t lv) {
        row[c].hi = 1;
        row[c].hil = lv;
      };
      if (m16 & 1) {
        if ((m16 & 3) == 3) {  // vpx_lpf_horizontal_16_dual: one level for both
          edge(col, 3, l);
          edge(col + 1, 3, l);
          count = 2;
        } else {
          edge(col, 3, l);
        }
      } else if ((m8 & 1) || (m4 & 1)) {
        const unsigned m = (m8 & 1) ? m8 : m4;
        const uint8_t type = (m8 & 1) ? 2 : 1;
        if ((m & 3) == 3) {
          const uint8_t ln = lfl[1];
          edge(col, type, l);
          edge(col + 1, type, ln);
          if ((mint & 3) == 3) {
            in(col, l);
            in(col + 1, ln);
          } else if (mint & 1) {
            in(col, l);
          } else if (mint & 2) {
            in(col + 1, ln);
          }
          count = 2;
        } else {
          edge(col, type, l);
          if (mint & 1) in(col, l);
        }
      } else {
        in(col, l);
      }
    }
    col += count;
    lfl += count;
    m16 >>= count;
    m8 >>= count;
    m4 >>= count;
    mint >>= count;
  }
}

void CellsSs00(VP9_COMMON *cm, int mi_row, const LOOP_FILTER_MASK *lfm, Cell cells[64]) {
  uint64_t m16 = lfm->left_y[TX_16X16], m8 = lfm->left_y[TX_8X8], m4 = lfm->left_y[TX_4X4];
  uint64_t mint = lfm->int_4x4_y;
  for (int r = 0; r < MI_BLOCK_SIZE && mi_row + r < cm->mi_rows; r += 2) {
    VertRow2(0, unsigned(m16), unsigned(m8), unsigned(m4), unsigned(mint), &lfm->lfl_y[r << 3],
             &cells[r * 8], &cells[(r + 1) * 8]);
    m16 >>= 16;
    m8 >>= 16;
    m4 >>= 16;
    mint >>= 16;
  }
  m16 = lfm->above_y[TX_16X16];
  m8 = lfm->above_y[TX_8X8];
  m4 = lfm->above_y[TX_4X4];
  mint = lfm->int_4x4_y;
  for (int r = 0; r < MI_BLOCK_SIZE && mi_row + r < cm->mi_rows; r++) {
    unsigned a16 = 0, a8 = 0, a4 = 0;
    if (mi_row + r != 0) {
      a16 = unsigned(m16 & 0xff);
      a8 = unsigned(m8 & 0xff);
      a4 = unsigned(m4 & 0xff);
    }
    Horiz(a16, a8, a4, unsigned(mint & 0xff), &lfm->lfl_y[r << 3], &cells[r * 8]);
    m16 >>= 8;
    m8 >>= 8;
    m4 >>= 8;
    mint >>= 8;
  }
}

void CellsSs11(VP9_COMMON *cm, int mi_row, const LOOP_FILTER_MASK *lfm, Cell cells[64]) {
  uint8_t lfl_uv[16] = {};
  uint16_t m16 = lfm->left_uv[TX_16X16], m8 = lfm->left_uv[TX_8X8], m4 = lfm->left_uv[TX_4X4];
  uint16_t mint = lfm->int_4x4_uv;
  for (int r = 0; r < MI_BLOCK_SIZE && mi_row + r < cm->mi_rows; r += 4) {
    for (int c = 0; c < (MI_BLOCK_SIZE >> 1); c++) {
      lfl_uv[(r << 1) + c] = lfm->lfl_y[(r << 3) + (c << 1)];
      lfl_uv[((r + 2) << 1) + c] = lfm->lfl_y[((r + 2) << 3) + (c << 1)];
    }
    const int cr = r >> 1;
    VertRow2(1, m16, m8, m4, mint, &lfl_uv[r << 1], &cells[cr * 8], &cells[(cr + 1) * 8]);
    m16 >>= 8;
    m8 >>= 8;
    m4 >>= 8;
    mint >>= 8;
  }
  m16 = lfm->above_uv[TX_16X16];
  m8 = lfm->above_uv[TX_8X8];
  m4 = lfm->above_uv[TX_4X4];
  mint = lfm->int_4x4_uv;
  for (int r = 0; r < MI_BLOCK_SIZE && mi_row + r < cm->mi_rows; r += 2) {
    const int skip_border_4x4_r = mi_row + r == cm->mi_rows - 1;
    const unsigned mint_r = skip_border_4x4_r ? 0 : (mint & 0xf);
    unsigned a16 = 0, a8 = 0, a4 = 0;
    if (mi_row + r != 0) {
      a16 = m16 & 0xf;
      a8 = m8 & 0xf;
      a4 = m4 & 0xf;
    }
    Horiz(a16, a8, a4, mint_r, &lfl_uv[r << 1], &cells[(r >> 1) * 8]);
    m16 >>= 4;
    m8 >>= 4;
    m4 >>= 4;
    mint >>= 4;
  }
}

// filter_selectively_vert (non-dual), recording instead of filtering.
void Vert(unsigned m16, unsigned m8, unsigned m4, unsigned mint, const uint8_t *lfl, Cell *row) {
  int col = 0;
  for (unsigned mask = m16 | m8 | m4 | mint; mask; mask >>= 1) {
    const uint8_t l = lfl[0];
    if (mask & 1) {
      const uint8_t type = (m16 & 1) ? 3 : (m8 & 1) ? 2 : (m4 & 1) ? 1 : 0;
      if (type) {
        row[col].vt = type;
        row[col].vl = l;
      }
    }
    if (mint & 1) {
      row[col].vi = 1;
      row[col].vil = l;
    }
    ++col;
    ++lfl;
    m16 >>= 1;
    m8 >>= 1;
    m4 >>= 1;
    mint >>= 1;
  }
}

// vp9_filter_block_plane_non420 (4:2:2 and 4:4:0 chroma), recording.
void CellsNon420(VP9_COMMON *cm, int ss_x, int ss_y, int mi_row, int mi_col, Cell cells[64]) {
  static const int mode_lf_lut[MB_MODE_COUNT] = {0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 0, 1};
  struct macroblockd_plane plane{};
  plane.subsampling_x = ss_x;
  plane.subsampling_y = ss_y;
  const int row_step = 1 << ss_y;
  const int col_step = 1 << ss_x;
  const int row_step_stride = cm->mi_stride * row_step;
  MODE_INFO **mi_8x8 = cm->mi_grid_visible + mi_row * cm->mi_stride + mi_col;
  unsigned mask_16x16[MI_BLOCK_SIZE] = {}, mask_8x8[MI_BLOCK_SIZE] = {}, mask_4x4[MI_BLOCK_SIZE] = {},
           mask_4x4_int[MI_BLOCK_SIZE] = {};
  uint8_t lfl[MI_BLOCK_SIZE * MI_BLOCK_SIZE] = {};
  for (int r = 0; r < MI_BLOCK_SIZE && mi_row + r < cm->mi_rows; r += row_step) {
    unsigned m16c = 0, m8c = 0, m4c = 0;
    for (int c = 0; c < MI_BLOCK_SIZE && mi_col + c < cm->mi_cols; c += col_step) {
      const MODE_INFO *mi = mi_8x8[c];
      const BLOCK_SIZE sb_type = mi[0].sb_type;
      const int skip_this = mi[0].skip && is_inter_block(mi);
      const int block_edge_left = (num_4x4_blocks_wide_lookup[sb_type] > 1)
                                      ? !(c & (num_8x8_blocks_wide_lookup[sb_type] - 1))
                                      : 1;
      const int skip_this_c = skip_this && !block_edge_left;
      const int block_edge_above = (num_4x4_blocks_high_lookup[sb_type] > 1)
                                       ? !(r & (num_8x8_blocks_high_lookup[sb_type] - 1))
                                       : 1;
      const int skip_this_r = skip_this && !block_edge_above;
      const TX_SIZE tx_size = get_uv_tx_size(mi, &plane);
      const int skip_border_4x4_c = ss_x && mi_col + c == cm->mi_cols - 1;
      const int skip_border_4x4_r = ss_y && mi_row + r == cm->mi_rows - 1;
      const uint8_t level =
          cm->lf_info.lvl[mi->segment_id][mi->ref_frame[0]][mode_lf_lut[mi->mode]];
      if (!(lfl[(r << 3) + (c >> ss_x)] = level)) continue;
      const unsigned bit = 1u << (c >> ss_x);
      if (tx_size == TX_32X32 || tx_size == TX_16X16) {
        const int m = tx_size == TX_32X32 ? 3 : 1;
        if (!skip_this_c && ((c >> ss_x) & m) == 0) {
          if (!skip_border_4x4_c) m16c |= bit;
          else m8c |= bit;
        }
        if (!skip_this_r && ((r >> ss_y) & m) == 0) {
          if (!skip_border_4x4_r) mask_16x16[r] |= bit;
          else mask_8x8[r] |= bit;
        }
      } else {
        if (!skip_this_c) {
          if (tx_size == TX_8X8 || ((c >> ss_x) & 3) == 0) m8c |= bit;
          else m4c |= bit;
        }
        if (!skip_this_r) {
          if (tx_size == TX_8X8 || ((r >> ss_y) & 3) == 0) mask_8x8[r] |= bit;
          else mask_4x4[r] |= bit;
        }
        if (!skip_this && tx_size < TX_8X8 && !skip_border_4x4_c) mask_4x4_int[r] |= bit;
      }
    }
    const unsigned border_mask = ~(mi_col == 0 ? 1u : 0u);
    Vert(m16c & border_mask, m8c & border_mask, m4c & border_mask, mask_4x4_int[r], &lfl[r << 3],
         &cells[(r >> ss_y) * 8]);
    mi_8x8 += row_step_stride;
  }
  for (int r = 0; r < MI_BLOCK_SIZE && mi_row + r < cm->mi_rows; r += row_step) {
    const int skip_border_4x4_r = ss_y && mi_row + r == cm->mi_rows - 1;
    const unsigned mint_r = skip_border_4x4_r ? 0 : mask_4x4_int[r];
    unsigned a16 = 0, a8 = 0, a4 = 0;
    if (mi_row + r != 0) {
      a16 = mask_16x16[r];
      a8 = mask_8x8[r];
      a4 = mask_4x4[r];
    }
    Horiz(a16, a8, a4, mint_r, &lfl[r << 3], &cells[(r >> ss_y) * 8]);
  }
}

}  // namespace

bool CaptureFinish(FrameWork &fw, VP9Decoder *pbi, std::string &error) {
  VP9_COMMON *const cm = &pbi->common;
  // Intra chains, grouped by wavefront step (sb_row + sb_col).
  const int nsteps = fw.sb_cols + fw.sb_rows - 1;
  fw.chain_steps.assign(size_t(nsteps) + 1, 0);
  for (int s = 0; s < nsteps; ++s) {
    fw.chain_steps[s] = uint32_t(fw.chains.size() / 4);
    for (int r = std::max(0, s - fw.sb_cols + 1); r < fw.sb_rows && r <= s; ++r) {
      const int c = s - r;
      for (int p = 0; p < 3; ++p) {
        const auto &v = fw.sb_intra[(size_t(r) * fw.sb_cols + c) * 3 + p];
        if (v.empty()) continue;
        fw.chains.push_back(uint32_t(fw.intra.size() / 4));
        fw.chains.push_back(uint32_t(v.size() / 4));
        fw.chains.push_back(0);
        fw.chains.push_back(0);
        fw.intra.insert(fw.intra.end(), v.begin(), v.end());
      }
    }
  }
  fw.chain_steps[nsteps] = uint32_t(fw.chains.size() / 4);

  fw.lf = cm->lf.filter_level && !cm->skip_loop_filter;
  if (fw.lf) {
    const bool s420 = cm->subsampling_x == 1 && cm->subsampling_y == 1;
    const bool s444 = cm->subsampling_x == 0 && cm->subsampling_y == 0;
    for (int lvl = 0; lvl < 64; ++lvl) {
      const loop_filter_thresh &t = cm->lf_info.lfthr[lvl];
      fw.lf_thr[lvl] = uint32_t(t.mblim[0]) | uint32_t(t.lim[0]) << 8 | uint32_t(t.hev_thr[0]) << 16;
    }
    for (int r = 0; r < fw.sb_rows; ++r) {
      for (int c = 0; c < fw.sb_cols; ++c) {
        const int mi_row = r * MI_BLOCK_SIZE, mi_col = c * MI_BLOCK_SIZE;
        LOOP_FILTER_MASK *lfm = get_lfm(&cm->lf, mi_row, mi_col);
        vp9_adjust_mask(cm, mi_row, mi_col, lfm);
        Cell y[64], uv[64];
        CellsSs00(cm, mi_row, lfm, y);
        if (s420) CellsSs11(cm, mi_row, lfm, uv);
        else if (!s444) CellsNon420(cm, cm->subsampling_x, cm->subsampling_y, mi_row, mi_col, uv);
        uint32_t *out = &fw.lf_cells[(size_t(r) * fw.sb_cols + c) * 192];
        for (int i = 0; i < 64; ++i) {
          out[i] = y[i].Pack();
          const uint32_t u = s444 ? out[i] : uv[i].Pack();
          out[64 + i] = u;
          out[128 + i] = u;
        }
      }
    }
    const int lsteps = fw.sb_cols + 2 * (fw.sb_rows - 1);
    fw.lf_steps.assign(size_t(lsteps) + 1, 0);
    for (int s = 0; s < lsteps; ++s) {
      fw.lf_steps[s] = uint32_t(fw.lf_list.size());
      for (int r = 0; r < fw.sb_rows; ++r) {
        const int c = s - 2 * r;
        if (c >= 0 && c < fw.sb_cols) fw.lf_list.push_back(uint32_t(r * fw.sb_cols + c));
      }
    }
    fw.lf_steps[lsteps] = uint32_t(fw.lf_list.size());
  }
  return true;
}

}  // namespace vp9gpu
