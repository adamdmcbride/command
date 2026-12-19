// Command Engine, Skirmish AI host (GPL v2 or later).
//
// What the AI host process and the match say to each other (README.md,
// "Protocol"). One message is a frame: u32 length, u8 kind, then the body.
// Numbers are little-endian; a float goes as its bits; a string as u32
// length and bytes (no terminator; a null pointer as length 0xffffffff).
//
//   match -> host   Hello     u32 version, i32 skirmishAIId, i32 team, then
//                             the library path and the AI's info and option
//                             values (count, key, value ...)
//                   Event     one event (generated/events.inc), the AI
//                             handles it at once
//                   Answer    the answer to the host's last Call
//                   Bye       release the AI (i32 reason) and stop
//   host -> match   Call      i32 index of the callback entry, i32 id, its
//                             arguments (generated/host_proxy.inc)
//                   Done      i32 the AI's return value for the last Event
//                   Command   Engine_handleCommand: i32 toId, i32 commandId,
//                             i32 topic, the command's fields (commands.h);
//                             answered with an Answer
//                   Log       a line the AI logged (the host's own log too)
//
// The match never reads anything from the host it did not ask for: while an
// Event is with the AI, the match answers Calls and Commands and waits for
// Done. Everything is checked: a frame over the limit, an unknown kind or an
// argument that does not read ends the host, never the match.
#pragma once

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

namespace aih {

constexpr uint32_t kProtocolVersion = 1;
constexpr uint32_t kMaxFrame = 64u << 20;     // a whole height map is 16 MB at most
constexpr uint32_t kNullString = 0xffffffffu;

enum class Kind : uint8_t { Hello = 1, Event = 2, Answer = 3, Bye = 4, Call = 5, Done = 6, Command = 7, Log = 8 };

class Writer {
public:
	std::vector<uint8_t> bytes;

	void U8(uint8_t v) { bytes.push_back(v); }
	void U32(uint32_t v) { for (int i = 0; i < 4; ++i) bytes.push_back(uint8_t(v >> (8 * i))); }
	void I32(int32_t v) { U32(uint32_t(v)); }
	void I16(int16_t v) { I32(v); }
	void Char(char v) { I32(v); }
	void Bool(bool v) { U8(v ? 1 : 0); }
	void F32(float v) { uint32_t u; std::memcpy(&u, &v, 4); U32(u); }
	// a null array goes as zeros: Recoil reads such a position as (0, 0, 0)
	void F32s(const float* v, int n) { for (int i = 0; i < n; ++i) F32(v != nullptr ? v[i] : 0.0f); }
	void Str(const char* s) {
		if (s == nullptr) { U32(kNullString); return; }
		const size_t n = std::strlen(s);
		U32(uint32_t(n));
		bytes.insert(bytes.end(), s, s + n);
	}
	void Str(const std::string& s) { U32(uint32_t(s.size())); bytes.insert(bytes.end(), s.begin(), s.end()); }
	void Raw(const void* p, size_t n) { const uint8_t* b = static_cast<const uint8_t*>(p); bytes.insert(bytes.end(), b, b + n); }
};

class Reader {
public:
	Reader() = default;
	Reader(const uint8_t* data, size_t size) : p_(data), end_(data + size) {}

	bool Ok() const { return ok_; }
	bool AtEnd() const { return p_ == end_; }
	void Fail() { ok_ = false; p_ = end_; }

	uint8_t U8() { if (!Need(1)) return 0; return *p_++; }
	uint32_t U32() {
		if (!Need(4)) return 0;
		uint32_t v = 0;
		for (int i = 0; i < 4; ++i) v |= uint32_t(p_[i]) << (8 * i);
		p_ += 4;
		return v;
	}
	int32_t I32() { return int32_t(U32()); }
	int16_t I16() { return int16_t(I32()); }
	char Char() { return char(I32()); }
	bool Bool() { const uint8_t v = U8(); if (v > 1) Fail(); return v == 1; }
	float F32() { const uint32_t u = U32(); float v; std::memcpy(&v, &u, 4); return v; }
	void F32sInto(float* out, int n) { for (int i = 0; i < n; ++i) out[i] = F32(); }
	// a null string reads as "" (isNull tells which it was)
	std::string Str(bool* isNull = nullptr) {
		const uint32_t n = U32();
		if (isNull != nullptr) *isNull = (n == kNullString);
		if (n == kNullString || !ok_) return std::string();
		if (!Need(n)) return std::string();
		std::string s(reinterpret_cast<const char*>(p_), n);
		p_ += n;
		return s;
	}
	bool RawInto(void* out, size_t n) { if (!Need(n)) return false; std::memcpy(out, p_, n); p_ += n; return true; }

	// An array the other side wrote with OutBuffer::Send: u32 count k, then k
	// elements. The first min(k, max) go to `out` (when it is not null); the
	// rest of `out` is left as it was, as Recoil leaves it. max < 0: no bound.
	template <typename T> void Into(T* out, int max) {
		const uint32_t k = U32();
		if (k > kMaxFrame / sizeof(T)) { Fail(); return; }
		for (uint32_t i = 0; i < k && ok_; ++i) {
			const T v = Elem<T>();
			if (out != nullptr && (max < 0 || int64_t(i) < max)) out[i] = v;
		}
	}
	// A char buffer: the string, cut to fit with its terminator.
	void StrInto(char* out, int max) {
		const std::string s = Str();
		if (out == nullptr || max <= 0) return;
		const size_t n = std::min(s.size(), size_t(max - 1));
		std::memcpy(out, s.data(), n);
		out[n] = '\0';
	}
	// const char* arrays: the strings are kept for the host's life (Intern).
	void InternInto(const char** out, int max);

private:
	bool Need(size_t n) { if (!ok_ || size_t(end_ - p_) < n) { Fail(); return false; } return true; }
	template <typename T> T Elem();

	const uint8_t* p_ = nullptr;
	const uint8_t* end_ = nullptr;
	bool ok_ = true;
};

template <> inline int Reader::Elem<int>() { return I32(); }
template <> inline float Reader::Elem<float>() { return F32(); }
template <> inline short Reader::Elem<short>() { return I16(); }
template <> inline unsigned char Reader::Elem<unsigned char>() { return uint8_t(I32()); }
template <> inline bool Reader::Elem<bool>() { return Bool(); }

// The match side's buffer for an array the AI asked to have filled. Recoil
// writes only part of an array, sometimes; what it did not write the AI keeps.
// So the buffer starts filled with a mark and Send sends up to the last
// element that is not the mark any more. (An element written with the mark's
// own value at the very end is not sent: the mark is chosen so that no real
// answer is it: 0x7fa5a5a5 is a NaN, -1515870811 no id, no count.)
template <typename T> class OutBuffer {
public:
	explicit OutBuffer(int n) { Resize(n); }
	void Resize(int n) { data_.assign(size_t(std::max(0, n)), Mark()); }
	T* Data() { return data_.empty() ? nullptr : data_.data(); }
	void Send(Writer& w) const {
		size_t k = data_.size();
		while (k > 0 && IsMark(data_[k - 1])) --k;
		w.U32(uint32_t(k));
		for (size_t i = 0; i < k; ++i) Put(w, data_[i]);
	}

private:
	static T Mark();
	static bool IsMark(const T& v);
	static void Put(Writer& w, const T& v);
	std::vector<T> data_;
};

template <> inline int OutBuffer<int>::Mark() { return int(0xa5a5a5a5u); }
template <> inline bool OutBuffer<int>::IsMark(const int& v) { return v == int(0xa5a5a5a5u); }
template <> inline void OutBuffer<int>::Put(Writer& w, const int& v) { w.I32(v); }
template <> inline float OutBuffer<float>::Mark() { const uint32_t u = 0x7fa5a5a5u; float f; std::memcpy(&f, &u, 4); return f; }
template <> inline bool OutBuffer<float>::IsMark(const float& v) { uint32_t u; std::memcpy(&u, &v, 4); return u == 0x7fa5a5a5u; }
template <> inline void OutBuffer<float>::Put(Writer& w, const float& v) { w.F32(v); }
template <> inline short OutBuffer<short>::Mark() { return short(0xa5a5); }
template <> inline bool OutBuffer<short>::IsMark(const short& v) { return v == short(0xa5a5); }
template <> inline void OutBuffer<short>::Put(Writer& w, const short& v) { w.I16(v); }
template <> inline unsigned char OutBuffer<unsigned char>::Mark() { return 0xa5; }
template <> inline bool OutBuffer<unsigned char>::IsMark(const unsigned char& v) { return v == 0xa5; }
template <> inline void OutBuffer<unsigned char>::Put(Writer& w, const unsigned char& v) { w.I32(v); }
// const char* arrays: a pointer left null was not written
template <> inline const char* OutBuffer<const char*>::Mark() { return nullptr; }
template <> inline bool OutBuffer<const char*>::IsMark(const char* const& v) { return v == nullptr; }
template <> inline void OutBuffer<const char*>::Put(Writer& w, const char* const& v) { w.Str(v); }

// A char buffer the AI gave for a string: one string goes back.
template <> class OutBuffer<char> {
public:
	explicit OutBuffer(int n) : data_(size_t(std::max(0, n)) + 1, '\0') {}
	char* Data() { return data_.size() > 1 ? data_.data() : nullptr; }
	void Send(Writer& w) const { w.Str(data_.data()); }

private:
	std::vector<char> data_;
};

// Calls the match answered with a stub, by entry: what a run must implement next.
class StubCounter {
public:
	explicit StubCounter(int entries) : counts_(size_t(entries), 0) {}
	void Count(int index, int /*skirmishAIId*/) { if (index >= 0 && size_t(index) < counts_.size()) ++counts_[size_t(index)]; }
	const std::vector<uint64_t>& Counts() const { return counts_; }

private:
	std::vector<uint64_t> counts_;
};

// A string kept for the life of the process (the AI may keep the pointer).
const char* Intern(const std::string& s);

// Frames over a pair of file descriptors (pipes or a socket pair).
bool WriteFrame(int fd, Kind kind, const Writer& body);
// False at the end of the stream, on a read error or a frame over kMaxFrame.
bool ReadFrame(int fd, Kind& kind, std::vector<uint8_t>& body);

}  // namespace aih
