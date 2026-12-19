#include "net_rtc/peer.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstring>
#include <deque>
#include <mutex>
#include <thread>

#include "juice_guard.h"
#include "rtc/rtc.hpp"

namespace net_rtc {
namespace {

using Clock = std::chrono::steady_clock;

constexpr uint8_t kData = 0x10, kFirst = 1, kLast = 2, kWindow = 0x20;
constexpr size_t kBuffered = 131072;  // handed to SCTP and not yet taken by it
constexpr size_t kLeastStep = 4096;   // a window moves by at least so much
constexpr auto kLinger = std::chrono::milliseconds(2000);

void Ready() {
	static std::once_flag once;
	std::call_once(once, [] {
		rtc::SctpSettings sctp;
		sctp.recvBufferSize = 262144;
		sctp.sendBufferSize = 262144;
		sctp.maxChunksOnQueue = 4096;
		rtc::SetSctpSettings(sctp);
		rtc::SetThreadPoolSize(4);
	});
}

// What libdatachannel's threads and the one that polls share.
struct Shared {
	std::mutex mutex;
	std::deque<rtc::binary> frames;
	uint64_t received = 0;  // with kFrameCost a frame
	uint64_t allowed = kFirstWindow;
	uint64_t peer_allowed = kFirstWindow;
	uint64_t sent = 0;
	uint64_t bytes = 0;
	size_t queued = 0;
	std::deque<rtc::binary> datagrams;
	size_t datagram_bytes = 0;
	uint64_t datagrams_dropped = 0;
	std::vector<Candidate> found;
	bool gathered = false, open = false, closed = false, connecting = false;
	std::string violation;

	void Violate(const char* what) {
		if (violation.empty()) violation = what;
		frames.clear();
		queued = 0;
		datagrams.clear();
		datagram_bytes = 0;
	}

	void Datagram(rtc::message_variant&& message) {
		std::lock_guard<std::mutex> lock(mutex);
		if (!violation.empty()) return;
		rtc::binary* datagram = std::get_if<rtc::binary>(&message);
		if (datagram == nullptr || datagram->empty() || datagram->size() > kMaxDatagram) return Violate("It sent something that is no message.");
		// (nobody reads them: the oldest are as lost)
		while (!datagrams.empty() && datagram_bytes + datagram->size() > kDatagramsQueued) {
			datagram_bytes -= datagrams.front().size();
			datagrams.pop_front();
			++datagrams_dropped;
		}
		datagram_bytes += datagram->size();
		datagrams.push_back(std::move(*datagram));
	}

	void Message(rtc::message_variant&& message) {
		std::lock_guard<std::mutex> lock(mutex);
		if (!violation.empty()) return;
		rtc::binary* frame = std::get_if<rtc::binary>(&message);
		if (frame == nullptr || frame->empty() || frame->size() > kMaxFrame) return Violate("It sent something that is no message.");
		const uint8_t type = uint8_t((*frame)[0]);
		if (type == kWindow) {
			uint64_t wanted = 0;
			for (size_t i = 1; i < frame->size() && i < 9; ++i) wanted = wanted << 8 | uint64_t((*frame)[i]);
			// (so that there are never more of these than what was sent is worth)
			if (frame->size() != 9 || wanted < peer_allowed + kLeastStep || wanted > sent + kHostsWindow + kTrustedWindow) return Violate("It sent something that is no message.");
			peer_allowed = wanted;
			return;
		}
		if ((type & ~(kFirst | kLast)) != kData) return Violate("It sent something that is no message.");
		received += frame->size() + kFrameCost;
		bytes += frame->size();
		if (received > allowed) return Violate("It sent too much at once.");
		queued += frame->size() + kFrameCost;
		frames.push_back(std::move(*frame));
	}
};

}  // namespace

struct Peer::Core {
	std::shared_ptr<Shared> shared = std::make_shared<Shared>();
	std::shared_ptr<rtc::PeerConnection> connection;
	std::shared_ptr<rtc::DataChannel> channel;
	std::shared_ptr<rtc::DataChannel> datagrams;   // unordered, never resent
	Settings settings;
	bool host = false, completed = false, own_failed = false;
	uint8_t expected[kFingerprint] = {};
	bool checked = false;
	std::vector<uint8_t> own;

	// what goes out, and where in its first message we are
	std::deque<std::vector<uint8_t>> outbox;
	size_t out_at = 0, unsent = 0;
	uint64_t sent_bytes = 0;
	// what comes in
	std::vector<uint8_t> partial;
	size_t partial_wanted = 0;
	uint64_t consumed = 0;
	size_t window = kFirstWindow;
	Clock::time_point until;  // (the reaper's)
	bool closing = false;

	std::string Make(const std::string* certificate, const std::string* key) {
		Ready();
		rtc::Configuration config;
		config.disableAutoNegotiation = true;
		config.enableIceTcp = false;
		config.mtu = 1200;
		config.maxMessageSize = kMaxFrame + 64;
		if (certificate != nullptr) {
			config.certificatePemFile = *certificate;
			config.keyPemFile = *key;
		}
		if (settings.relay_only) config.iceTransportPolicy = rtc::TransportPolicy::Relay;
		if (!settings.bind.empty()) config.bindAddress = settings.bind;
		if (settings.port_begin != 0) {
			config.portRangeBegin = settings.port_begin;
			config.portRangeEnd = settings.port_end;
		}
		if (settings.servers.size() > kMaxServers) return "Too many servers.";
		for (const Server& server : settings.servers) {
			if (server.host.empty() || server.port == 0) return "A server has no address.";
			if (server.relay) config.iceServers.emplace_back(server.host, server.port, server.user, server.password);
			else if (!settings.relay_only) config.iceServers.emplace_back(server.host, server.port);
		}
		connection = std::make_shared<rtc::PeerConnection>(config);
		connection->onLocalCandidate([shared = shared](rtc::Candidate candidate) {
			Candidate read;
			if (!ReadOwnCandidate(candidate.candidate(), read)) return;
			std::lock_guard<std::mutex> lock(shared->mutex);
			if (shared->found.size() < 64) shared->found.push_back(read);
		});
		connection->onGatheringStateChange([shared = shared](rtc::PeerConnection::GatheringState state) {
			std::lock_guard<std::mutex> lock(shared->mutex);
			if (state == rtc::PeerConnection::GatheringState::Complete) shared->gathered = true;
		});
		connection->onStateChange([shared = shared](rtc::PeerConnection::State state) {
			std::lock_guard<std::mutex> lock(shared->mutex);
			switch (state) {
				case rtc::PeerConnection::State::Disconnected:
				case rtc::PeerConnection::State::Failed:
				case rtc::PeerConnection::State::Closed: shared->closed = true; break;
				default: break;
			}
		});
		// nobody opens channels but the one that is agreed on; one that does is read, so
		// that it cannot hold up a thread, and cut off
		connection->onDataChannel([shared = shared](std::shared_ptr<rtc::DataChannel> other) {
			other->onMessage([](rtc::message_variant) {});
			std::lock_guard<std::mutex> lock(shared->mutex);
			shared->Violate("It sent something that is no message.");
		});
		connection->onTrack([shared = shared](std::shared_ptr<rtc::Track>) {
			std::lock_guard<std::mutex> lock(shared->mutex);
			shared->Violate("It sent something that is no message.");
		});
		return "";
	}

	void MakeChannel() {
		rtc::DataChannelInit init;
		init.negotiated = true;
		init.id = 0;
		channel = connection->createDataChannel("match", init);
		channel->onOpen([shared = shared] {
			std::lock_guard<std::mutex> lock(shared->mutex);
			shared->open = true;
		});
		channel->onClosed([shared = shared] {
			std::lock_guard<std::mutex> lock(shared->mutex);
			shared->closed = true;
		});
		channel->onMessage([shared = shared](rtc::message_variant message) { shared->Message(std::move(message)); });
		rtc::DataChannelInit loose;
		loose.negotiated = true;
		loose.id = 1;
		loose.reliability.unordered = true;
		loose.reliability.maxRetransmits = 0;
		datagrams = connection->createDataChannel("input", loose);
		datagrams->onMessage([shared = shared](rtc::message_variant message) { shared->Datagram(std::move(message)); });
	}

	// Our own description, once all of our addresses are known.
	void Describe() {
		std::vector<Candidate> found;
		{
			std::lock_guard<std::mutex> lock(shared->mutex);
			if (!shared->gathered) return;
			found = shared->found;
		}
		Description description;
		description.offer = host;
		const auto local = connection->localDescription();
		if (!local || !local->iceUfrag() || !local->icePwd() || !local->fingerprint() || !ReadFingerprint(local->fingerprint()->value, description.fingerprint)) {
			own_failed = true;
			return;
		}
		description.ufrag = *local->iceUfrag();
		description.pwd = *local->icePwd();
		for (const Candidate& candidate : found) {
			const Scope scope = ScopeOf(candidate);
			const bool shown = scope == Scope::Public || (scope == Scope::Private && settings.share_local) || (scope == Scope::Loopback && settings.share_loopback);
			if (shown && (!settings.relay_only || candidate.kind == CandidateKind::Relayed) && description.candidates.size() < kMaxCandidates) description.candidates.push_back(candidate);
		}
		if (description.candidates.empty()) {
			own_failed = true;
			return;
		}
		own = Write(description);
	}

	// True while there is more that could go.
	void Pump() {
		if (!channel || !channel->isOpen()) return;
		while (!outbox.empty() && channel->bufferedAmount() < kBuffered) {
			const std::vector<uint8_t>& message = outbox.front();
			const size_t piece = std::min(message.size() - out_at, kPiece);
			const bool first = out_at == 0, last = out_at + piece == message.size();
			rtc::binary frame;
			frame.reserve(piece + 5);
			frame.push_back(std::byte(kData | (first ? kFirst : 0) | (last ? kLast : 0)));
			if (first)
				for (int shift = 24; shift >= 0; shift -= 8) frame.push_back(std::byte(message.size() >> shift));
			const auto* at = reinterpret_cast<const std::byte*>(message.data()) + out_at;
			frame.insert(frame.end(), at, at + piece);
			const size_t size = frame.size();
			{
				std::lock_guard<std::mutex> lock(shared->mutex);
				if (shared->sent + size + kFrameCost > shared->peer_allowed) return;
				shared->sent += size + kFrameCost;
			}
			channel->send(std::move(frame));  // (throws when it is gone)
			sent_bytes += size;
			unsent -= piece;
			out_at += piece;
			if (last) {
				outbox.pop_front();
				out_at = 0;
			}
		}
	}

	// Tells the other side how much more it may send.
	void Widen() {
		uint64_t allow = 0;
		{
			std::lock_guard<std::mutex> lock(shared->mutex);
			if (consumed + window < shared->allowed + std::max(window / 4, kLeastStep)) return;
			allow = shared->allowed = consumed + window;
		}
		rtc::binary frame{std::byte(kWindow)};
		for (int shift = 56; shift >= 0; shift -= 8) frame.push_back(std::byte(allow >> shift));
		channel->send(std::move(frame));
	}

	void Detach() {
		if (connection) connection->resetCallbacks();
		if (channel) channel->resetCallbacks();
		if (datagrams) datagrams->resetCallbacks();
	}

	~Core() {
		Detach();
		channel.reset();
		datagrams.reset();
		connection.reset();
	}
};

// Lets connections end in peace: none of it holds up the game.
struct Reaper {
	std::mutex mutex;
	std::condition_variable wake;
	std::vector<std::shared_ptr<Peer::Core>> closing;
	std::thread thread;
	bool running = false, stop = false;

	static Reaper& Get() {
		static Reaper* reaper = new Reaper;  // (never destroyed: Shutdown ends it)
		return *reaper;
	}

	void Take(std::shared_ptr<Peer::Core> core) {
		std::lock_guard<std::mutex> lock(mutex);
		core->until = Clock::now() + kLinger;
		closing.push_back(std::move(core));
		if (!running && !stop) {
			running = true;
			thread = std::thread([this] { Run(); });
		}
		wake.notify_all();
	}

	static bool Over(Peer::Core& core) {
		bool closed, open;
		{
			std::lock_guard<std::mutex> lock(core.shared->mutex);
			closed = core.shared->closed || !core.shared->violation.empty();
			open = core.shared->open;
		}
		if (closed || !open || Clock::now() >= core.until) return true;
		try {
			core.Pump();
			if (!core.closing && core.outbox.empty() && core.channel->bufferedAmount() == 0) {
				core.closing = true;
				core.connection->close();
			}
		} catch (const std::exception&) {
			return true;
		}
		return false;
	}

	void Run() {
		std::unique_lock<std::mutex> lock(mutex);
		for (;;) {
			std::vector<std::shared_ptr<Peer::Core>> over, all = closing;
			lock.unlock();
			for (auto& core : all)
				if (Over(*core)) over.push_back(core);
			all.clear();
			lock.lock();
			for (auto& core : over) closing.erase(std::remove(closing.begin(), closing.end(), core), closing.end());
			lock.unlock();
			over.clear();  // (destroyed here)
			lock.lock();
			if (closing.empty()) {
				if (stop) return;
				wake.wait(lock, [this] { return stop || !closing.empty(); });
			} else {
				wake.wait_for(lock, std::chrono::milliseconds(10));
			}
		}
	}
};

void Shutdown() {
	Reaper& reaper = Reaper::Get();
	{
		std::lock_guard<std::mutex> lock(reaper.mutex);
		reaper.stop = true;
		reaper.wake.notify_all();
	}
	if (reaper.thread.joinable()) reaper.thread.join();
	{
		std::lock_guard<std::mutex> lock(reaper.mutex);
		reaper.running = reaper.stop = false;
	}
	rtc::Cleanup().wait_for(std::chrono::seconds(5));
}

Peer::Peer() : core_(std::make_shared<Core>()) {}

Peer::~Peer() { Close(); }

std::string Peer::Invite(const Settings& settings, const std::string& certificate_pem, const std::string& key_pem) {
	if (!core_ || core_->connection) return "That was begun already.";
	core_->settings = settings;
	core_->host = true;
	command_rtc_relay_only_next(settings.relay_only);
	std::string failed;
	try {
		failed = core_->Make(&certificate_pem, &key_pem);
		if (failed.empty()) {
			core_->MakeChannel();
			core_->connection->setLocalDescription(rtc::Description::Type::Offer);
		}
	} catch (const std::exception&) {
		failed = "The connection cannot be begun.";
	}
	command_rtc_relay_only_next(0);
	return failed;
}

std::string Peer::Answer(const Settings& settings, const uint8_t* offer, size_t size, const uint8_t fingerprint[kFingerprint]) {
	if (!core_ || core_->connection) return "That was begun already.";
	Description read;
	const std::string wrong = Read(offer, size, settings.accept, read);
	if (!wrong.empty() || !read.offer) return "The invitation cannot be read (" + (wrong.empty() ? std::string("it is an answer") : wrong) + ").";
	if (std::memcmp(read.fingerprint, fingerprint, kFingerprint) != 0) return "The invitation is not from the host with that key.";
	if (read.candidates.empty()) return "The invitation has no address that this computer may try.";
	core_->settings = settings;
	core_->completed = true;
	std::memcpy(core_->expected, read.fingerprint, kFingerprint);
	command_rtc_relay_only_next(settings.relay_only);
	command_rtc_patient_next(long(std::min<uint32_t>(settings.patience_ms, 3600000)));
	std::string failed;
	try {
		failed = core_->Make(nullptr, nullptr);
		if (failed.empty()) {
			core_->MakeChannel();
			core_->connection->setRemoteDescription(rtc::Description(ToSdp(read), rtc::Description::Type::Offer));
			core_->connection->setLocalDescription(rtc::Description::Type::Answer);
		}
	} catch (const std::exception&) {
		failed = "The connection cannot be begun.";
	}
	command_rtc_relay_only_next(0);
	command_rtc_patient_next(0);
	return failed;
}

std::string Peer::Complete(const uint8_t* answer, size_t size) {
	if (!core_ || !core_->host || core_->completed || core_->own.empty()) return "There is no such invitation.";
	Description read;
	const std::string wrong = Read(answer, size, core_->settings.accept, read);
	if (!wrong.empty() || read.offer) return "The answer cannot be read (" + (wrong.empty() ? std::string("it is an invitation") : wrong) + ").";
	if (read.candidates.empty()) return "The answer has no address that this computer may try.";
	core_->completed = true;
	std::memcpy(core_->expected, read.fingerprint, kFingerprint);
	try {
		core_->connection->setRemoteDescription(rtc::Description(ToSdp(read), rtc::Description::Type::Answer));
	} catch (const std::exception&) {
		return "The answer cannot be used.";
	}
	return "";
}

std::vector<uint8_t> Peer::Own() const { return core_ ? core_->own : std::vector<uint8_t>(); }

State Peer::Poll() {
	if (!core_) return State::Closed;
	Core& core = *core_;
	if (!core.connection) return State::Idle;
	bool open, closed;
	std::string violation;
	{
		std::lock_guard<std::mutex> lock(core.shared->mutex);
		open = core.shared->open;
		// (what came before the end is read first)
		closed = core.shared->closed && core.shared->frames.empty();
		violation = core.shared->violation;
	}
	if (!violation.empty() || closed) {
		reason_ = !violation.empty() ? violation : "";
		Close();
		return State::Closed;
	}
	if (core.own.empty()) {
		try {
			core.Describe();
		} catch (const std::exception&) {
			core.own_failed = true;
		}
		if (core.own_failed) {
			reason_ = core.settings.relay_only ? "No relay answered: there is no address to give." : "There is no address to give: allow the local network's, or name a server.";
			Close();
			return State::Closed;
		}
		if (core.own.empty()) return State::Gathering;
	}
	if (!open) return core.completed ? State::Connecting : State::Waiting;
	if (!core.checked) {
		// (once more than DTLS has: the certificate is the one that was said)
		uint8_t shown[kFingerprint] = {};
		const auto fingerprint = core.connection->remoteFingerprint();
		if (fingerprint.algorithm != rtc::CertificateFingerprint::Algorithm::Sha256 || !ReadFingerprint(fingerprint.value, shown) || std::memcmp(shown, core.expected, kFingerprint) != 0) {
			reason_ = "The connection is not with whom it should be.";
			Close();
			return State::Closed;
		}
		core.checked = true;
		if (!core.host) core.window = kHostsWindow;
	}
	try {
		core.Widen();
		core.Pump();
	} catch (const std::exception&) {
		// (that it is gone is seen when all has been read)
	}
	return State::Open;
}

const std::string& Peer::Reason() const { return reason_; }

Peer::Sent Peer::Send(const uint8_t* data, size_t size) {
	if (!core_ || !core_->connection || size == 0 || size > kMaxMessage) return Sent::No;
	if (core_->unsent + size > kMaxUnsent) return Sent::TooMuch;
	core_->outbox.emplace_back(data, data + size);
	core_->unsent += size;
	if (core_->checked) {
		try {
			core_->Pump();
		} catch (const std::exception&) {
			return Sent::No;
		}
	}
	return Sent::Yes;
}

std::vector<std::vector<uint8_t>> Peer::Receive(size_t most_bytes, size_t most_messages, size_t largest) {
	std::vector<std::vector<uint8_t>> out;
	if (!core_ || !core_->checked) return out;
	Core& core = *core_;
	const char* wrong = nullptr;
	size_t bytes = 0;
	while (out.size() < most_messages && bytes < most_bytes) {
		rtc::binary frame;
		{
			std::lock_guard<std::mutex> lock(core.shared->mutex);
			if (core.shared->frames.empty()) break;
			frame = std::move(core.shared->frames.front());
			core.shared->frames.pop_front();
			core.shared->queued -= frame.size() + kFrameCost;
		}
		core.consumed += frame.size() + kFrameCost;
		const uint8_t type = uint8_t(frame[0]);
		size_t at = 1;
		if (type & kFirst) {
			if (frame.size() < 5 || core.partial_wanted != 0) wrong = "It sent something that is no message.";
			else {
				for (; at < 5; ++at) core.partial_wanted = core.partial_wanted << 8 | size_t(frame[at]);
				if (core.partial_wanted < 1 || core.partial_wanted > std::min(largest, kMaxMessage)) wrong = "It sent something that is no message.";
			}
		} else if (core.partial_wanted == 0) {
			wrong = "It sent something that is no message.";
		}
		const size_t piece = frame.size() - at;
		// (a piece says something, and only the last may be short)
		if (wrong == nullptr && (piece == 0 || core.partial.size() + piece > core.partial_wanted || bool(type & kLast) != (core.partial.size() + piece == core.partial_wanted) || (!(type & kLast) && piece != kPiece))) wrong = "It sent something that is no message.";
		if (wrong != nullptr) break;
		const auto* from = reinterpret_cast<const uint8_t*>(frame.data());
		core.partial.insert(core.partial.end(), from + at, from + frame.size());
		bytes += piece;
		if (type & kLast) {
			out.push_back(std::move(core.partial));
			core.partial.clear();
			core.partial_wanted = 0;
		}
	}
	if (wrong != nullptr) {
		std::lock_guard<std::mutex> lock(core.shared->mutex);
		core.shared->Violate(wrong);
		return out;
	}
	try {
		if (core.channel->isOpen()) core.Widen();
	} catch (const std::exception&) {
	}
	return out;
}

bool Peer::SendDatagram(const uint8_t* data, size_t size) {
	if (!core_ || !core_->checked || !core_->datagrams || size == 0 || size > kMaxDatagram) return false;
	try {
		// (a line that cannot take them now: lost, as on the way)
		if (!core_->datagrams->isOpen() || core_->datagrams->bufferedAmount() > kDatagramsQueued) return false;
		return core_->datagrams->send(reinterpret_cast<const std::byte*>(data), size);
	} catch (const std::exception&) {
		return false;
	}
}

std::vector<std::vector<uint8_t>> Peer::ReceiveDatagrams(size_t most) {
	std::vector<std::vector<uint8_t>> out;
	if (!core_ || !core_->checked) return out;
	std::lock_guard<std::mutex> lock(core_->shared->mutex);
	while (out.size() < most && !core_->shared->datagrams.empty()) {
		rtc::binary& one = core_->shared->datagrams.front();
		core_->shared->datagram_bytes -= one.size();
		const auto* from = reinterpret_cast<const uint8_t*>(one.data());
		out.emplace_back(from, from + one.size());
		core_->shared->datagrams.pop_front();
	}
	return out;
}

uint64_t Peer::DatagramsDropped() const {
	if (!core_) return 0;
	std::lock_guard<std::mutex> lock(core_->shared->mutex);
	return core_->shared->datagrams_dropped;
}

void Peer::Trust() {
	if (!core_ || !core_->host) return;
	core_->window = kTrustedWindow;
}

void Peer::Close() {
	if (!core_) return;
	if (core_->connection) Reaper::Get().Take(std::move(core_));
	core_.reset();
}

std::string Peer::RemoteAddress() const {
	rtc::Candidate local, remote;
	if (!core_ || !core_->connection || !core_->connection->getSelectedCandidatePair(&local, &remote)) return "";
	Candidate read;
	return ReadOwnCandidate(remote.candidate(), read) ? AddressText(read) : "";
}

std::string Peer::Way() const {
	rtc::Candidate local, remote;
	if (!core_ || !core_->connection || !core_->connection->getSelectedCandidatePair(&local, &remote)) return "";
	Candidate read;
	if (local.type() == rtc::Candidate::Type::Relayed || remote.type() == rtc::Candidate::Type::Relayed || core_->settings.relay_only) return "relayed";
	return ReadOwnCandidate(remote.candidate(), read) && ScopeOf(read) != Scope::Public ? "lan" : "direct";
}

uint64_t Peer::Received() const {
	if (!core_) return 0;
	std::lock_guard<std::mutex> lock(core_->shared->mutex);
	return core_->shared->bytes;
}
uint64_t Peer::SentBytes() const { return core_ ? core_->sent_bytes : 0; }
size_t Peer::Unsent() const { return core_ ? core_->unsent : 0; }
size_t Peer::Queued() const {
	if (!core_) return 0;
	std::lock_guard<std::mutex> lock(core_->shared->mutex);
	return core_->shared->queued + core_->partial.size();
}

}  // namespace net_rtc
