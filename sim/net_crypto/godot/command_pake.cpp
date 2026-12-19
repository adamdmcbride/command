// The Godot class CommandPake: one side of one proof of a match password (CPace). See
// sim/net_crypto/include/net_crypto/cpace.h. One object for one connection.
#include <godot_cpp/classes/ref_counted.hpp>
#include <godot_cpp/core/class_db.hpp>
#include <godot_cpp/godot.hpp>
#include <godot_cpp/variant/packed_byte_array.hpp>
#include <godot_cpp/variant/string.hpp>

#include <vector>

#include "net_crypto/cpace.h"
#include "net_crypto/opaque_string.h"

namespace godot {

class CommandPake : public RefCounted {
	GDCLASS(CommandPake, RefCounted)

public:
	enum { HOST = 0, GUEST = 1 };

	// Whether this build can prove passwords at all.
	bool available() const {
#ifdef NET_CRYPTO_AVAILABLE
		return true;
#else
		return false;
#endif
	}

	String suite() const { return available() ? String(net_crypto::kSuite) : String(); }

	// 0: can be a password; 1: empty; 2: too long; 3: has a character that cannot be in one.
	int password_fault(const String& password) const {
		std::vector<uint8_t> bytes;
		const int fault = int(Prepare(password, bytes));
		Clear(bytes);
		return fault;
	}

	// (tests) The bytes that are proved.
	PackedByteArray password_bytes(const String& password) const {
		std::vector<uint8_t> bytes;
		Prepare(password, bytes);
		PackedByteArray out = Packed(bytes.data(), bytes.size());
		Clear(bytes);
		return out;
	}

	bool start(int role, const String& password, const PackedByteArray& sid, const PackedByteArray& ci, const PackedByteArray& ad) {
#ifdef NET_CRYPTO_AVAILABLE
		std::vector<uint8_t> bytes;
		bool good = (role == HOST || role == GUEST) && Prepare(password, bytes) == net_crypto::PasswordFault::None;
		good = good && pake_.Start(role == HOST ? net_crypto::Cpace::Role::Host : net_crypto::Cpace::Role::Guest, {bytes.data(), bytes.size()}, Of(sid), Of(ci), Of(ad));
		Clear(bytes);
		return good;
#else
		return false;
#endif
	}

	PackedByteArray message() const {
#ifdef NET_CRYPTO_AVAILABLE
		const net_crypto::Bytes bytes = pake_.Message();
		return Packed(bytes.data, bytes.size);
#else
		return PackedByteArray();
#endif
	}

	bool finish(const PackedByteArray& peer, const PackedByteArray& peer_ad) {
#ifdef NET_CRYPTO_AVAILABLE
		return pake_.Finish(Of(peer), Of(peer_ad));
#else
		return false;
#endif
	}

	bool check(const PackedByteArray& peer_tag) {
#ifdef NET_CRYPTO_AVAILABLE
		return pake_.Check(Of(peer_tag));
#else
		return false;
#endif
	}

	PackedByteArray tag() const {
#ifdef NET_CRYPTO_AVAILABLE
		uint8_t out[net_crypto::kTagBytes];
		if (pake_.Tag(out)) return Packed(out, sizeof out);
#endif
		return PackedByteArray();
	}

	void wipe() {
#ifdef NET_CRYPTO_AVAILABLE
		pake_.Wipe();
#endif
	}

protected:
	static void _bind_methods() {
		ClassDB::bind_method(D_METHOD("available"), &CommandPake::available);
		ClassDB::bind_method(D_METHOD("suite"), &CommandPake::suite);
		ClassDB::bind_method(D_METHOD("password_fault", "password"), &CommandPake::password_fault);
		ClassDB::bind_method(D_METHOD("password_bytes", "password"), &CommandPake::password_bytes);
		ClassDB::bind_method(D_METHOD("start", "role", "password", "sid", "ci", "ad"), &CommandPake::start);
		ClassDB::bind_method(D_METHOD("message"), &CommandPake::message);
		ClassDB::bind_method(D_METHOD("finish", "peer", "peer_ad"), &CommandPake::finish);
		ClassDB::bind_method(D_METHOD("check", "peer_tag"), &CommandPake::check);
		ClassDB::bind_method(D_METHOD("tag"), &CommandPake::tag);
		ClassDB::bind_method(D_METHOD("wipe"), &CommandPake::wipe);
		ClassDB::bind_integer_constant(get_class_static(), "", "HOST", HOST);
		ClassDB::bind_integer_constant(get_class_static(), "", "GUEST", GUEST);
	}

private:
#ifdef NET_CRYPTO_AVAILABLE
	net_crypto::Cpace pake_;
#endif

	static net_crypto::PasswordFault Prepare(const String& password, std::vector<uint8_t>& out) {
		return net_crypto::PreparePassword(password.ptr(), size_t(password.length()), out);
	}
	static void Clear(std::vector<uint8_t>& bytes) {
		volatile uint8_t* at = bytes.data();
		for (size_t index = 0; index < bytes.size(); ++index) at[index] = 0;
		bytes.clear();
	}
	static net_crypto::Bytes Of(const PackedByteArray& bytes) { return {bytes.ptr(), size_t(bytes.size())}; }
	static PackedByteArray Packed(const uint8_t* data, size_t size) {
		PackedByteArray out;
		out.resize(int64_t(size));
		for (size_t index = 0; index < size; ++index) out.ptrw()[index] = data[index];
		return out;
	}
};

}  // namespace godot

using namespace godot;

namespace {

void initialize_commandnet_module(ModuleInitializationLevel level) {
	if (level == MODULE_INITIALIZATION_LEVEL_SCENE) ClassDB::register_class<CommandPake>();
}

void uninitialize_commandnet_module(ModuleInitializationLevel) {}

}  // namespace

extern "C" {

GDExtensionBool GDE_EXPORT commandnet_library_init(GDExtensionInterfaceGetProcAddress get_proc_address, GDExtensionClassLibraryPtr library, GDExtensionInitialization* initialization) {
	GDExtensionBinding::InitObject init_object(get_proc_address, library, initialization);
	init_object.register_initializer(initialize_commandnet_module);
	init_object.register_terminator(uninitialize_commandnet_module);
	init_object.set_minimum_library_initialization_level(MODULE_INITIALIZATION_LEVEL_SCENE);
	return init_object.init();
}

}
