#include "fake_gateway.h"

#include <arpa/inet.h>
#include <netinet/in.h>
#include <poll.h>
#include <signal.h>
#include <sys/socket.h>
#include <unistd.h>

#include <cstring>

namespace {

int Socket(int type, uint16_t& port) {
	const int out = socket(AF_INET, type, 0);
	sockaddr_in address = {};
	address.sin_family = AF_INET;
	address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
	if (bind(out, reinterpret_cast<sockaddr*>(&address), sizeof address) != 0) return -1;
	socklen_t length = sizeof address;
	getsockname(out, reinterpret_cast<sockaddr*>(&address), &length);
	port = ntohs(address.sin_port);
	if (type == SOCK_STREAM) listen(out, 8);
	return out;
}

bool Readable(int socket, int milliseconds) {
	pollfd one = {socket, POLLIN, 0};
	return poll(&one, 1, milliseconds) > 0;
}

void Say(int socket, const std::string& text) {
	size_t at = 0;
	while (at < text.size()) {
		const ssize_t gone = send(socket, text.data() + at, text.size() - at, 0);
		if (gone <= 0) return;
		at += size_t(gone);
	}
}

std::string Ok(const std::string& body) { return "HTTP/1.1 200 OK\r\nContent-Type: text/xml\r\n\r\n" + body; }

uint32_t Number(const uint8_t* at) { return uint32_t(at[0]) << 24 | uint32_t(at[1]) << 16 | uint32_t(at[2]) << 8 | at[3]; }

}  // namespace

FakeGateway::FakeGateway(Pcp pcp, Upnp upnp) : pcp_(pcp), upnp_(upnp) {
	signal(SIGPIPE, SIG_IGN);
	pcp_socket_ = Socket(SOCK_DGRAM, pcp_port);
	ssdp_socket_ = Socket(SOCK_DGRAM, ssdp_port);
	http_socket_ = Socket(SOCK_STREAM, http_port);
	udp_ = std::thread([this] { Udp(); });
	http_ = std::thread([this] { Http(); });
}

FakeGateway::~FakeGateway() {
	stop_ = true;
	udp_.join();
	http_.join();
	close(pcp_socket_);
	close(ssdp_socket_);
	close(http_socket_);
}

void FakeGateway::Udp() {
	while (!stop_) {
		pollfd both[2] = {{pcp_socket_, POLLIN, 0}, {ssdp_socket_, POLLIN, 0}};
		if (poll(both, 2, 20) <= 0) continue;
		uint8_t in[2048];
		sockaddr_in from = {};
		socklen_t length = sizeof from;
		if (both[1].revents & POLLIN) {
			const ssize_t size = recvfrom(ssdp_socket_, in, sizeof in, 0, reinterpret_cast<sockaddr*>(&from), &length);
			if (size > 0 && upnp_ != Upnp::Off) {
				++requests;
				std::string location = "http://127.0.0.1:" + std::to_string(http_port) + "/desc.xml";
				if (upnp_ == Upnp::OtherHost) location = "http://192.0.2.7:80/desc.xml";
				if (upnp_ == Upnp::OtherName) location = "http://localhost:" + std::to_string(http_port) + "/desc.xml";
				std::string answer = "HTTP/1.1 200 OK\r\nST: urn:schemas-upnp-org:device:InternetGatewayDevice:1\r\nLOCATION: " + location + "\r\nSERVER: x\r\n\r\n";
				if (upnp_ == Upnp::Garbage) answer = std::string("\r\nST: device:InternetGatewayDevice\r\nLOCATION: ") + std::string(1500, '%') + "\r\n";
				sendto(ssdp_socket_, answer.data(), answer.size(), 0, reinterpret_cast<sockaddr*>(&from), length);
			}
		}
		if (!(both[0].revents & POLLIN)) continue;
		length = sizeof from;
		const ssize_t size = recvfrom(pcp_socket_, in, sizeof in, 0, reinterpret_cast<sockaddr*>(&from), &length);
		if (size < 2 || pcp_ == Pcp::Silent) continue;
		++requests;
		uint8_t out[1100] = {};
		size_t answer = 0;
		const bool natpmp = in[0] == 0;
		if (pcp_ == Pcp::Garbage) {
			for (size_t i = 0; i < 64; ++i) out[i] = uint8_t(rand());
			answer = size_t(rand() % 64);
		} else if (natpmp) {
			out[1] = in[1] | 0x80;
			out[7] = 9;
			if (in[1] == 0) {
				out[8] = 8, out[9] = 8, out[10] = 4, out[11] = 4;
				answer = 12;
			} else {
				const uint32_t lifetime = Number(in + 8);
				longest_lifetime = std::max<uint32_t>(longest_lifetime, lifetime);
				++(lifetime > 0 ? mapped : unmapped);
				std::memcpy(out + 8, in + 4, 2);
				std::memcpy(out + 10, in + 6, 2);
				std::memcpy(out + 12, in + 8, 4);
				mapped_port = in[6] << 8 | in[7];
				answer = 16;
			}
		} else if (pcp_ == Pcp::NatPmp) {
			out[0] = 0, out[1] = in[1] | 0x80, out[3] = 1;
			answer = 8;
		} else {
			out[0] = 2, out[1] = in[1] | 0x80;
			std::memcpy(out + 4, in + 4, 4);
			out[11] = 9;
			answer = 24;
			if (in[1] == 1 && size >= 60) {
				const uint32_t lifetime = Number(in + 4);
				longest_lifetime = std::max<uint32_t>(longest_lifetime, lifetime);
				++(lifetime > 0 ? mapped : unmapped);
				std::memcpy(out + 24, in + 24, 36);
				mapped_port = in[42] << 8 | in[43];
				std::memset(out + 44, 0, 16);
				out[54] = out[55] = 0xff;
				const uint8_t open[4] = {8, 8, 4, 4}, closed[4] = {10, 1, 2, 3};
				std::memcpy(out + 56, pcp_ == Pcp::PrivateAddress ? closed : open, 4);
				if (pcp_ == Pcp::ZeroLifetime) std::memset(out + 4, 0, 4);
				if (pcp_ == Pcp::Refuses) out[3] = 2;
				answer = 60;
			}
		}
		sendto(pcp_socket_, out, answer, 0, reinterpret_cast<sockaddr*>(&from), length);
	}
}

void FakeGateway::Http() {
	while (!stop_) {
		if (!Readable(http_socket_, 20)) continue;
		const int one = accept(http_socket_, nullptr, nullptr);
		if (one < 0) continue;
		std::string request;
		char in[4096];
		while (Readable(one, 300)) {
			const ssize_t size = recv(one, in, sizeof in, 0);
			if (size <= 0) break;
			request.append(in, size_t(size));
			const size_t head = request.find("\r\n\r\n");
			if (head == std::string::npos) continue;
			const size_t at = request.find("Content-Length: ");
			if (at == std::string::npos || request.size() >= head + 4 + size_t(atoi(request.c_str() + at + 16))) break;
		}
		++http_requests;
		Answer(one, request);
		close(one);
	}
}

void FakeGateway::Answer(int socket, const std::string& request) {
	const std::string service = "<root><device><serviceList><service><serviceType>urn:schemas-upnp-org:service:Layer3Forwarding:1</serviceType><controlURL>/no</controlURL></service><service a=\"b\"><serviceType>urn:schemas-upnp-org:service:WANIPConnection:1</serviceType><controlURL> /ctl </controlURL></service></serviceList></device></root>";
	switch (upnp_) {
		case Upnp::Huge: return Say(socket, Ok(std::string(3000000, '<')));
		case Upnp::Garbage: return Say(socket, "HTTP/1.1 200\r\n\r\n<service><serviceType><");
		case Upnp::NoService: return Say(socket, Ok("<root></root>"));
		case Upnp::Redirects: return Say(socket, "HTTP/1.1 302 Found\r\nLocation: http://127.0.0.1:" + std::to_string(http_port) + "/again\r\n\r\n");
		case Upnp::Endless:
			Say(socket, "HTTP/1.1 200 OK\r\n\r\n");
			for (int i = 0; i < 100 && !stop_; ++i) {
				Say(socket, " ");
				usleep(100000);
			}
			return;
		default: break;
	}
	if (request.find("GET /desc.xml") == 0) return Say(socket, Ok(service));
	if (request.find("GetExternalIPAddress") != std::string::npos) return Say(socket, Ok("<s:Envelope><s:Body><u:GetExternalIPAddressResponse xmlns:u=\"x\"><NewExternalIPAddress>8.8.4.4</NewExternalIPAddress></u:GetExternalIPAddressResponse></s:Body></s:Envelope>"));
	if (request.find("DeletePortMapping>") != std::string::npos || request.find("#DeletePortMapping") != std::string::npos) {
		++unmapped;
		return Say(socket, Ok("<a/>"));
	}
	if (request.find("#AddPortMapping") != std::string::npos) {
		if (upnp_ == Upnp::ErrorWithoutCode) return Say(socket, "HTTP/1.1 500 no\r\n\r\n<nothing/>");
		++mapped;
		const size_t at = request.find("<NewLeaseDuration>");
		if (at != std::string::npos) longest_lifetime = std::max<uint32_t>(longest_lifetime, uint32_t(atoi(request.c_str() + at + 18)));
		const size_t port = request.find("<NewExternalPort>");
		if (port != std::string::npos) mapped_port = atoi(request.c_str() + port + 17);
		return Say(socket, Ok("<a/>"));
	}
	Say(socket, "HTTP/1.1 404 no\r\n\r\n");
}
