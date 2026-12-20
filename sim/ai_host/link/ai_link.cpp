// Command Engine, Skirmish AI host (GPL v2 or later).
#include "ai_host/ai_link.h"

#include <cerrno>
#include <csignal>
#include <cstdio>
#include <cstring>
#include <string>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <fcntl.h>
#include <io.h>
#else
#include <spawn.h>
#include <sys/socket.h>
#include <sys/wait.h>
#include <unistd.h>
#endif

#include "barsim/json.h"
#include "barsim/sim.h"

#include "ExternalAI/Interface/AISCommands.h"
#include "ExternalAI/Interface/AISEvents.h"
#include "ExternalAI/Interface/SSkirmishAICallback.h"

#ifndef _WIN32
extern char** environ;
#endif

namespace aih_link {
// commands_impl.cpp: SSkirmishAICallbackImpl's Engine_handleCommand
int HandleCommand(aih::AiLink& link, int toId, int commandId, int topic, void* data);
// callbacks_impl.cpp: File_getContent (its void* buffer goes as a string)
bool ReadGameFile(aih::AiLink& link, const std::string& name, std::string& bytes);
}  // namespace aih_link

#define AIH_LINK_SIDE 1
#include "link_dispatch.inc"
#include "commands.inc"

// the name of a callback entry, for reports (tests/ai_probe.cpp)
const char* AihEntryName(int index) {
	return (index >= 0 && index < AIH_CALLBACK_COUNT) ? aih_names::kNames[index] : "?";
}

// what the entries read for one link (defs_impl.cpp, callbacks_impl.cpp)
namespace aih { class AiLink; }
namespace aih_defs { void ForgetLink(const aih::AiLink* link); }
namespace aih_link { void ForgetLink(const aih::AiLink* link); }

namespace aih {

namespace {
thread_local AiLink* g_current = nullptr;

struct CurrentScope {
	AiLink* previous;
	explicit CurrentScope(AiLink* link) : previous(g_current) { g_current = link; }
	~CurrentScope() { g_current = previous; }
};

}  // namespace

AiLink* AiLink::Current() { return g_current; }

AiLink::AiLink(barsim::Sim& sim, AiLinkConfig config)
	: sim_(sim), config_(std::move(config)), stubs_(AIH_CALLBACK_COUNT), calls_(AIH_CALLBACK_COUNT, 0) {}

AiLink::~AiLink() {
	if (Running()) Stop(/* RELEASE_GAME_END in spirit: the match is going */ 0);
	aih_defs::ForgetLink(this);
	aih_link::ForgetLink(this);
#ifdef _WIN32
	const auto close_fd = ::_close;
#else
	const auto close_fd = ::close;
#endif
	if (toHost_ >= 0) close_fd(toHost_);
	if (fromHost_ >= 0 && fromHost_ != toHost_) close_fd(fromHost_);
}

int AiLink::AllyTeam() const { return sim_.AllyTeamOf(config_.team); }

bool AiLink::Fail(const std::string& why) {
	std::string what = why;
	dead_ = true;
	if (pid_ > 0) Ended(100, &what, true);   // only the process this link started; how it ended, when it did
	if (error_.empty()) error_ = what;
	std::fprintf(stderr, "[ai link] team %d: %s; the team plays on without its AI\n", config_.team, what.c_str());
	return false;
}

#ifdef _WIN32

namespace {
std::wstring Wide(const std::string& s) {
	const int n = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), int(s.size()), nullptr, 0);
	std::wstring w(size_t(n), L'\0');
	if (n > 0) MultiByteToWideChar(CP_UTF8, 0, s.c_str(), int(s.size()), w.data(), n);
	return w;
}
}  // namespace

bool AiLink::Ended(int waitMs, std::string* how, bool kill) {
	HANDLE process = static_cast<HANDLE>(process_);
	if (process != nullptr) {
		const bool done = WaitForSingleObject(process, waitMs < 0 ? INFINITE : DWORD(waitMs)) == WAIT_OBJECT_0;
		DWORD code = 0;
		if (done && how != nullptr && GetExitCodeProcess(process, &code)) {
			char text[64];
			std::snprintf(text, sizeof(text), code > 0xffff ? " (the host died of 0x%08lx)" : " (the host exited with %lu)", code);
			*how += text;
		}
		if (!done && kill) { TerminateProcess(process, 9); WaitForSingleObject(process, 5000); }
		CloseHandle(process);
	}
	process_ = nullptr;
	pid_ = -1;
	return true;
}

bool AiLink::Start() {
	// Two pipes. The host inherits its two ends and stderr, nothing else of ours, and is
	// told the ends' numbers (its stdout is our stderr: an AI that prints must not reach
	// the protocol). No window of its own.
	SECURITY_ATTRIBUTES inherit{sizeof(inherit), nullptr, TRUE};
	HANDLE toRead = nullptr, toWrite = nullptr, fromRead = nullptr, fromWrite = nullptr;
	if (!CreatePipe(&toRead, &toWrite, &inherit, 1 << 18)) return Fail("pipe: Windows error " + std::to_string(GetLastError()));
	if (!CreatePipe(&fromRead, &fromWrite, &inherit, 1 << 18)) {
		CloseHandle(toRead); CloseHandle(toWrite);
		return Fail("pipe: Windows error " + std::to_string(GetLastError()));
	}
	SetHandleInformation(toWrite, HANDLE_FLAG_INHERIT, 0);
	SetHandleInformation(fromRead, HANDLE_FLAG_INHERIT, 0);
	HANDLE err = nullptr;        // (a copy that may be inherited; a game with no console has none)
	const HANDLE stdErr = GetStdHandle(STD_ERROR_HANDLE);
	if (stdErr != nullptr && stdErr != INVALID_HANDLE_VALUE) {
		if (!DuplicateHandle(GetCurrentProcess(), stdErr, GetCurrentProcess(), &err, 0, TRUE, DUPLICATE_SAME_ACCESS)) err = nullptr;
	}
	if (err == nullptr) {
		err = CreateFileW(L"NUL", GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, &inherit, OPEN_EXISTING, 0, nullptr);
		if (err == INVALID_HANDLE_VALUE) err = nullptr;
	}
	HANDLE handles[3] = {toRead, fromWrite, err};
	SIZE_T size = 0;
	InitializeProcThreadAttributeList(nullptr, 1, 0, &size);
	std::vector<uint8_t> room(size);
	STARTUPINFOEXW start{};
	start.StartupInfo.cb = sizeof(start);
	start.lpAttributeList = reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(room.data());
	bool ok = InitializeProcThreadAttributeList(start.lpAttributeList, 1, 0, &size) != 0;
	if (ok) {
		ok = UpdateProcThreadAttribute(start.lpAttributeList, 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST, handles, (err != nullptr ? 3 : 2) * sizeof(HANDLE), nullptr, nullptr) != 0;
		start.StartupInfo.dwFlags = STARTF_USESTDHANDLES;
		start.StartupInfo.hStdOutput = err;
		start.StartupInfo.hStdError = err;
		std::wstring exe = Wide(config_.hostExecutable);
		for (wchar_t& c : exe) if (c == L'/') c = L'\\';
		std::wstring line = L"\"" + exe + L"\" --in " + std::to_wstring(reinterpret_cast<uintptr_t>(toRead)) + L" --out " + std::to_wstring(reinterpret_cast<uintptr_t>(fromWrite));
		PROCESS_INFORMATION made{};
		if (ok) ok = CreateProcessW(exe.c_str(), line.data(), nullptr, nullptr, TRUE, EXTENDED_STARTUPINFO_PRESENT | CREATE_NO_WINDOW, nullptr, nullptr, &start.StartupInfo, &made) != 0;
		if (ok) {
			CloseHandle(made.hThread);
			process_ = made.hProcess;
			pid_ = int(made.dwProcessId);
		}
	}
	const DWORD why = GetLastError();
	if (size != 0) DeleteProcThreadAttributeList(start.lpAttributeList);
	CloseHandle(toRead);
	CloseHandle(fromWrite);
	if (err != nullptr) CloseHandle(err);
	if (!ok) {
		CloseHandle(toWrite); CloseHandle(fromRead);
		return Fail("cannot start " + config_.hostExecutable + ": Windows error " + std::to_string(why));
	}
	toHost_ = _open_osfhandle(reinterpret_cast<intptr_t>(toWrite), _O_WRONLY | _O_BINARY);
	fromHost_ = _open_osfhandle(reinterpret_cast<intptr_t>(fromRead), _O_RDONLY | _O_BINARY);
	return Greet();
}

#else

bool AiLink::Ended(int waitMs, std::string* how, bool kill) {
	int status = 0;
	pid_t done = 0;
	if (waitMs < 0) {
		done = ::waitpid(pid_, &status, 0);
	} else {
		for (int i = 0; i < waitMs / 2 && done == 0; ++i) {
			done = ::waitpid(pid_, &status, WNOHANG);
			if (done == 0) ::usleep(2000);
		}
	}
	if (how != nullptr && done == pid_ && WIFSIGNALED(status)) *how += " (the host died of signal " + std::to_string(WTERMSIG(status)) + ")";
	else if (how != nullptr && done == pid_ && WIFEXITED(status)) *how += " (the host exited with " + std::to_string(WEXITSTATUS(status)) + ")";
	if (done == 0 && kill) { ::kill(pid_, SIGKILL); ::waitpid(pid_, &status, 0); }
	pid_ = -1;
	return true;
}

bool AiLink::Start() {
	int fds[2];
	if (::socketpair(AF_UNIX, SOCK_STREAM, 0, fds) != 0) return Fail(std::string("socketpair: ") + std::strerror(errno));
	// The host gets its end of the pair as descriptor 3 and stderr, nothing
	// else of ours (not stdout either: an AI that prints must not reach the
	// protocol). The order matters when the pair itself is 3 and 4.
	posix_spawn_file_actions_t actions;
	posix_spawn_file_actions_init(&actions);
	posix_spawnattr_t attr;
	posix_spawnattr_init(&attr);
#if defined(__APPLE__)
	posix_spawnattr_setflags(&attr, POSIX_SPAWN_CLOEXEC_DEFAULT);
	posix_spawn_file_actions_addinherit_np(&actions, 2);
	if (fds[1] == 3) posix_spawn_file_actions_addinherit_np(&actions, 3);
	else posix_spawn_file_actions_adddup2(&actions, fds[1], 3);
#else
	// (other descriptors of the match are inherited here; to be closed by flag)
	if (fds[0] != 3) posix_spawn_file_actions_addclose(&actions, fds[0]);
	if (fds[1] != 3) posix_spawn_file_actions_adddup2(&actions, fds[1], 3);   // replaces fds[0] when that is 3
#endif
	std::string exe = config_.hostExecutable;
	char a0[] = "barsim_ai_host", a1[] = "--in", a2[] = "3", a3[] = "--out", a4[] = "3";
	char* argv[] = {a0, a1, a2, a3, a4, nullptr};
	pid_t pid = -1;
	const int rc = posix_spawn(&pid, exe.c_str(), &actions, &attr, argv, environ);
	posix_spawn_file_actions_destroy(&actions);
	posix_spawnattr_destroy(&attr);
	::close(fds[1]);
	if (rc != 0) { ::close(fds[0]); return Fail("cannot start " + exe + ": " + std::strerror(rc)); }
	pid_ = pid;
	toHost_ = fromHost_ = fds[0];
	return Greet();
}

#endif

// Hello, then EVENT_INIT
bool AiLink::Greet() {
	Writer hello;
	hello.U32(kProtocolVersion);
	hello.I32(config_.skirmishAIId);
	hello.I32(config_.team);
	hello.Str(config_.library);
	if (!WriteFrame(toHost_, Kind::Hello, hello)) return Fail("hello not sent");
	Kind kind;
	std::vector<uint8_t> body;
	if (!Serve(kind, body)) return false;   // the library's init may already call back

	// CSkirmishAIWrapper::Init: EVENT_INIT (savedGame false)
	Writer init;
	init.I32(EVENT_INIT);
	init.Bool(false);
	const int result = Deliver(init);
	if (!Running()) return false;
	if (result != 0) return Fail("EVENT_INIT returned " + std::to_string(result));
	return true;
}

// Answers the host until it says Done. lastKind/body: the Done frame.
bool AiLink::Serve(Kind& lastKind, std::vector<uint8_t>& body) {
	CurrentScope scope(this);
	for (;;) {
		if (!ReadFrame(fromHost_, lastKind, body)) return Fail("the AI host ended or broke the protocol");
		Reader r(body.data(), body.size());
		Writer w;
		switch (lastKind) {
		case Kind::Done:
			return true;
		case Kind::Call: {
			const int index = r.I32();
			const int aiId = r.I32();
			if (index < 0 || index >= AIH_CALLBACK_COUNT) return Fail("call of entry " + std::to_string(index));
			++calls_[size_t(index)];
			if (index == AIH_INDEX_File_getContent) {
				const std::string name = r.Str();
				const int bufferLen = r.I32();
				if (!r.Ok()) return Fail("File_getContent arguments");
				std::string bytes;
				const bool ok = aih_link::ReadGameFile(*this, name, bytes) && bufferLen >= 0;
				// Recoil's CFileHandler::Read: false when the buffer is too small
				w.Bool(ok && bytes.size() <= size_t(bufferLen));
				w.Str(ok ? bytes : std::string());
			} else if (!Dispatch(index, aiId, r, w, stubs_)) {
				return Fail(std::string("bad call of ") + aih_names::kNames[index]);
			}
			if (!r.AtEnd()) return Fail(std::string("extra bytes in a call of ") + aih_names::kNames[index]);
			if (!WriteFrame(toHost_, Kind::Answer, w)) return Fail("answer not sent");
			break;
		}
		case Kind::Command: {
			const int aiId = r.I32();
			const int toId = r.I32();
			const int commandId = r.I32();
			const int topic = r.I32();
			(void)aiId;
			const bool ok = DecodeAndHandleCommand(topic, r, w, [this, toId, commandId](int t, void* data) {
				return aih_link::HandleCommand(*this, toId, commandId, t, data);
			});
			if (!ok || !r.AtEnd()) return Fail("bad command of topic " + std::to_string(topic));
			if (!WriteFrame(toHost_, Kind::Answer, w)) return Fail("answer not sent");
			break;
		}
		case Kind::Log: {
			const std::string line = r.Str();
			std::fprintf(stderr, "[ai %d] %s\n", config_.team, line.c_str());
			break;
		}
		default:
			return Fail("unexpected frame from the AI host");
		}
	}
}

int AiLink::Deliver(const Writer& event) {
	if (!Running()) return -1;
	if (!WriteFrame(toHost_, Kind::Event, event)) { Fail("event not sent"); return -1; }
	Kind kind;
	std::vector<uint8_t> body;
	if (!Serve(kind, body)) return -1;
	Reader r(body.data(), body.size());
	const int result = r.I32();
	return r.Ok() ? result : -1;
}

std::vector<AiNetPacket> AiLink::TakePackets() {
	std::vector<AiNetPacket> out;
	out.swap(packets_);
	return out;
}

void AiLink::Stop(int reason) {
	if (!Running()) return;
	Writer release;
	release.I32(EVENT_RELEASE);
	release.I32(reason);
	Deliver(release);
	if (!Running()) return;
	Writer bye;
	bye.I32(reason);
	if (WriteFrame(toHost_, Kind::Bye, bye)) {
		Kind kind;
		std::vector<uint8_t> body;
		Serve(kind, body);
	}
	if (pid_ > 0) Ended(-1, nullptr, false);
	dead_ = true;
}

}  // namespace aih
