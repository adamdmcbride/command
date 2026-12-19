// BAR native simulation, Lua host (GPL v2 or later).
//
// What a Lua state's memory comes from: small blocks (nearly all of them: tables,
// their parts, closures, strings) from lists of free blocks by size, the rest from
// the C allocator. One state has one pool and one thread at a time uses it. Nothing
// is given back before the state closes; what is freed is used again. Nothing synced
// depends on addresses (third_party/lua/README.md).
#pragma once

#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <vector>

#if defined(__SANITIZE_ADDRESS__)
#define BARSIM_LUA_POOL_PLAIN 1
#elif defined(__has_feature)
#if __has_feature(address_sanitizer)
#define BARSIM_LUA_POOL_PLAIN 1
#endif
#endif

namespace barsim::lua {

class LuaPool {
public:
	LuaPool() = default;
	LuaPool(const LuaPool&) = delete;
	LuaPool& operator=(const LuaPool&) = delete;
	~LuaPool() { for (void* c : chunks_) std::free(c); }

	// Tests: every block lies somewhere else, by `seed` (0: as ever), before the first Alloc.
	void Perturb(uint32_t seed) { seed_ = seed; }

	// what a lua_Alloc does
	void* Alloc(void* ptr, size_t osize, size_t nsize) {
		if (seed_ != 0) return Scattered(ptr, osize, nsize);
#ifdef BARSIM_LUA_POOL_PLAIN                 // (a sanitizer is to see every block by itself)
		(void)osize;
		if (nsize == 0) { std::free(ptr); return nullptr; }
		return std::realloc(ptr, nsize);
#else
		return Resize(ptr, (ptr == nullptr) ? 0 : osize, nsize);
#endif
	}

private:
	uint32_t seed_ = 0;
	uint32_t Random() { seed_ ^= seed_ << 13; seed_ ^= seed_ >> 17; seed_ ^= seed_ << 5; return seed_; }
	void* Scattered(void* ptr, size_t osize, size_t nsize) {
		void* fresh = nullptr;
		if (nsize > 0) {
			// (a hole left behind now and then, the block at a random place in its own)
			if (Random() % 4 == 0) chunks_.push_back(std::malloc(16 + Random() % 400));
			char* const raw = static_cast<char*>(std::malloc(nsize + 1040));
			if (raw == nullptr) return nullptr;
			char* const at = raw + 16 * (1 + Random() % 64);
			std::memcpy(at - sizeof raw, &raw, sizeof raw);
			fresh = at;
			if (ptr != nullptr) std::memcpy(fresh, ptr, osize < nsize ? osize : nsize);
		}
		if (ptr != nullptr) {
			void* raw;
			std::memcpy(&raw, static_cast<char*>(ptr) - sizeof raw, sizeof raw);
			std::free(raw);
		}
		return fresh;
	}
	static constexpr size_t UNIT = 16, LARGEST = 512, CHUNK = 64 * 1024;
	struct Free { Free* next; };

	void* Resize(void* ptr, size_t osize, size_t nsize) {
		if (nsize > LARGEST && osize > LARGEST) return std::realloc(ptr, nsize);
		const size_t from = Class(osize), to = Class(nsize);
		if (from == to && osize <= LARGEST && nsize <= LARGEST) return ptr;
		void* fresh = nullptr;
		if (nsize > 0) {
			fresh = (nsize <= LARGEST) ? Take(to) : std::malloc(nsize);
			if (fresh == nullptr) return nullptr;
			if (osize > 0) std::memcpy(fresh, ptr, (osize < nsize) ? osize : nsize);
		}
		if (osize > LARGEST) {
			std::free(ptr);
		} else if (osize > 0) {
			Free* f = static_cast<Free*>(ptr);
			f->next = free_[from];
			free_[from] = f;
		}
		return fresh;
	}
	static size_t Class(size_t size) { return (size + UNIT - 1) / UNIT; }   // 0: no block

	void* Take(size_t cls) {
		if (Free* f = free_[cls]) {
			free_[cls] = f->next;
			return f;
		}
		const size_t size = cls * UNIT;
		if (size_t(end_ - at_) < size) {
			void* chunk = std::malloc(CHUNK);
			if (chunk == nullptr) return nullptr;
			// (what is left of the last one: smaller blocks later)
			if (const size_t rest = size_t(end_ - at_) / UNIT; rest > 0) {
				Free* f = reinterpret_cast<Free*>(at_);
				f->next = free_[rest];
				free_[rest] = f;
			}
			chunks_.push_back(chunk);
			at_ = static_cast<char*>(chunk);
			end_ = at_ + CHUNK;
		}
		char* block = at_;
		at_ += size;
		return block;
	}

	Free* free_[LARGEST / UNIT + 1] = {};
	char* at_ = nullptr;
	char* end_ = nullptr;
	std::vector<void*> chunks_;
};

}  // namespace barsim::lua
