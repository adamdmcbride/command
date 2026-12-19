// BAR native simulation: a spectator's connection to a stock Recoil server
// (lan_client.h). GPL v2 or later.
#include "lan_client.h"

#include <arpa/inet.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <poll.h>
#include <sys/socket.h>
#include <unistd.h>

#include <cerrno>
#include <chrono>
#include <cstring>

namespace barsim::lan_spectator {
namespace {

std::string AddressText(const sockaddr_storage& a) {
	char buf[INET6_ADDRSTRLEN] = {0};
	if (a.ss_family == AF_INET) inet_ntop(AF_INET, &reinterpret_cast<const sockaddr_in&>(a).sin_addr, buf, sizeof buf);
	else if (a.ss_family == AF_INET6) inet_ntop(AF_INET6, &reinterpret_cast<const sockaddr_in6&>(a).sin6_addr, buf, sizeof buf);
	return buf;
}

}  // namespace

LanClient::~LanClient() { Stop("spectator closed"); }

bool LanClient::Start(const Options& o, std::string& error) {
	if (fd_ >= 0) { error = "already started"; return false; }
	// rule 1: a numeric loopback or private address, never a name
	if (!IsPrivateLanAddress(o.host)) {
		error = "refused: " + o.host + " is not a numeric loopback or private address (cross-play is private LAN only)";
		return false;
	}
	sockaddr_storage peer{};
	socklen_t peerLen = 0;
	if (o.host.find(':') == std::string::npos) {
		auto& a = reinterpret_cast<sockaddr_in&>(peer);
		a.sin_family = AF_INET;
		a.sin_port = htons(o.port);
		if (inet_pton(AF_INET, o.host.c_str(), &a.sin_addr) != 1) { error = "bad address " + o.host; return false; }
		peerLen = sizeof(sockaddr_in);
	} else {
		auto& a = reinterpret_cast<sockaddr_in6&>(peer);
		a.sin6_family = AF_INET6;
		a.sin6_port = htons(o.port);
		if (inet_pton(AF_INET6, o.host.c_str(), &a.sin6_addr) != 1) { error = "bad address " + o.host; return false; }
		peerLen = sizeof(sockaddr_in6);
	}
	if (o.port == 0) { error = "port 0"; return false; }
	const std::vector<uint8_t> hello = AttemptConnect(o.request);
	if (hello.empty()) { error = "the name, password or platform text cannot be sent"; return false; }

	const int fd = ::socket(peer.ss_family, SOCK_DGRAM, IPPROTO_UDP);
	if (fd < 0) { error = std::string("socket: ") + std::strerror(errno); return false; }
	// a loopback server: our end on the loopback address too, not on every interface
	if (o.host.rfind("127.", 0) == 0 || o.host == "::1") {
		sockaddr_storage self{};
		socklen_t selfLen = peerLen;
		if (peer.ss_family == AF_INET) {
			auto& a = reinterpret_cast<sockaddr_in&>(self);
			a.sin_family = AF_INET;
			a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
		} else {
			auto& a = reinterpret_cast<sockaddr_in6&>(self);
			a.sin6_family = AF_INET6;
			a.sin6_addr = in6addr_loopback;
		}
		if (::bind(fd, reinterpret_cast<sockaddr*>(&self), selfLen) != 0) {
			error = std::string("bind: ") + std::strerror(errno);
			::close(fd);
			return false;
		}
	}
	// connected: datagrams go to this peer only and come from it only
	if (::connect(fd, reinterpret_cast<sockaddr*>(&peer), peerLen) != 0) {
		error = std::string("connect: ") + std::strerror(errno);
		::close(fd);
		return false;
	}
	sockaddr_storage self{};
	socklen_t selfLen = sizeof self;
	if (::getsockname(fd, reinterpret_cast<sockaddr*>(&self), &selfLen) != 0 || !IsPrivateLanAddress(AddressText(self))) {
		error = "refused: the local address for " + o.host + " is " + AddressText(self) + ", not a private one";
		::close(fd);
		return false;
	}
	local_ = AddressText(self);
	const int big = 8 << 20;
	::setsockopt(fd, SOL_SOCKET, SO_RCVBUF, &big, sizeof big);
	::fcntl(fd, F_SETFL, ::fcntl(fd, F_GETFL, 0) | O_NONBLOCK);
	fd_ = fd;
	wire_.Send(hello);
	stop_ = false;
	lost_ = false;
	const int timeout = timeoutSeconds;
	thread_ = std::thread([this, timeout] { (void)timeout; Run(); });
	return true;
}

void LanClient::Run() {
	using Clock = WireConnection::Clock;
	const Clock::time_point started = Clock::now();
	std::vector<uint8_t> buf(WIRE_DATAGRAM_MAX * 4);
	std::vector<std::vector<uint8_t>> out;
	bool quitting = false;
	Clock::time_point quitAt{};
	while (true) {
		pollfd p{fd_, POLLIN, 0};
		::poll(&p, 1, 5);
		const Clock::time_point now = Clock::now();
		bool got = false;
		while (true) {
			const ssize_t n = ::recv(fd_, buf.data(), buf.size(), 0);
			if (n < 0) {
				if (errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR) break;
				// (ECONNREFUSED: nothing listens there yet; the attempt is resent)
				if (errno == ECONNREFUSED) break;
				std::lock_guard<std::mutex> lock(mutex_);
				lostReason_ = std::string("recv: ") + std::strerror(errno);
				lost_ = true;
				break;
			}
			{
				std::lock_guard<std::mutex> lock(mutex_);
				++stats_.datagramsIn;
				stats_.bytesIn += uint64_t(n);
			}
			wire_.Received(buf.data(), size_t(n), now);
			got = true;
		}
		std::vector<std::vector<uint8_t>> messages = wire_.TakeMessages();
		std::vector<std::vector<uint8_t>> sending;
		{
			std::lock_guard<std::mutex> lock(mutex_);
			for (auto& m : messages) inbox_.push_back(std::move(m));
			sending.swap(outbox_);
			stats_.chunksIn = wire_.ChunksIn();
			stats_.resent = wire_.Resent();
			stats_.damaged = wire_.Damaged();
			stats_.badMessages = wire_.BadMessages();
		}
		if (!messages.empty()) arrived_.notify_all();
		for (const auto& m : sending) wire_.Send(m);
		out.clear();
		wire_.Poll(now, out, got);
		for (const auto& d : out) {
			if (::send(fd_, d.data(), d.size(), 0) >= 0) {
				std::lock_guard<std::mutex> lock(mutex_);
				++stats_.datagramsOut;
				stats_.bytesOut += d.size();
			}
		}
		const auto silent = now - (wire_.HasReceived() ? wire_.LastReceived() : started);
		if (!lost_ && silent > std::chrono::seconds(timeoutSeconds)) {
			std::lock_guard<std::mutex> lock(mutex_);
			lostReason_ = wire_.HasReceived() ? "the server went silent" : "no answer from the server";
			lost_ = true;
			arrived_.notify_all();
		}
		if (stop_ && !quitting) { quitting = true; quitAt = now; }
		// (after Stop: until our QUIT is acknowledged, at most a second)
		if (quitting && (wire_.Unacked() == 0 || now - quitAt > std::chrono::seconds(1))) break;
		if (lost_ && !quitting) {
			arrived_.notify_all();
			if (stop_) break;
		}
	}
}

void LanClient::Stop(const std::string& reason) {
	if (fd_ < 0) return;
	if (!lost_) {
		// NETMSG_QUIT: id, u16 size, the reason with its NUL
		std::vector<uint8_t> quit{NETMSG_QUIT, 0, 0};
		quit.insert(quit.end(), reason.begin(), reason.end());
		quit.push_back(0);
		quit[1] = uint8_t(quit.size() & 0xff);
		quit[2] = uint8_t(quit.size() >> 8);
		Send(quit);
	}
	stop_ = true;
	if (thread_.joinable()) thread_.join();
	::close(fd_);
	fd_ = -1;
}

std::vector<std::vector<uint8_t>> LanClient::Take(int timeoutMs) {
	std::unique_lock<std::mutex> lock(mutex_);
	if (inbox_.empty() && timeoutMs > 0 && !lost_) {
		arrived_.wait_for(lock, std::chrono::milliseconds(timeoutMs), [this] { return !inbox_.empty() || lost_.load(); });
	}
	std::vector<std::vector<uint8_t>> out(std::make_move_iterator(inbox_.begin()), std::make_move_iterator(inbox_.end()));
	inbox_.clear();
	return out;
}

void LanClient::Send(const std::vector<uint8_t>& message) {
	std::lock_guard<std::mutex> lock(mutex_);
	outbox_.push_back(message);
}

std::string LanClient::LostReason() const {
	std::lock_guard<std::mutex> lock(mutex_);
	return lostReason_;
}

LanClient::Stats LanClient::GetStats() const {
	std::lock_guard<std::mutex> lock(mutex_);
	return stats_;
}

}  // namespace barsim::lan_spectator
