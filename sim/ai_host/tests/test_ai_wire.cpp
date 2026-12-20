// Command Engine, Skirmish AI host (GPL v2 or later).
#include "ai_host/wire.h"

#include <cstdio>
#ifdef _WIN32
#include <fcntl.h>
#include <io.h>
#else
#include <unistd.h>
#endif

int main() {
	using namespace aih;
	int fd[2];
#ifdef _WIN32
	if (::_pipe(fd, 4096, _O_BINARY) != 0) return 1;
	const auto close_fd = ::_close;
#else
	if (::pipe(fd) != 0) return 1;
	const auto close_fd = ::close;
#endif
	// Include CR/LF, NUL and the Windows text-mode EOF byte.
	Writer message;
	message.bytes = {0x0d, 0x0a, 0, 0x1a, 0xff};
	const bool written = WriteFrame(fd[1], Kind::Event, message) && WriteFrame(fd[1], Kind::Bye, Writer{});
	close_fd(fd[1]);
	Kind kind{};
	std::vector<uint8_t> body;
	const bool received = ReadFrame(fd[0], kind, body) && kind == Kind::Event && body == message.bytes &&
			ReadFrame(fd[0], kind, body) && kind == Kind::Bye && body.empty() && !ReadFrame(fd[0], kind, body);
	close_fd(fd[0]);
	if (!written || !received) return 2;
	std::puts("AI_WIRE_PASS");
}
