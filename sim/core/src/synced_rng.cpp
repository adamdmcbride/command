// BAR native simulation core. Follows Recoil's rules (GPL v2 or later).
//
// Recoil's synced random numbers (System/GlobalRNG.h, Lua/LuaHandleSynced.cpp)
// and where the Sim keeps them. See barsim/synced_rng.h.
#include "barsim/synced_rng.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#if defined(__APPLE__) || defined(__linux__)
#include <execinfo.h>
#endif

#include <algorithm>

#include "barsim/sim.h"

namespace barsim {

uint32_t SyncedRNG::NextInt(uint32_t N) {
	// PCG32::bnext, on this stream's own step counter
	const uint32_t threshold = (0u - N) % N;
	uint32_t r = 0;

	for (r = Next(); r < threshold; r = Next()) {}

	// (debugging aid: BARSIM_RNG_LOG=1 lists every draw as the engine's
	// /DumpRNG does, with the stream position after it; =2 adds who drew)
	static const char* const logEnv = std::getenv("BARSIM_RNG_LOG");
	if (logEnv != nullptr) {
		std::fprintf(stderr, "RNG pos=%llu N=%u, R=%u", static_cast<unsigned long long>(steps), N, r % N);
#if defined(__APPLE__) || defined(__linux__)
		if (logEnv[0] == '2') {
			void* frames[8];
			const int n = backtrace(frames, 8);
			char** names = backtrace_symbols(frames, n);
			for (int i = 1; names != nullptr && i < n; ++i) {
				const char* at = std::strstr(names[i], "_ZN");
				std::fprintf(stderr, " <%.48s", at != nullptr ? at : "?");
			}
			std::free(names);
		}
#endif
		std::fprintf(stderr, "\n");
	}

	return (r % N);
}

Vec3 SyncedRNG::NextVector(float y) {
	Vec3 ret;

	do {
		ret.x = (NextFloat() * 2.0f - 1.0f);
		ret.y = (NextFloat() * 2.0f - 1.0f) * y;
		ret.z = (NextFloat() * 2.0f - 1.0f);
	} while (ret.SqLength() > 1.0f);

	return ret;
}

int SyncedRNG::LuaRandom(int lower, int upper) {
	const float diff = float(int32_t(uint32_t(upper) - uint32_t(lower)));
	const float r = NextFloat();

	return std::clamp(int32_t(uint32_t(lower) + uint32_t(ToInt(r * (diff + 1.0f)))), lower, upper);
}

void Sim::SetSyncedRandomSeed(uint64_t seed, uint64_t skip) {
	rng_.SetSeed(seed);
	rng_.Skip(skip);
}

// CUnit::UpdatePosErrorParams: the error an enemy's radar sees the unit with.
// Its direction is drawn anew every fifteenth slow update (and at creation),
// which is one of the steady draws on the synced stream.
void Sim::UpdatePosErrorParams(Unit& u, bool updateError, bool updateDelta) {
	// every frame, magnitude of error increases
	// error-direction is fixed until next delta
	if (updateError) u.posErrorVector += u.posErrorDelta;
	if (!updateDelta) return;

	if ((--u.nextPosErrorUpdate) > 0) return;

	constexpr float errorScale = 1.0f / 256.0f;
	constexpr float errorMults[] = {1.0f, -1.0f};

	Vec3 newPosError = rng_.NextVector();

	newPosError.y *= 0.2f;
	newPosError *= errorMults[u.posErrorVector.Dot(newPosError) < 0.0f];

	u.posErrorDelta = (newPosError - u.posErrorVector) * errorScale;
	u.nextPosErrorUpdate = UNIT_SLOWUPDATE_RATE;
}

// CBuilder::CreateNanoParticle / CFactory::CreateNanoParticle, as far as the
// simulation goes: NanoPieceCache::GetNanoPiece. The particle itself is
// unsynced; which piece it leaves from is drawn from the synced stream once
// the script has named a nano piece, on every frame build power is applied.
void Sim::CreateNanoParticle(Unit& u) {
	constexpr int MAX_QUERYNANOPIECE_CALLS = 30;
	// (lane L) NanoPieceCache::curBuildPowerMask |= 1 << (MASK_BITS - 1), after the
	// shifts of the frames since it was last set (Spring.GetUnitCurrentBuildPower)
	{
		const int shifts = frame_ - u.buildPowerFrame;
		u.buildPowerMask = ((shifts >= 32 || shifts < 0) ? 0u : (u.buildPowerMask >> shifts)) | (1u << (BUILD_POWER_MASK_BITS - 1));
		u.buildPowerFrame = frame_;
	}
	CUnitScript* ownerScript = scripts_.GetScript(u.id);
	// (no script library: no scripts, no nano pieces, no draw)
	if (ownerScript == nullptr) return;

	if (!u.nanoPieces.empty()) {
		const uint32_t cnt = uint32_t(u.nanoPieces.size());
		(void)rng_.NextInt(cnt);
	}

	if (u.lastNanoPieceCnt <= MAX_QUERYNANOPIECE_CALLS) {
		// only do so 30 times and then use the cache
		int modelPiece = -1;
		if (u.builder.arm) {
			// NOT RECOIL: a Lua script the sim cannot run. BAR's Lua builder
			// scripts (ARMCOM_lus.lua) name one piece, always the same.
			modelPiece = 0;
		} else {
			const int scriptPiece = ownerScript->QueryNanoPiece();
			if (ownerScript->PieceExists(scriptPiece)) modelPiece = ownerScript->ScriptToModel(scriptPiece);
		}

		if (modelPiece >= 0) {
			if (std::find(u.nanoPieces.begin(), u.nanoPieces.end(), modelPiece) != u.nanoPieces.end()) {
				// already in cache
				u.lastNanoPieceCnt++;
			} else {
				u.nanoPieces.push_back(modelPiece);
				u.lastNanoPieceCnt = 0;
			}
		} else {
			u.lastNanoPieceCnt++;
		}
	}
}

}  // namespace barsim
