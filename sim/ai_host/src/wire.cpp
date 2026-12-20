// Command Engine, Skirmish AI host (GPL v2 or later).
#include "ai_host/wire.h"

#include <cerrno>
#include <deque>
#include <mutex>
#include <string>
#include <unordered_set>
#ifdef _WIN32
#include <io.h>
#else
#include <unistd.h>
#endif

namespace aih {

namespace {

bool WriteAll(int fd, const uint8_t* p, size_t n) {
	while (n > 0) {
#ifdef _WIN32
		const int k = ::_write(fd, p, static_cast<unsigned>(n));  // bounded by kMaxFrame
#else
		const ssize_t k = ::write(fd, p, n);
#endif
		if (k < 0 && errno == EINTR) continue;
		if (k <= 0) return false;
		p += k;
		n -= size_t(k);
	}
	return true;
}

bool ReadAll(int fd, uint8_t* p, size_t n) {
	while (n > 0) {
#ifdef _WIN32
		const int k = ::_read(fd, p, static_cast<unsigned>(n));
#else
		const ssize_t k = ::read(fd, p, n);
#endif
		if (k < 0 && errno == EINTR) continue;
		if (k <= 0) return false;
		p += k;
		n -= size_t(k);
	}
	return true;
}

}  // namespace

bool WriteFrame(int fd, Kind kind, const Writer& body) {
	if (body.bytes.size() + 1 > kMaxFrame) return false;
	uint8_t head[5];
	const uint32_t n = uint32_t(body.bytes.size() + 1);
	for (int i = 0; i < 4; ++i) head[i] = uint8_t(n >> (8 * i));
	head[4] = uint8_t(kind);
	return WriteAll(fd, head, 5) && WriteAll(fd, body.bytes.data(), body.bytes.size());
}

bool ReadFrame(int fd, Kind& kind, std::vector<uint8_t>& body) {
	uint8_t head[5];
	if (!ReadAll(fd, head, 5)) return false;
	uint32_t n = 0;
	for (int i = 0; i < 4; ++i) n |= uint32_t(head[i]) << (8 * i);
	if (n == 0 || n > kMaxFrame) return false;
	if (head[4] < uint8_t(Kind::Hello) || head[4] > uint8_t(Kind::Log)) return false;
	kind = Kind(head[4]);
	body.resize(n - 1);
	return body.empty() || ReadAll(fd, body.data(), body.size());
}

// The AI keeps a const char* it was given for as long as it likes (a unit
// definition's name, a custom parameter). Each distinct string is kept once,
// for the life of the process; there are as many as the definitions have.
const char* Intern(const std::string& s) {
	static std::mutex mutex;
	static std::unordered_set<std::string> strings;
	std::lock_guard<std::mutex> lock(mutex);
	return strings.insert(s).first->c_str();
}

void Reader::InternInto(const char** out, int max) {
	const uint32_t k = U32();
	if (k > kMaxFrame / 4) { Fail(); return; }
	for (uint32_t i = 0; i < k && ok_; ++i) {
		const std::string s = Str();
		if (out != nullptr && (max < 0 || int64_t(i) < max)) out[i] = Intern(s);
	}
}

}  // namespace aih
