/*
 * Command: last-hit memo for Crocus shader-variant lookups.  See crocus_shader_memo.h.
 * SPDX-License-Identifier: MIT
 */
#include "crocus_shader_memo.h"

#include <cstring>
#include <new>

namespace {
constexpr unsigned kIds = 16;        /* > CROCUS_CACHE_FF_GS */
constexpr uint32_t kMaxKey = 1024;   /* larger keys are simply not remembered */

struct Entry {
   void *shader = nullptr;
   uint32_t size = 0;
   alignas(16) unsigned char key[kMaxKey];
};
} // namespace

struct crocus_shader_memo {
   Entry e[kIds];
};

extern "C" {

struct crocus_shader_memo *
crocus_shader_memo_create(void)
{
   return new (std::nothrow) crocus_shader_memo;
}

void
crocus_shader_memo_destroy(struct crocus_shader_memo *memo)
{
   delete memo;
}

void *
crocus_shader_memo_find(struct crocus_shader_memo *memo, unsigned cache_id,
                        uint32_t key_size, const void *key)
{
   if (!memo || cache_id >= kIds)
      return nullptr;
   const Entry &e = memo->e[cache_id];
   if (!e.shader || e.size != key_size || std::memcmp(e.key, key, key_size) != 0)
      return nullptr;
   return e.shader;
}

void
crocus_shader_memo_store(struct crocus_shader_memo *memo, unsigned cache_id,
                         uint32_t key_size, const void *key, void *shader)
{
   if (!memo || cache_id >= kIds || key_size > kMaxKey || !shader)
      return;
   Entry &e = memo->e[cache_id];
   e.size = key_size;
   std::memcpy(e.key, key, key_size);
   e.shader = shader;
}

} // extern "C"
