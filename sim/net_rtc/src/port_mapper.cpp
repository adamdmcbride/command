#include "net_rtc/port_mapper.h"

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <mutex>
#include <thread>

#include "net_rtc/description.h"
#include "plum/plum.h"
#include "plum_guard.h"

#ifdef _WIN32
#include <winsock2.h>
#include <ws2tcpip.h>
#else
#include <arpa/inet.h>
#endif

namespace net_rtc {
namespace {

struct Inside {
	std::mutex mutex;
	std::condition_variable changed;
	PortMapper::Status status;
	int mapping = -1;
	bool taken_back = false;
	uint16_t wanted = 0;
	std::thread ending;
};

Inside& In() {
	static Inside* inside = new Inside;
	return *inside;
}

void Quiet(plum_log_level_t, const char*) {}

void OnState(int, plum_state_t state, const plum_mapping_t* mapping) {
	Inside& in = In();
	std::lock_guard<std::mutex> lock(in.mutex);
	if (state == PLUM_STATE_DESTROYED) in.taken_back = true;
	if (in.status.state == PortMapper::State::Asking || in.status.state == PortMapper::State::Mapped || in.status.state == PortMapper::State::Failed) {
		PortMapper::Status& status = in.status;
		status.address.clear();
		status.problem.clear();
		if (state == PLUM_STATE_SUCCESS) {
			Candidate read;
			switch (mapping->mapping_protocol) {
				case PLUM_MAPPING_PROTOCOL_PCP: status.how = "PCP"; break;
				case PLUM_MAPPING_PROTOCOL_NATPMP: status.how = "NAT-PMP"; break;
				case PLUM_MAPPING_PROTOCOL_UPNP: status.how = "UPnP"; break;
				default: status.how = "none needed"; break;
			}
			read.ipv6 = std::string(mapping->external_host).find(':') != std::string::npos;
			if (mapping->external_port == 0 || inet_pton(read.ipv6 ? AF_INET6 : AF_INET, mapping->external_host, read.address) != 1) {
				status.state = PortMapper::State::Failed;
				status.problem = "The router's answer makes no sense.";
			} else if (ScopeOf(read) != Scope::Public) {
				status.state = PortMapper::State::Failed;
				status.problem = "The router is itself behind another one, which nobody can be asked to open.";
			} else {
				status.state = PortMapper::State::Mapped;
				status.address = AddressText(read);
				status.port = mapping->external_port;
			}
		} else if (state == PLUM_STATE_FAILURE) {
			status.state = PortMapper::State::Failed;
			status.problem = "No router here opens ports when it is asked.";
		}
	}
	in.changed.notify_all();
}

}  // namespace

PortMapper& PortMapper::Get() {
	static PortMapper mapper;
	return mapper;
}

std::string PortMapper::Start(uint16_t port, bool udp) {
	Inside& in = In();
	std::unique_lock<std::mutex> lock(in.mutex);
	if (port == 0) return "There is no port to open.";
	if (in.status.state != State::Off) return "A port is open or being opened already.";
	if (in.ending.joinable()) in.ending.join();
	plum_config_t config = {};
	config.log_level = PLUM_LOG_LEVEL_NONE;
	config.log_callback = Quiet;
	config.discover_timeout = 3000;
	config.mapping_timeout = 3000;
	if (plum_init(&config) != PLUM_ERR_SUCCESS) return "Port mapping cannot be begun.";
	in.status = Status{};
	in.status.state = State::Asking;
	in.taken_back = false;
	plum_mapping_t mapping = {};
	mapping.protocol = udp ? PLUM_IP_PROTOCOL_UDP : PLUM_IP_PROTOCOL_TCP;
	mapping.internal_port = port;
	mapping.external_port = port;
	lock.unlock();  // (its thread may call back at once)
	const int id = plum_create_mapping(&mapping, OnState);
	lock.lock();
	if (id < 0) {
		in.status = Status{};
		lock.unlock();
		plum_cleanup();
		return "Port mapping cannot be begun.";
	}
	in.mapping = id;
	return "";
}

PortMapper::Status PortMapper::Poll() {
	Inside& in = In();
	std::lock_guard<std::mutex> lock(in.mutex);
	return in.status;
}

void PortMapper::Stop() {
	Inside& in = In();
	std::lock_guard<std::mutex> lock(in.mutex);
	if (in.status.state == State::Off || in.status.state == State::Stopping) return;
	in.status = Status{};
	in.status.state = State::Stopping;
	const int id = in.mapping;
	in.mapping = -1;
	in.ending = std::thread([id] {
		// (its own thread asks the router; a router that is silent has three seconds)
		plum_destroy_mapping(id);
		plum_cleanup();
		Inside& inside = In();
		std::lock_guard<std::mutex> guard(inside.mutex);
		inside.status = Status{};
		inside.changed.notify_all();
	});
}

bool PortMapper::StopAndWait(int milliseconds) {
	Stop();
	Inside& in = In();
	std::unique_lock<std::mutex> lock(in.mutex);
	const bool over = in.changed.wait_for(lock, std::chrono::milliseconds(milliseconds), [&in] { return in.status.state == State::Off; });
	if (over) {
		std::thread ending = std::move(in.ending);
		lock.unlock();
		if (ending.joinable()) ending.join();
	}
	return over;
}

bool PortMapper::UseGateway(const char* address, uint16_t pcp_port, uint16_t ssdp_port) {
	Inside& in = In();
	std::lock_guard<std::mutex> lock(in.mutex);
	if (in.status.state != State::Off) return false;
	command_rtc_set_gateway(address, pcp_port, ssdp_port);
	return true;
}

}  // namespace net_rtc
