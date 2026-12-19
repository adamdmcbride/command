// The Godot classes of the internet transport: CommandRtcPeer (one connection),
// CommandRtcEnvelope (what goes through an introduction server) and
// CommandRtcPortMapper. See sim/net_rtc/include/net_rtc. A build without the sources
// has the classes, and they say that they are not available.
#include <algorithm>

#include <godot_cpp/classes/ref_counted.hpp>
#include <godot_cpp/core/class_db.hpp>
#include <godot_cpp/godot.hpp>
#include <godot_cpp/variant/array.hpp>
#include <godot_cpp/variant/dictionary.hpp>
#include <godot_cpp/variant/packed_byte_array.hpp>
#include <godot_cpp/variant/string.hpp>

#ifdef NET_RTC_AVAILABLE
#include "net_rtc/envelope.h"
#include "net_rtc/peer.h"
#include "net_rtc/port_mapper.h"
#endif

namespace godot {

namespace {

[[maybe_unused]] constexpr const char* kMissing = "This build of the game has no internet transport.";

#ifdef NET_RTC_AVAILABLE
PackedByteArray Packed(const std::vector<uint8_t>& bytes) {
	PackedByteArray out;
	out.resize(int64_t(bytes.size()));
	if (!bytes.empty()) memcpy(out.ptrw(), bytes.data(), bytes.size());
	return out;
}
std::string Text(const Variant& value) { return std::string(String(value).utf8().get_data()); }
String Said(const std::string& text) { return String::utf8(text.c_str()); }

net_rtc::Settings Read(const Dictionary& from) {
	net_rtc::Settings out;
	const Array servers = from.get("servers", Array());
	for (int64_t index = 0; index < servers.size() && index <= int64_t(net_rtc::kMaxServers); ++index) {
		const Dictionary server = servers[index];
		out.servers.push_back({bool(server.get("relay", false)), Text(server.get("host", "")), uint16_t(int64_t(server.get("port", 0))), Text(server.get("user", "")), Text(server.get("password", ""))});
	}
	out.relay_only = from.get("relay_only", false);
	out.share_local = from.get("share_local", false);
	out.share_loopback = from.get("share_loopback", false);
	out.accept.local = from.get("accept_local", false);
	out.accept.loopback = from.get("accept_loopback", false);
	out.patience_ms = uint32_t(int64_t(from.get("patience_msec", 0)));
	out.bind = Text(from.get("bind", ""));
	return out;
}
#endif

}  // namespace

class CommandRtcPeer : public RefCounted {
	GDCLASS(CommandRtcPeer, RefCounted)

public:
	enum { IDLE = 0, GATHERING = 1, WAITING = 2, CONNECTING = 3, OPEN = 4, CLOSED = 5 };

#ifdef NET_RTC_AVAILABLE
	bool available() const { return true; }
	String invite(const Dictionary& settings, const String& certificate, const String& key) { return Said(peer_.Invite(Read(settings), Text(certificate), Text(key))); }
	String answer(const Dictionary& settings, const PackedByteArray& offer, const PackedByteArray& fingerprint) {
		if (fingerprint.size() != int64_t(net_rtc::kFingerprint)) return "There is no host's key.";
		return Said(peer_.Answer(Read(settings), offer.ptr(), size_t(offer.size()), fingerprint.ptr()));
	}
	String complete(const PackedByteArray& answer) { return Said(peer_.Complete(answer.ptr(), size_t(answer.size()))); }
	PackedByteArray description() const { return Packed(peer_.Own()); }
	int poll() { return int(peer_.Poll()); }
	String reason() const { return Said(peer_.Reason()); }
	// 0: taken; 1: not; 2: too much is waiting
	int send(const PackedByteArray& bytes) { return int(peer_.Send(bytes.ptr(), size_t(bytes.size()))); }
	bool send_datagram(const PackedByteArray& bytes) { return peer_.SendDatagram(bytes.ptr(), size_t(bytes.size())); }
	Array receive_datagrams(int64_t most) {
		Array out;
		for (const auto& datagram : peer_.ReceiveDatagrams(size_t(std::clamp<int64_t>(most, 0, 65536)))) out.push_back(Packed(datagram));
		return out;
	}
	Array receive(int64_t most_bytes, int64_t most_messages, int64_t largest) {
		Array out;
		if (most_bytes < 1 || most_messages < 1) return out;
		for (const auto& message : peer_.Receive(size_t(most_bytes), size_t(most_messages), size_t(largest))) out.push_back(Packed(message));
		return out;
	}
	void trust() { peer_.Trust(); }
	void close() { peer_.Close(); }
	String way() const { return Said(peer_.Way()); }
	String remote_address() const { return Said(peer_.RemoteAddress()); }
	int64_t received() const { return int64_t(peer_.Received()); }
	int64_t sent() const { return int64_t(peer_.SentBytes()); }
	int64_t queued() const { return int64_t(peer_.Queued()); }
	int64_t unsent() const { return int64_t(peer_.Unsent()); }
	// What a description says: {"offer", "fingerprint", "addresses": ["kind address port"]},
	// or {"problem"}.
	Dictionary read(const PackedByteArray& bytes) const {
		Dictionary out;
		net_rtc::Description description;
		const std::string wrong = net_rtc::Read(bytes.ptr(), size_t(bytes.size()), net_rtc::Accept{true, true}, description);
		if (!wrong.empty()) {
			out["problem"] = Said(wrong);
			return out;
		}
		out["offer"] = description.offer;
		out["fingerprint"] = Packed(std::vector<uint8_t>(description.fingerprint, description.fingerprint + net_rtc::kFingerprint));
		Array addresses;
		static const char* const kinds[] = {"host", "reflexive", "relay"};
		for (const auto& candidate : description.candidates) addresses.push_back(String(kinds[int(candidate.kind)]) + " " + Said(net_rtc::AddressText(candidate)) + " " + String::num_int64(candidate.port));
		out["addresses"] = addresses;
		return out;
	}
#else
	bool available() const { return false; }
	String invite(const Dictionary&, const String&, const String&) { return kMissing; }
	String answer(const Dictionary&, const PackedByteArray&, const PackedByteArray&) { return kMissing; }
	String complete(const PackedByteArray&) { return kMissing; }
	PackedByteArray description() const { return PackedByteArray(); }
	int poll() { return CLOSED; }
	String reason() const { return kMissing; }
	int send(const PackedByteArray&) { return 1; }
	bool send_datagram(const PackedByteArray&) { return false; }
	Array receive_datagrams(int64_t) { return Array(); }
	Array receive(int64_t, int64_t, int64_t) { return Array(); }
	void trust() {}
	void close() {}
	String way() const { return String(); }
	String remote_address() const { return String(); }
	int64_t received() const { return 0; }
	int64_t sent() const { return 0; }
	int64_t queued() const { return 0; }
	int64_t unsent() const { return 0; }
	Dictionary read(const PackedByteArray&) const {
		Dictionary out;
		out["problem"] = kMissing;
		return out;
	}
#endif

protected:
	static void _bind_methods() {
		ClassDB::bind_method(D_METHOD("available"), &CommandRtcPeer::available);
		ClassDB::bind_method(D_METHOD("invite", "settings", "certificate", "key"), &CommandRtcPeer::invite);
		ClassDB::bind_method(D_METHOD("answer", "settings", "offer", "fingerprint"), &CommandRtcPeer::answer);
		ClassDB::bind_method(D_METHOD("complete", "answer"), &CommandRtcPeer::complete);
		ClassDB::bind_method(D_METHOD("description"), &CommandRtcPeer::description);
		ClassDB::bind_method(D_METHOD("poll"), &CommandRtcPeer::poll);
		ClassDB::bind_method(D_METHOD("reason"), &CommandRtcPeer::reason);
		ClassDB::bind_method(D_METHOD("send", "bytes"), &CommandRtcPeer::send);
		ClassDB::bind_method(D_METHOD("receive", "most_bytes", "most_messages", "largest"), &CommandRtcPeer::receive);
		ClassDB::bind_method(D_METHOD("send_datagram", "bytes"), &CommandRtcPeer::send_datagram);
		ClassDB::bind_method(D_METHOD("receive_datagrams", "most"), &CommandRtcPeer::receive_datagrams);
		ClassDB::bind_method(D_METHOD("trust"), &CommandRtcPeer::trust);
		ClassDB::bind_method(D_METHOD("close"), &CommandRtcPeer::close);
		ClassDB::bind_method(D_METHOD("way"), &CommandRtcPeer::way);
		ClassDB::bind_method(D_METHOD("remote_address"), &CommandRtcPeer::remote_address);
		ClassDB::bind_method(D_METHOD("received"), &CommandRtcPeer::received);
		ClassDB::bind_method(D_METHOD("sent"), &CommandRtcPeer::sent);
		ClassDB::bind_method(D_METHOD("queued"), &CommandRtcPeer::queued);
		ClassDB::bind_method(D_METHOD("unsent"), &CommandRtcPeer::unsent);
		ClassDB::bind_method(D_METHOD("read", "description"), &CommandRtcPeer::read);
	}

private:
#ifdef NET_RTC_AVAILABLE
	net_rtc::Peer peer_;
#endif
};

class CommandRtcEnvelope : public RefCounted {
	GDCLASS(CommandRtcEnvelope, RefCounted)

public:
#ifdef NET_RTC_AVAILABLE
	// The public key, empty when it cannot be begun. role: 0 host, 1 guest.
	PackedByteArray start(int role) {
		if ((role != 0 && role != 1) || !envelope_.Start(role == 0 ? net_rtc::Envelope::Role::Host : net_rtc::Envelope::Role::Guest)) return PackedByteArray();
		return Packed(std::vector<uint8_t>(envelope_.Public(), envelope_.Public() + net_rtc::Envelope::kPublic));
	}
	bool derive(const PackedByteArray& peer, const PackedByteArray& context) { return envelope_.Derive(peer.ptr(), size_t(peer.size()), context.ptr(), size_t(context.size())); }
	PackedByteArray seal(const PackedByteArray& plain) {
		std::vector<uint8_t> out;
		return envelope_.Seal(plain.ptr(), size_t(plain.size()), out) ? Packed(out) : PackedByteArray();
	}
	PackedByteArray open(const PackedByteArray& sealed) {
		std::vector<uint8_t> out;
		return envelope_.Open(sealed.ptr(), size_t(sealed.size()), out) ? Packed(out) : PackedByteArray();
	}
#else
	PackedByteArray start(int) { return PackedByteArray(); }
	bool derive(const PackedByteArray&, const PackedByteArray&) { return false; }
	PackedByteArray seal(const PackedByteArray&) { return PackedByteArray(); }
	PackedByteArray open(const PackedByteArray&) { return PackedByteArray(); }
#endif

protected:
	static void _bind_methods() {
		ClassDB::bind_method(D_METHOD("start", "role"), &CommandRtcEnvelope::start);
		ClassDB::bind_method(D_METHOD("derive", "peer", "context"), &CommandRtcEnvelope::derive);
		ClassDB::bind_method(D_METHOD("seal", "plain"), &CommandRtcEnvelope::seal);
		ClassDB::bind_method(D_METHOD("open", "sealed"), &CommandRtcEnvelope::open);
	}

private:
#ifdef NET_RTC_AVAILABLE
	net_rtc::Envelope envelope_;
#endif
};

class CommandRtcPortMapper : public RefCounted {
	GDCLASS(CommandRtcPortMapper, RefCounted)

public:
	enum { OFF = 0, ASKING = 1, MAPPED = 2, FAILED = 3, STOPPING = 4 };

#ifdef NET_RTC_AVAILABLE
	String start(int64_t port, bool udp) { return port < 1 || port > 65535 ? String("There is no port to open.") : Said(net_rtc::PortMapper::Get().Start(uint16_t(port), udp)); }
	// {"state", "address", "port", "how", "problem"}
	Dictionary poll() const {
		const auto status = net_rtc::PortMapper::Get().Poll();
		Dictionary out;
		out["state"] = int64_t(status.state);
		out["address"] = Said(status.address);
		out["port"] = int64_t(status.port);
		out["how"] = Said(status.how);
		out["problem"] = Said(status.problem);
		return out;
	}
	void stop() { net_rtc::PortMapper::Get().Stop(); }
	// (tests) on this computer only
	bool use_test_gateway(const String& address, int64_t pcp_port, int64_t ssdp_port) {
		return address == String("127.0.0.1") && net_rtc::PortMapper::UseGateway("127.0.0.1", uint16_t(pcp_port), uint16_t(ssdp_port));
	}
#else
	String start(int64_t, bool) { return kMissing; }
	Dictionary poll() const { return Dictionary(); }
	void stop() {}
	bool use_test_gateway(const String&, int64_t, int64_t) { return false; }
#endif

protected:
	static void _bind_methods() {
		ClassDB::bind_method(D_METHOD("start", "port", "udp"), &CommandRtcPortMapper::start);
		ClassDB::bind_method(D_METHOD("poll"), &CommandRtcPortMapper::poll);
		ClassDB::bind_method(D_METHOD("stop"), &CommandRtcPortMapper::stop);
		ClassDB::bind_method(D_METHOD("use_test_gateway", "address", "pcp_port", "ssdp_port"), &CommandRtcPortMapper::use_test_gateway);
	}
};

}  // namespace godot

using namespace godot;

namespace {

void initialize_commandrtc_module(ModuleInitializationLevel level) {
	if (level != MODULE_INITIALIZATION_LEVEL_SCENE) return;
	ClassDB::register_class<CommandRtcPeer>();
	ClassDB::register_class<CommandRtcEnvelope>();
	ClassDB::register_class<CommandRtcPortMapper>();
}

void uninitialize_commandrtc_module(ModuleInitializationLevel level) {
	if (level != MODULE_INITIALIZATION_LEVEL_SCENE) return;
#ifdef NET_RTC_AVAILABLE
	// what was opened in the router is taken back, and no thread stays
	net_rtc::PortMapper::Get().StopAndWait(10000);
	net_rtc::Shutdown();
#endif
}

}  // namespace

extern "C" {

GDExtensionBool GDE_EXPORT commandrtc_library_init(GDExtensionInterfaceGetProcAddress get_proc_address, GDExtensionClassLibraryPtr library, GDExtensionInitialization* initialization) {
	GDExtensionBinding::InitObject init_object(get_proc_address, library, initialization);
	init_object.register_initializer(initialize_commandrtc_module);
	init_object.register_terminator(uninitialize_commandrtc_module);
	init_object.set_minimum_library_initialization_level(MODULE_INITIALIZATION_LEVEL_SCENE);
	return init_object.init();
}

}
