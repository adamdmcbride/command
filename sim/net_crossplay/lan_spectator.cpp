// BAR native simulation: LAN spectator sketch (lan_spectator.h). GPL v2 or later.
#include "lan_spectator.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <limits>

namespace barsim::lan_spectator {
namespace {

bool ParseIPv4(const std::string& s, uint8_t out[4]) {
	int part = 0, value = -1;
	for (size_t i = 0; i <= s.size(); ++i) {
		const char c = (i < s.size()) ? s[i] : '.';
		if (c >= '0' && c <= '9') {
			value = (value < 0) ? (c - '0') : value * 10 + (c - '0');
			if (value > 255) return false;
		} else if (c == '.') {
			if (value < 0 || part > 3) return false;
			out[part++] = uint8_t(value);
			value = -1;
		} else {
			return false;
		}
	}
	return part == 4;
}

}  // namespace

bool IsPrivateLanAddress(const std::string& host) {
	uint8_t a[4];
	if (ParseIPv4(host, a)) {
		return a[0] == 127 || a[0] == 10 || (a[0] == 172 && (a[1] & 0xf0) == 16) || (a[0] == 192 && a[1] == 168) ||
		       (a[0] == 169 && a[1] == 254);
	}
	// IPv6 literals: only the forms below, lower or upper case
	std::string h;
	for (char c : host) h += char((c >= 'A' && c <= 'Z') ? c - 'A' + 'a' : c);
	if (h.find_first_not_of("0123456789abcdef:") != std::string::npos || h.find(':') == std::string::npos) return false;
	if (h == "::1") return true;
	const auto first = h.substr(0, h.find(':'));
	if (first.empty() || first.size() > 4) return false;
	const unsigned word = unsigned(std::stoul(first, nullptr, 16));
	return (word & 0xfe00u) == 0xfc00u || (word & 0xffc0u) == 0xfe80u;
}

std::vector<uint8_t> AttemptConnect(const ConnectRequest& r) {
	const std::string texts[4] = {r.name, r.password, r.currentProtocol ? PLAYER_VERSION : VERSION_TEXT, r.platform};
	size_t size = 1 + 2 + 2 + 2;
	for (const std::string& t : texts) {
		if (t.find('\0') != std::string::npos) return {};
		size += t.size() + 1;
	}
	if (size > 0xffff) return {};
	std::vector<uint8_t> p;
	p.reserve(size);
	p.push_back(NETMSG_ATTEMPTCONNECT);
	p.push_back(uint8_t(size & 0xff));
	p.push_back(uint8_t(size >> 8));
	p.push_back(uint8_t(NETWORK_VERSION & 0xff));
	p.push_back(uint8_t(NETWORK_VERSION >> 8));
	for (const std::string& t : texts) {
		p.insert(p.end(), t.begin(), t.end());
		p.push_back(0);
	}
	p.push_back(r.reconnect ? 1 : 0);
	p.push_back(r.netloss);
	return p;
}

namespace {
void AppendLE(std::vector<uint8_t>& out, uint32_t value, unsigned bytes) {
	for (unsigned i = 0; i < bytes; ++i) out.push_back(uint8_t(value >> (8 * i)));
}
}

std::vector<uint8_t> PlayerSelect(uint8_t player, const std::vector<int>& ids) {
	if (ids.empty() || ids.size() > (65535 - 4) / 2) return {};
	std::vector<uint8_t> out{NETMSG_SELECT};
	AppendLE(out, uint32_t(4 + 2 * ids.size()), 2);
	out.push_back(player);
	for (int id : ids) {
		if (id < 0 || id > std::numeric_limits<int16_t>::max()) return {};
		AppendLE(out, uint32_t(id), 2);
	}
	return out;
}

std::vector<uint8_t> PlayerCommand(uint8_t player, int id, uint8_t options, const std::vector<float>& params) {
	constexpr uint32_t header = 17;
	if (params.size() > (65535 - header) / sizeof(float)) return {};
	std::vector<uint8_t> out{NETMSG_COMMAND};
	AppendLE(out, header + uint32_t(params.size() * sizeof(float)), 2);
	out.push_back(player);
	AppendLE(out, uint32_t(id), 4);
	AppendLE(out, uint32_t(std::numeric_limits<int32_t>::max()), 4); // the engine's normal command timeout
	out.push_back(options);
	AppendLE(out, uint32_t(params.size()), 4);
	for (float value : params) {
		if (!std::isfinite(value)) return {};
		uint32_t bits;
		std::memcpy(&bits, &value, sizeof(bits));
		AppendLE(out, bits, sizeof(bits));
	}
	return out;
}

bool ParseSyncResponse(const uint8_t* d, size_t size, SyncResponse& out) {
	if (d == nullptr || size != 10 || d[0] != NETMSG_SYNCRESPONSE) return false;
	out.player = d[1];
	uint32_t frame = 0, checksum = 0;
	for (int i = 3; i >= 0; --i) frame = (frame << 8) | d[2 + i];
	for (int i = 3; i >= 0; --i) checksum = (checksum << 8) | d[6 + i];
	out.frame = int32_t(frame);
	out.checksum = checksum;
	return out.frame >= 0;
}

std::vector<uint8_t> EncodeSyncResponse(const SyncResponse& r) {
	std::vector<uint8_t> p{NETMSG_SYNCRESPONSE, r.player};
	for (int i = 0; i < 4; ++i) p.push_back(uint8_t(uint32_t(r.frame) >> (8 * i)));
	for (int i = 0; i < 4; ++i) p.push_back(uint8_t(r.checksum >> (8 * i)));
	return p;
}

void Spectator::Echoed(const SyncResponse& r) {
	if (status_ != Status::Watching || r.frame % SYNC_ECHO_FRAMES != 0) return;
	held_.push_back({r.frame, r.checksum});
	Resolve(r.frame);
}

Spectator::Status Spectator::FrameDone(int frame, uint32_t ourChecksum) {
	if (status_ != Status::Watching || frame % SYNC_ECHO_FRAMES != 0) return status_;
	ours_.push_back({frame, ourChecksum});
	Resolve(frame);
	return status_;
}

// (a sketch's rule: ours must equal every answer the server echoed for that
// frame; a dedicated server itself goes by the most frequent one, and a
// spectator is told of its own desync privately)
void Spectator::Resolve(int frame) {
	const auto mine = std::find_if(ours_.begin(), ours_.end(), [frame](const Held& h) { return h.frame == frame; });
	if (mine == ours_.end()) return;
	for (const Held& h : held_) {
		if (h.frame != frame) continue;
		++compared_;
		if (h.checksum != mine->checksum && status_ == Status::Watching) {
			status_ = Status::Desynced;
			desyncFrame_ = frame;
		}
	}
	held_.erase(std::remove_if(held_.begin(), held_.end(), [frame](const Held& h) { return h.frame == frame; }), held_.end());
	// (ours are kept a while: answers of other players come later)
	while (!ours_.empty() && ours_.front().frame < frame - 8 * SYNC_ECHO_FRAMES) ours_.erase(ours_.begin());
}

}  // namespace barsim::lan_spectator
