/*
 * Command: per-batch SURFACE_STATE offset cache for Crocus.  See crocus_ss_cache.h.
 * SPDX-License-Identifier: MIT
 */
#include "crocus_ss_cache.h"

#include <atomic>
#include <cstring>
#include <new>

namespace {

/* Open addressing with a generation stamp, so a reset is O(1).  A batch
 * rarely holds more than a few hundred distinct surfaces; when the table is
 * three-quarters full new surfaces are simply not cached. */
constexpr unsigned kSlots = 1024;
constexpr unsigned kMaxFill = kSlots * 3 / 4;

struct Slot {
   crocus_ss_key key;
   uint32_t offset;
   uint32_t gen;
};

uint64_t mix(uint64_t h)
{
   h ^= h >> 33;
   h *= 0xff51afd7ed558ccdull;
   h ^= h >> 33;
   return h;
}

unsigned hash_key(const crocus_ss_key &k)
{
   uint64_t h = reinterpret_cast<uintptr_t>(k.obj);
   h = mix(h ^ (uint64_t(k.serial) << 32 | k.kind));
   h = mix(h ^ reinterpret_cast<uintptr_t>(k.bo) ^ k.offset);
   return unsigned(h) & (kSlots - 1);
}

bool same(const crocus_ss_key &a, const crocus_ss_key &b)
{
   return std::memcmp(&a, &b, sizeof(a)) == 0;
}

std::atomic<uint32_t> g_serial{0};

} // namespace

struct crocus_ss_cache {
   Slot slots[kSlots];
   uint32_t gen = 1;
   unsigned fill = 0;
};

extern "C" {

struct crocus_ss_cache *
crocus_ss_cache_create(void)
{
   auto *c = new (std::nothrow) crocus_ss_cache;
   if (c)
      std::memset(c->slots, 0, sizeof(c->slots));
   return c;
}

void
crocus_ss_cache_destroy(struct crocus_ss_cache *cache)
{
   delete cache;
}

void
crocus_ss_cache_reset(struct crocus_ss_cache *cache)
{
   if (!cache)
      return;
   cache->fill = 0;
   if (++cache->gen == 0) {  /* wrapped: clear stamps once every 2^32 batches */
      std::memset(cache->slots, 0, sizeof(cache->slots));
      cache->gen = 1;
   }
}

bool
crocus_ss_cache_find(struct crocus_ss_cache *cache,
                     const struct crocus_ss_key *key, uint32_t *offset)
{
   if (!cache)
      return false;
   for (unsigned i = hash_key(*key), n = 0; n < kSlots; i = (i + 1) & (kSlots - 1), n++) {
      const Slot &s = cache->slots[i];
      if (s.gen != cache->gen)
         return false;
      if (same(s.key, *key)) {
         *offset = s.offset;
         return true;
      }
   }
   return false;
}

void
crocus_ss_cache_add(struct crocus_ss_cache *cache,
                    const struct crocus_ss_key *key, uint32_t offset)
{
   if (!cache || cache->fill >= kMaxFill)
      return;
   for (unsigned i = hash_key(*key);; i = (i + 1) & (kSlots - 1)) {
      Slot &s = cache->slots[i];
      if (s.gen != cache->gen) {
         s.key = *key;
         s.offset = offset;
         s.gen = cache->gen;
         cache->fill++;
         return;
      }
      if (same(s.key, *key)) {
         s.offset = offset;
         return;
      }
   }
}

uint32_t
crocus_ss_next_serial(void)
{
   uint32_t s;
   do
      s = g_serial.fetch_add(1, std::memory_order_relaxed) + 1;
   while (s == 0);
   return s;
}

} // extern "C"
