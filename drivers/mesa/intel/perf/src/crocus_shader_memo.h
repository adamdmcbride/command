/*
 * Command: remembers the last shader-variant lookup per cache id for Crocus.
 *
 * Crocus recomputes a stage's program key whenever state the key depends on
 * might have changed (textures, blend, framebuffer...) and looks the variant
 * up in the program cache: a ralloc'd key box, an XXH32 hash and a hash-table
 * probe per stage per draw.  Most of the time the key is the one the previous
 * draw used; comparing against that last hit skips the lookup.  Cache entries
 * live until the context is destroyed, so a remembered hit never goes stale.
 * SPDX-License-Identifier: MIT
 */
#ifndef CROCUS_SHADER_MEMO_H
#define CROCUS_SHADER_MEMO_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

struct crocus_shader_memo;

struct crocus_shader_memo *crocus_shader_memo_create(void);
void crocus_shader_memo_destroy(struct crocus_shader_memo *memo);
/* Returns the shader remembered for exactly this key, or NULL. */
void *crocus_shader_memo_find(struct crocus_shader_memo *memo, unsigned cache_id,
                              uint32_t key_size, const void *key);
void crocus_shader_memo_store(struct crocus_shader_memo *memo, unsigned cache_id,
                              uint32_t key_size, const void *key, void *shader);

#ifdef __cplusplus
}
#endif

#endif
