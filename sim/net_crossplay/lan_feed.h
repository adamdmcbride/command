// BAR native simulation: what a watching spectator does with the server's
// messages (cross-play step XP-3). The C++ form of sim/oracle/demo.py's reading
// (decode, by_frame, sync_responses): each message becomes the same action the
// runner's "net" block holds (barsim_run_net.h), sorted to the frame it belongs
// to, and the whole stream is kept as a Recoil demo file (.sdf, uncompressed,
// "not finished": demo.py reads it while it grows). Message layouts follow Recoil
// 2026.06.08 (GPL v2 or later): Net/Protocol/BaseNetProtocol.cpp, NetCommands.cpp,
// System/LoadSave/demofile.h.
#pragma once

#include <cstdint>
#include <cstdio>
#include <deque>
#include <map>
#include <string>
#include <vector>

#include "barsim/json.h"
#include "lan_spectator.h"

namespace barsim::lan_spectator {

// demo.py decode(): one message as the runner's action, or a null Json when the
// simulation does not hear of it. False (and `why`) for a message Recoil would
// drop as malformed (UnpackPacketException).
bool DecodeAction(const uint8_t* data, size_t size, Json& action, std::string& why);

class LiveFeed {
public:
	// every message from the server, in order; false: the stream is not one
	// (said in Problem())
	bool Add(const std::vector<uint8_t>& message, double seconds);

	// the start script (GAMEDATA, inflated by the caller: see SetScript) and the
	// packet itself
	const std::vector<uint8_t>& GameData() const { return gameData_; }
	bool HasGameData() const { return !gameData_.empty(); }
	int PlayerNum() const { return playerNum_; }              // SETPLAYERNUM, -1 before it
	bool HasSeed() const { return hasSeed_; }
	bool HasGameId() const { return hasGameId_; }
	const uint8_t* GameId() const { return gameId_; }
	// STARTPLAYING 0 arrived: the actions before frame 0 are all there
	bool Started() const { return started_; }
	const Json& Before() const { return before_; }
	// frames begun (NEWFRAME and KEYFRAME seen)
	int FramesBegun() const { return framesBegun_; }
	// the actions taking effect before frame `f` is simulated (null Json when none);
	// valid until the next Add
	const Json* FrameActions(int f) const;
	void Forget(int belowFrame);
	// the checksums the server passed on (every 60th frame, any player's)
	std::vector<SyncResponse> TakeEchoes();
	// a QUIT or REJECT_CONNECT from the server: why
	const std::string& Refused() const { return refused_; }
	bool GameOver() const { return gameOver_; }
	const std::string& Problem() const { return problem_; }
	std::map<std::string, uint64_t> dropped;   // malformed messages by kind, as Recoil drops them
	uint64_t messages = 0;

	// the demo file: written from the moment the start script and the game id
	// are known; everything before is kept and written then
	bool OpenDemo(const std::string& path);
	bool DemoReady() const { return demo_ != nullptr; }
	void SetScript(const std::string& script) { script_ = script; }
	void SetProtocolVersion(const std::string& version) { version_ = version; }
	void CloseDemo();

private:
	void WriteDemo();
	std::vector<uint8_t> gameData_;
	int playerNum_ = -1;
	bool hasSeed_ = false, hasGameId_ = false, started_ = false, gameOver_ = false;
	uint8_t gameId_[16] = {0};
	Json before_;
	std::map<int, Json> frames_;
	int framesBegun_ = 0;
	std::vector<SyncResponse> echoes_;
	std::string refused_, problem_, script_;
	std::string version_ = VERSION_TEXT;
	std::string demoPath_;
	std::FILE* demo_ = nullptr;
	std::vector<std::pair<double, std::vector<uint8_t>>> pending_;
};

// zlib's inflate of GAMEDATA's start script without zlib: a raw DEFLATE reader
// (RFC 1950/1951), bounded by `limit`. False for anything that is not a whole
// zlib stream.
bool Inflate(const uint8_t* data, size_t size, size_t limit, std::string& out);
// the start script of a GAMEDATA message (id, u16 size, u16 compressed size, the
// compressed script, two SHA-512 checksums, u32 seed)
bool GameDataScript(const std::vector<uint8_t>& gameData, std::string& script, uint32_t& seed);

}  // namespace barsim::lan_spectator
