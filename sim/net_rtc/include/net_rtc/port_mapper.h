#pragma once
// Asks the router to let others in at one port (PCP, NAT-PMP, UPnP by libplum). Only
// when it is begun, only that port, for two hours at a time, and taken back when it is
// stopped; everything that waits for the router does so on threads of its own. What a
// router says is not believed further than it can be shown: an address that is not a
// public one is no success.
#include <cstdint>
#include <string>

namespace net_rtc {

class PortMapper {
public:
	enum class State { Off, Asking, Mapped, Failed, Stopping };
	struct Status {
		State state = State::Off;
		std::string address;  // when mapped
		uint16_t port = 0;
		std::string how;      // "PCP", "NAT-PMP", "UPnP", "none needed"
		std::string problem;  // when failed
	};

	// One for the whole game (libplum has one of everything).
	static PortMapper& Get();
	// "" or why not.
	std::string Start(uint16_t port, bool udp);
	Status Poll();
	// Takes it back; Poll says when that is done.
	void Stop();
	// Stop, and waits for so long at the most. False when the router has not answered.
	bool StopAndWait(int milliseconds);

	// (tests) A gateway on this computer; nothing leaves it then. nullptr: the real one.
	// Not while it is on.
	static bool UseGateway(const char* address, uint16_t pcp_port, uint16_t ssdp_port);
};

}  // namespace net_rtc
