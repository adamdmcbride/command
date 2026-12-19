// Command Engine, Skirmish AI host (GPL v2 or later).
//
// barsim_ai_host: the process one native Skirmish AI runs in (README.md). It
// loads the AI's library (libSkirmishAI.dylib/.so/.dll, Recoil's C interface:
// init, release, handleEvent), gives it a callback table whose every entry
// asks the match, and hands it the match's events. It knows nothing of the
// simulation; a crash of the AI ends this process only.
//
//   barsim_ai_host --in FD --out FD
//
// FD: descriptors the match opened (a socket pair; on Windows the numbers of two
// pipe handles); without them stdin and stdout. Exit codes: 0 after Bye, 2 bad arguments, 3 the library did not
// load, 4 the protocol broke, 5 the AI's init failed.
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <atomic>
#include <map>
#include <mutex>
#include <string>
#include <thread>
#include <unordered_map>
#include <vector>

#include <csignal>
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <fcntl.h>
#include <io.h>
#else
#include <dlfcn.h>
#include <execinfo.h>
#include <unistd.h>
#endif

#include "ai_host/wire.h"

#include "ExternalAI/Interface/AISCommands.h"
#include "ExternalAI/Interface/AISEvents.h"
#include "ExternalAI/Interface/SSkirmishAICallback.h"

namespace aih {

namespace {

int g_in = 0;
int g_out = 1;
// answers that are the same for the whole match, by request bytes
std::unordered_map<std::string, std::vector<uint8_t>> g_keep;
std::vector<uint8_t> g_answer;   // the last Answer's body (a Reader looks into it)

[[noreturn]] void Broken(const char* what) {
	std::fprintf(stderr, "[ai host] protocol broken: %s\n", what);
	std::_Exit(4);
}

// The pipe to the match, one user at a time. BARb asks from its worker threads too
// (path and script jobs; CX-PORT-2 found a 3-minute match in the game breaking the
// protocol with two threads on the pipe at once). The main loop holds it except while
// the AI handles an event, which is when the match answers: a worker's question waits
// for that, then goes in turn.
std::mutex g_io;
std::thread::id g_main;
std::atomic<uint64_t> g_foreign{0};   // questions from a thread other than the AI's own

// this thread's last answer (a Reader looks into it)
std::vector<uint8_t>& g_answerOf() {
	static thread_local std::vector<uint8_t> mine;
	return mine;
}

// Sends a frame and waits for the match's Answer. Nothing else may come while
// the AI waits for an answer.
Reader Ask(Kind kind, const Writer& w) {
	const bool foreign = std::this_thread::get_id() != g_main;
	if (foreign) ++g_foreign;
	std::unique_lock<std::mutex> io(g_io);
	if (!WriteFrame(g_out, kind, w)) Broken("write");
	Kind k;
	if (!ReadFrame(g_in, k, g_answer)) Broken(foreign ? "read (a question from another thread)" : "read");
	if (k != Kind::Answer) Broken("expected an answer");
	// (the answer is copied out before another thread may ask)
	std::vector<uint8_t>& mine = g_answerOf();
	mine = g_answer;
	return Reader(mine.data(), mine.size());
}

}  // namespace

Writer BeginCall(int index, int skirmishAIId) {
	Writer w;
	w.I32(index);
	w.I32(skirmishAIId);
	return w;
}

}  // namespace aih

// the generated proxies need BeginCall and Call before they are included
namespace aih {
static const unsigned char* g_keepTable = nullptr;
Reader Call(int index, const Writer& w) {
	if (g_keepTable != nullptr && g_keepTable[index] != 0) {
		static std::mutex keepLock;        // (the AI's threads ask too; an element stays where it is)
		const std::string key(w.bytes.begin(), w.bytes.end());
		{
			std::lock_guard<std::mutex> lock(keepLock);
			auto it = g_keep.find(key);
			if (it != g_keep.end()) return Reader(it->second.data(), it->second.size());
		}
		Ask(Kind::Call, w);
		static thread_local std::vector<uint8_t> asked;
		asked = g_answerOf();
		std::lock_guard<std::mutex> lock(keepLock);
		auto it = g_keep.emplace(key, asked).first;
		return Reader(it->second.data(), it->second.size());
	}
	return Ask(Kind::Call, w);
}
}  // namespace aih

namespace aih_manual {

// Engine_handleCommand: the command struct goes to the match field by field
// (generated/commands.inc); the match answers with the return value and the
// struct's ret_* fields.
static int CALLING_CONV Engine_handleCommand(int skirmishAIId, int toId, int commandId, int commandTopic, void* commandData);
// Engine_executeCommand takes Recoil's engine-internal RawCommand, whose layout
// is not part of the interface; only the old C++ wrapper calls it. Refused.
static int CALLING_CONV Engine_executeCommand(int skirmishAIId, int unitId, int groupId, void* commandData) {
	(void)skirmishAIId; (void)unitId; (void)groupId; (void)commandData;
	std::fprintf(stderr, "[ai host] Engine_executeCommand is not supported (RawCommand); use Engine_handleCommand\n");
	return -1;
}
// File_getContent: the file's bytes come back as one string.
static bool CALLING_CONV File_getContent(int skirmishAIId, const char* fileName, void* buffer, int bufferLen);

}  // namespace aih_manual

#define AIH_HOST_SIDE 1
#include "host_proxy.inc"
#include "events.inc"
#include "commands.inc"

namespace aih_manual {

static int CALLING_CONV Engine_handleCommand(int skirmishAIId, int toId, int commandId, int commandTopic, void* commandData) {
	aih::Writer w;
	w.I32(skirmishAIId);
	w.I32(toId);
	w.I32(commandId);
	w.I32(commandTopic);
	if (!EncodeCommand(commandTopic, commandData, w)) {
		std::fprintf(stderr, "[ai host] unknown command topic %d\n", commandTopic);
		return -1;
	}
	aih::Reader r = aih::Ask(aih::Kind::Command, w);
	const int ret = r.I32();
	ReadCommandAnswer(commandTopic, commandData, r);
	if (!r.Ok()) aih::Broken("command answer");
	return ret;
}

static bool CALLING_CONV File_getContent(int skirmishAIId, const char* fileName, void* buffer, int bufferLen) {
	aih::Writer w = aih::BeginCall(AIH_INDEX_File_getContent, skirmishAIId);
	w.Str(fileName);
	w.I32(bufferLen);
	aih::Reader r = aih::Call(AIH_INDEX_File_getContent, w);
	const bool ok = r.Bool();
	const std::string bytes = r.Str();
	if (!r.Ok()) aih::Broken("file answer");
	if (ok && buffer != nullptr && bufferLen >= 0) std::memcpy(buffer, bytes.data(), std::min(bytes.size(), size_t(bufferLen)));
	return ok;
}

}  // namespace aih_manual

namespace {

using InitFn = int (CALLING_CONV*)(int, const struct SSkirmishAICallback*);
using ReleaseFn = int (CALLING_CONV*)(int);
using HandleEventFn = int (CALLING_CONV*)(int, int, const void*);

int ParseFd(const char* s) {
	char* end = nullptr;
	const long v = std::strtol(s, &end, 10);
	return (end != s && *end == '\0' && v >= 0 && v < 1 << 20) ? int(v) : -1;
}

}  // namespace

#ifdef _WIN32

// the AI's library (a UTF-8 path) and its entry points
static void* OpenLibrary(const std::string& path) {
	const int n = MultiByteToWideChar(CP_UTF8, 0, path.c_str(), -1, nullptr, 0);
	std::wstring wide(size_t(n > 0 ? n : 1), L'\0');
	MultiByteToWideChar(CP_UTF8, 0, path.c_str(), -1, wide.data(), n);
	for (wchar_t& c : wide) if (c == L'/') c = L'\\';
	return reinterpret_cast<void*>(LoadLibraryW(wide.c_str()));
}
static void* Entry(void* lib, const char* name) { return reinterpret_cast<void*>(GetProcAddress(reinterpret_cast<HMODULE>(lib), name)); }
static std::string LibraryError() { return "the library did not load: Windows error " + std::to_string(GetLastError()); }

// A pipe handle of the match's as a descriptor; stdin and stdout as they are, in bytes.
static int OpenEnd(int given, bool ours, int flags) {
	const int fd = ours ? given : _open_osfhandle(intptr_t(given), flags | _O_BINARY);
	if (ours) _setmode(fd, _O_BINARY);
	return fd;
}

// What the AI broke on goes to stderr, with the address in its library (no box on the player's screen).
static LONG WINAPI CrashReport(EXCEPTION_POINTERS* e) {
	HMODULE module = nullptr;
	char name[MAX_PATH] = "?";
	void* at = e->ExceptionRecord->ExceptionAddress;
	if (GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, static_cast<const char*>(at), &module)) GetModuleFileNameA(module, name, MAX_PATH);
	std::fprintf(stderr, "[ai host] the AI crashed: 0x%08lx at %s+0x%llx\n", e->ExceptionRecord->ExceptionCode, name,
		static_cast<unsigned long long>(reinterpret_cast<uintptr_t>(at) - reinterpret_cast<uintptr_t>(module)));
	std::fflush(stderr);
	return EXCEPTION_EXECUTE_HANDLER;
}

static void WatchForCrashes() {
	SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX | SEM_NOOPENFILEERRORBOX);
	SetUnhandledExceptionFilter(CrashReport);
}

#else

static void* OpenLibrary(const std::string& path) { return dlopen(path.c_str(), RTLD_NOW | RTLD_LOCAL); }
static void* Entry(void* lib, const char* name) { return dlsym(lib, name); }
static std::string LibraryError() { return dlerror(); }

// A crash of the AI ends this process; before it does, where it was goes to
// stderr (the match's log), so the AI's own fault can be told from ours.
void CrashReport(int sig) {
	char line[64];
	const int n = std::snprintf(line, sizeof(line), "[ai host] the AI crashed: signal %d\n", sig);
	if (n > 0) (void)!::write(2, line, size_t(n));
	void* frames[64];
	const int depth = backtrace(frames, 64);
	backtrace_symbols_fd(frames, depth, 2);
	std::signal(sig, SIG_DFL);
	std::raise(sig);
}

static void WatchForCrashes() {
	std::signal(SIGSEGV, CrashReport);
	std::signal(SIGBUS, CrashReport);
	std::signal(SIGABRT, CrashReport);
	std::signal(SIGFPE, CrashReport);
}

#endif

int main(int argc, char** argv) {
	WatchForCrashes();
	bool ownIn = true, ownOut = true;
	for (int i = 1; i < argc; ++i) {
		if (std::strcmp(argv[i], "--in") == 0 && i + 1 < argc) { aih::g_in = ParseFd(argv[++i]); ownIn = false; }
		else if (std::strcmp(argv[i], "--out") == 0 && i + 1 < argc) { aih::g_out = ParseFd(argv[++i]); ownOut = false; }
		else { std::fprintf(stderr, "usage: barsim_ai_host [--in FD] [--out FD]\n"); return 2; }
		if (aih::g_in < 0 || aih::g_out < 0) { std::fprintf(stderr, "bad descriptor\n"); return 2; }
	}
#ifdef _WIN32
	aih::g_in = OpenEnd(aih::g_in, ownIn, _O_RDONLY);
	aih::g_out = OpenEnd(aih::g_out, ownOut, _O_WRONLY);
	if (aih::g_in < 0 || aih::g_out < 0) { std::fprintf(stderr, "bad handle\n"); return 2; }
#else
	(void)ownIn; (void)ownOut;
#endif
	aih::g_keepTable = kCallbackKeep;

	// Hello
	aih::Kind kind;
	std::vector<uint8_t> body;
	if (!aih::ReadFrame(aih::g_in, kind, body) || kind != aih::Kind::Hello) aih::Broken("hello");
	aih::Reader hello(body.data(), body.size());
	const uint32_t version = hello.U32();
	const int skirmishAIId = hello.I32();
	const int team = hello.I32();
	const std::string library = hello.Str();
	if (!hello.Ok() || version != aih::kProtocolVersion) aih::Broken("hello fields");
	(void)team;

	void* lib = OpenLibrary(library);
	if (lib == nullptr) { std::fprintf(stderr, "[ai host] %s: %s\n", library.c_str(), LibraryError().c_str()); return 3; }
	const auto init = reinterpret_cast<InitFn>(Entry(lib, "init"));
	const auto release = reinterpret_cast<ReleaseFn>(Entry(lib, "release"));
	const auto handleEvent = reinterpret_cast<HandleEventFn>(Entry(lib, "handleEvent"));
	if (handleEvent == nullptr) { std::fprintf(stderr, "[ai host] %s has no handleEvent\n", library.c_str()); return 3; }

	static SSkirmishAICallback callback;
	std::memset(&callback, 0, sizeof(callback));
	FillCallbackTable(callback);

	// CSkirmishAILibrary::Init: init (optional in the interface), then EVENT_INIT
	aih::g_main = std::this_thread::get_id();
	if (init != nullptr && init(skirmishAIId, &callback) != 0) { std::fprintf(stderr, "[ai host] init failed\n"); return 5; }
	std::unique_lock<std::mutex> io(aih::g_io);
	{
		aih::Writer ack;
		ack.I32(0);
		if (!aih::WriteFrame(aih::g_out, aih::Kind::Done, ack)) aih::Broken("hello done");
	}

	for (;;) {
		if (!aih::ReadFrame(aih::g_in, kind, body)) aih::Broken("read");
		if (kind == aih::Kind::Event) {
			aih::Reader r(body.data(), body.size());
			int result = 0;
			io.unlock();                   // (the match answers now: the AI's workers may ask too)
			const bool delivered = DecodeAndDeliver(r, skirmishAIId, &callback, handleEvent, result);
			io.lock();
			if (!delivered || !r.AtEnd()) aih::Broken("event");
			aih::Writer done;
			done.I32(result);
			if (!aih::WriteFrame(aih::g_out, aih::Kind::Done, done)) aih::Broken("write");
		} else if (kind == aih::Kind::Bye) {
			aih::Reader r(body.data(), body.size());
			const int reason = r.I32();
			// EVENT_RELEASE came as an Event before Bye; then the library's release
			(void)reason;
			io.unlock();
			const int result = (release != nullptr) ? release(skirmishAIId) : 0;
			io.lock();
			if (aih::g_foreign > 0) std::fprintf(stderr, "[ai host] %llu questions came from the AI's other threads\n", static_cast<unsigned long long>(aih::g_foreign.load()));
			aih::Writer done;
			done.I32(result);
			aih::WriteFrame(aih::g_out, aih::Kind::Done, done);
			return 0;
		} else {
			aih::Broken("unexpected frame");
		}
	}
}
