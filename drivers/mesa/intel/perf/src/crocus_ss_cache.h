/*
 * Command: per-batch cache of SURFACE_STATE offsets for Crocus.
 *
 * Gen4-7 surface states live in the batch's own state buffer, so Crocus
 * re-encodes every texture, render target and buffer surface each time a
 * binding table is rebuilt (any texture, blend or shader change).  Iris keeps
 * surface states in a persistent pool and only rewrites the binding table;
 * this is the batch-local form of the same idea: a surface whose inputs have
 * not changed since it was written into the current batch reuses that copy
 * (and its relocation), so only the binding table is written again.
 *
 * The key holds everything a surface state is computed from.  View objects
 * carry a serial, so a view freed and reallocated at the same address never
 * matches; BOs cannot be reused while the batch still references them.
 * SPDX-License-Identifier: MIT
 */
#ifndef CROCUS_SS_CACHE_H
#define CROCUS_SS_CACHE_H

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

enum crocus_ss_kind {
   CROCUS_SS_SAMPLER_VIEW = 1,
   CROCUS_SS_SAMPLER_VIEW_GATHER,
   CROCUS_SS_RENDER_TARGET,
   CROCUS_SS_RENDER_TARGET_READ,
   CROCUS_SS_UBO,
   CROCUS_SS_NULL,
};

struct crocus_ss_key {
   const void *obj;      /* view, surface or buffer resource */
   const void *bo;
   const void *aux_bo;   /* aux (HiZ/MCS/CCS) buffer when aux is in use */
   uint64_t offset;      /* resource offset + buffer offset */
   uint32_t serial;      /* view/surface serial, 0 for buffers */
   uint32_t kind;        /* enum crocus_ss_kind */
   uint32_t aux_usage;
   uint32_t extra;       /* buffer size, gen4/5 blend bits, null-surface size */
   uint64_t aux_offset;
   uint32_t clear[4];    /* clear colour when aux is in use, else 0 */
};

struct crocus_ss_cache;

struct crocus_ss_cache *crocus_ss_cache_create(void);
void crocus_ss_cache_destroy(struct crocus_ss_cache *cache);
/* Called whenever the batch's state buffer starts over. */
void crocus_ss_cache_reset(struct crocus_ss_cache *cache);
bool crocus_ss_cache_find(struct crocus_ss_cache *cache,
                          const struct crocus_ss_key *key, uint32_t *offset);
void crocus_ss_cache_add(struct crocus_ss_cache *cache,
                         const struct crocus_ss_key *key, uint32_t offset);
/* Unique, never-zero serial for a new view or surface. */
uint32_t crocus_ss_next_serial(void);

#ifdef __cplusplus
}
#endif

#endif
