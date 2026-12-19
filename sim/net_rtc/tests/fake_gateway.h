#pragma once
// A router on 127.0.0.1: PCP, NAT-PMP and UPnP, as they should be and as they should
// not. It opens nothing.
#include <atomic>
#include <cstdint>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

class FakeGateway {
public:
	enum class Pcp { Silent, Good, NatPmp, PrivateAddress, Refuses, Garbage, ZeroLifetime };
	enum class Upnp { Off, Good, OtherHost, OtherName, Huge, Garbage, Redirects, Endless, NoService, ErrorWithoutCode };

	FakeGateway(Pcp pcp, Upnp upnp);
	~FakeGateway();

	uint16_t pcp_port = 0, ssdp_port = 0, http_port = 0;
	std::atomic<int> requests{0}, mapped{0}, unmapped{0}, http_requests{0};
	std::atomic<uint32_t> longest_lifetime{0};
	std::atomic<int> mapped_port{0};

private:
	void Udp();
	void Http();
	void Answer(int socket, const std::string& request);

	Pcp pcp_;
	Upnp upnp_;
	int pcp_socket_ = -1, ssdp_socket_ = -1, http_socket_ = -1;
	std::atomic<bool> stop_{false};
	std::thread udp_, http_;
};
