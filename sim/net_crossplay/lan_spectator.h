// BAR native simulation: a LAN spectator of a match hosted by a stock Recoil
// dedicated server (cross-play step XP-3), off by default (BARSIM_CROSSPLAY_LAN):
// the address rule, the messages a spectator sends and the comparison of
// answers. The connection is lan_client.h, the UDP layer lan_wire.h, the reading
// of the server's messages lan_feed.h; rules in sim/net_crossplay/README.md.
//
// Message layouts follow Recoil 2026.06.08 (GPL v2 or later):
// Net/Protocol/BaseNetProtocol.cpp, System/Net/RawPacket.cpp.
#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace barsim::lan_spectator {

// NETMSG_* ids (Net/Protocol/NetMessageTypes.h; sim/oracle/demo.py has the names)
enum : uint8_t {
	NETMSG_KEYFRAME = 1,
	NETMSG_NEWFRAME = 2,
	NETMSG_QUIT = 3,
	NETMSG_STARTPLAYING = 4,
	NETMSG_SETPLAYERNUM = 5,
	NETMSG_PLAYERNAME = 6,
	NETMSG_CHAT = 7,
	NETMSG_RANDSEED = 8,
	NETMSG_GAMEID = 9,
	NETMSG_PATH_CHECKSUM = 10,
	NETMSG_COMMAND = 11,
	NETMSG_SELECT = 12,
	NETMSG_PAUSE = 13,
	NETMSG_AICOMMAND = 14,
	NETMSG_AICOMMANDS = 15,
	NETMSG_AISHARE = 16,
	NETMSG_USER_SPEED = 19,
	NETMSG_INTERNAL_SPEED = 20,
	NETMSG_CPU_USAGE = 21,
	NETMSG_DIRECT_CONTROL = 22,
	NETMSG_DC_UPDATE = 23,
	NETMSG_SHARE = 26,
	NETMSG_SETSHARE = 27,
	NETMSG_PLAYERSTAT = 29,
	NETMSG_GAMEOVER = 30,
	NETMSG_MAPDRAW = 32,
	NETMSG_SYNCRESPONSE = 33,
	NETMSG_SYSTEMMSG = 35,
	NETMSG_STARTPOS = 36,
	NETMSG_PLAYERINFO = 38,
	NETMSG_PLAYERLEFT = 39,
	NETMSG_LOGMSG = 49,
	NETMSG_LUAMSG = 50,
	NETMSG_TEAM = 51,
	NETMSG_GAMEDATA = 52,
	NETMSG_ALLIANCE = 53,
	NETMSG_CCOMMAND = 54,
	NETMSG_TEAMSTAT = 60,
	NETMSG_CLIENTDATA = 61,
	NETMSG_ATTEMPTCONNECT = 65,
	NETMSG_REJECT_CONNECT = 66,
	NETMSG_AI_CREATED = 70,
	NETMSG_AI_STATE_CHANGED = 71,
	NETMSG_REQUEST_TEAMSTAT = 72,
	NETMSG_CREATE_NEWPLAYER = 75,
	NETMSG_AICOMMAND_TRACKED = 76,
	NETMSG_GAME_FRAME_PROGRESS = 77,
	NETMSG_PING = 78,
};

// BaseNetProtocol.h: atoi of the major version
constexpr uint16_t NETWORK_VERSION = 2026;
// SpringVersion::GetSync(): compared character by character with the first client's
constexpr const char* VERSION_TEXT = "2026.06.08";
constexpr const char* PLAYER_VERSION = "2026.09.03";
// ClientSetup.cpp, HostPortDefault
constexpr uint16_t DEFAULT_PORT = 8452;
// syncResponseEchoInterval: the server passes on the answers of these frames
constexpr int SYNC_ECHO_FRAMES = 60;

// Only a numeric loopback or private address (127/8, 10/8, 172.16/12,
// 192.168/16, 169.254/16, ::1, fc00::/7, fe80::/10). Names are refused, so a
// resolver can never send us anywhere else. Rule 1 of the cross-play plan:
// private LAN, stock dedicated server on our own machine, no internet.
bool IsPrivateLanAddress(const std::string& numericHost);

struct ConnectRequest {
	std::string name;
	std::string password;
	// says who we are openly (rule 3)
	std::string platform = "Command Engine native, compatible 2026.06.08";
	bool reconnect = false;
	uint8_t netloss = 0;
	bool currentProtocol = false;
};
// CBaseNetProtocol::SendAttemptConnect: id, u16 packet size, u16 network
// version, four NUL-terminated texts (name, password, version, platform),
// u8 reconnect, u8 netloss. Empty when a text holds a NUL or the packet would
// not fit its u16 size.
std::vector<uint8_t> AttemptConnect(const ConnectRequest& request);

// A normal player order consists of SELECT followed by COMMAND. The stock
// server broadcasts both before a local simulation applies the order.
std::vector<uint8_t> PlayerSelect(uint8_t player, const std::vector<int>& unitIds);
std::vector<uint8_t> PlayerCommand(uint8_t player, int id, uint8_t options, const std::vector<float>& params);

struct SyncResponse {
	uint8_t player = 0;
	int32_t frame = 0;
	uint32_t checksum = 0;
};
// NETMSG_SYNCRESPONSE: id, u8 player, i32 frame, u32 checksum (10 bytes)
bool ParseSyncResponse(const uint8_t* data, size_t size, SyncResponse& out);
std::vector<uint8_t> EncodeSyncResponse(const SyncResponse& response);

// What a watching peer decides each frame, without a socket: an answer the
// server echoes and our own for the same frame are compared as soon as both are
// there. Ours is the checksum our exact profile computed (sync_writes.h; never
// a value not computed from our own state). The first difference stops it for
// good (rule 5: say so, do not carry on silently).
class Spectator {
public:
	enum class Status { Watching, Desynced };
	// an answer the server echoed (any player's: on a dedicated server the most
	// frequent one decides, so several are kept per frame)
	void Echoed(const SyncResponse& response);
	// our checksum after our simulation finished `frame` (only the frames the
	// server echoes are kept)
	Status FrameDone(int frame, uint32_t ourChecksum);
	Status State() const { return status_; }
	int FirstDesyncFrame() const { return desyncFrame_; }
	// answers compared with ours so far
	uint64_t AnswersCompared() const { return compared_; }

private:
	struct Held { int frame; uint32_t checksum; };
	void Resolve(int frame);
	std::vector<Held> held_, ours_;
	Status status_ = Status::Watching;
	int desyncFrame_ = -1;
	uint64_t compared_ = 0;
};

}  // namespace barsim::lan_spectator
