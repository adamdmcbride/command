/*
 * Copyright 2026 Command OS contributors
 * SPDX-License-Identifier: MIT
 *
 * Supergroup packing for compute dispatches whose workgroups already fill
 * whole 16-lane batches.
 *
 * Measured on the Pi 5 (V3D 7.1.10.2): a 1920x1080 storage-image write costs
 * about 280 ns of CSD time per dispatched supergroup on top of about 20 ns per
 * batch, whatever the memory layout (UIF, raster and SSBO writes all cost the
 * same). With one workgroup per supergroup an 8x8 workgroup pass takes 10.7 ms
 * and a 4x4 one 40 ms, against 1.2 ms for the same pixels from a fragment
 * shader. Packing several workgroups into one supergroup spreads that fixed
 * cost: the lanes are full either way, so nothing else about the dispatch
 * changes (shared memory is already allocated per workgroup, and the
 * compiler derives the local workgroup index inside the supergroup).
 */
#include <cstdint>

#include <algorithm>

extern "C" uint32_t /* declared in v3d_util.h */
v3d_csd_pack_whole_batches(bool has_tsy_barrier, uint32_t num_wgs,
                           uint32_t wg_size)
{
   /* A barrier waits for the whole supergroup; keep those as they were. */
   if (has_tsy_barrier || wg_size == 0)
      return 1;

   constexpr uint32_t max_wgs_per_sg = 16;    /* CFG3 WGS_PER_SG is 4 bits */
   constexpr uint32_t max_batches_per_sg = 256; /* BATCHES_PER_SG_M1 is 8 bits */
   const uint32_t by_batches = max_batches_per_sg * 16 / wg_size;

   return std::max<uint32_t>(1, std::min({max_wgs_per_sg, by_batches, num_wgs}));
}
