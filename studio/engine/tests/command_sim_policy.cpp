// Standalone C++17 regression. No Godot, process access or DLL loads.
#include "../command_sim_policy.h"
#include <cstdio>
#include <cstdlib>
#include <initializer_list>

using namespace CommandSimPolicy;

namespace {
int count = 0;
void check(bool condition) {
	++count;
	if (!condition) {
		std::fprintf(stderr, "CommandSim case %d failed\n", count);
		std::exit(1);
	}
}

constexpr Text dll_hash = "0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef";
constexpr Text pack_hash = "abcdef0123456789abcdef0123456789abcdef0123456789abcdef0123456789";
constexpr Text x64 = "commandsim_gdextension.windows.x86_64.dll";
constexpr Text arm = "commandsim_gdextension.windows.arm64.dll";
constexpr Approval direct{ Role::STANDALONE, "x86_64", dll_hash, pack_hash };

bool argv_ok(bool standalone, std::initializer_list<Text> args) {
	PackArguments policy(standalone);
	for (auto arg : args) policy.add(arg, arg == "C:/App/Command.pck");
	return policy.valid();
}

struct Fixture {
	Text exe = "Command.exe", arch = "x86_64", sibling = x64;
	Text dll = dll_hash, pack = pack_hash, descriptor_hash = descriptor_sha;
	bool candidate = true, redirected = false, preload = false, bin = false, cwd = true;
	bool mapped = true, open = true, can_create = true, only_one = true;
	int pins = 0;
	uint32_t pid = 7;
	Player player() const { return CommandSimPolicy::player(exe); }
	bool packed_command() const { return candidate; }
	bool matches_arch(Text value) const { return value == arch; }
	bool main_pack(bool standalone) const { return standalone == (exe == "Command.exe") && !redirected; }
	bool clean_directory(Text leaf) const { return cwd && !bin && !leaf.empty(); }
	bool no_preload() const { return !preload; }
	bool descriptor(Text hash) const { return descriptor_hash == hash; }
	bool pin(Text leaf, Text hash, Text package) {
		++pins;
		return sibling == leaf && hash == dll && package == pack;
	}
	uint32_t process() const { return pid; }
	bool same_directory() const { return cwd && !bin; }
	bool loaded_sibling() const { return mapped && only_one; }
	bool registered() const { return open && can_create; }
};

void refused(Fixture changed, Approval pins = direct) {
	Session session;
	check(!session.prepare(changed, pins));
	Fixture clean;
	check(!session.ready(clean, true)); // No repaired CWD, path or registration can cure failed startup.
}
} // namespace

int main() {
	check(argv_ok(true, {}));
	check(argv_ok(true, { "--gpu-index", "0", "--windowed", "--", "game" }));
	check(argv_ok(false, { "--main-pack", "C:/App/Command.pck", "--gpu-index", "2", "++", "--main-pack" }));
	check(!argv_ok(false, {}));
	check(!argv_ok(false, { "--main-pack" }));
	check(!argv_ok(false, { "--main-pack", "C:/Elsewhere/Command.pck" }));
	check(!argv_ok(true, { "--gpu-index", "--", "--main-pack", "other" }));
	check(!argv_ok(true, { "--main-pack", "C:/App/Command.pck", "--main-pack", "other" }));
	check(!argv_ok(true, { "--gpu-index", "1", "--gpu-index", "2" }));
	check(!argv_ok(true, { "--path", "C:/Elsewhere" }));

	Fixture good;
	Session session;
	check(!session.ready(good, true));
	check(session.prepare(good, direct) && good.pins == 1 && session.ready(good, true));
	check(!session.ready(good, false)); // The explicit library argument is missing.
	for (auto flag : { &Fixture::mapped, &Fixture::open, &Fixture::can_create, &Fixture::only_one, &Fixture::cwd }) {
		Fixture bad;
		bad.*flag = false;
		check(!session.ready(bad, true));
	}
	Fixture wrong;
	wrong.pid = 9;
	check(!session.ready(wrong, true));
	wrong = {};
	wrong.bin = true;
	check(!session.ready(wrong, true));
	refused(wrong);
	refused({}, approved);
	for (auto hash : { Text{}, Text("bad"), dll_hash.substr(1), pack_hash }) {
		refused({}, { Role::STANDALONE, "x86_64", hash, pack_hash });
	}
	refused({}, { Role::LAUNCHER, "x86_64", dll_hash, pack_hash });
	refused({}, { Role::STANDALONE, "arm64", dll_hash, pack_hash });
	for (auto field : { &Fixture::dll, &Fixture::pack, &Fixture::descriptor_hash, &Fixture::sibling }) {
		wrong = {};
		wrong.*field = {};
		refused(wrong);
	}
	wrong = {};
	wrong.preload = true;
	refused(wrong);
	wrong = {};
	wrong.redirected = true;
	refused(wrong);
	wrong = {};
	wrong.cwd = false;
	refused(wrong);
	wrong = {};
	wrong.sibling = arm;
	refused(wrong);
	wrong = {};
	wrong.pid = 0;
	refused(wrong);

	for (auto exe : { "Command.exe.portable.exe", "Command.exe.avx2.exe" }) {
		Fixture launched;
		launched.exe = exe;
		refused(launched);
		check(session.prepare(launched, { Role::LAUNCHER, "x86_64", dll_hash, pack_hash }) && session.ready(launched, true));
	}
	Fixture other;
	other.arch = "arm64";
	other.sibling = arm;
	check(session.prepare(other, { Role::STANDALONE, "arm64", dll_hash, pack_hash }) && session.ready(other, true));
	other.arch = "x86_32";
	refused(other, { Role::STANDALONE, "x86_32", dll_hash, pack_hash });
	other = {};
	other.candidate = false; // Loose project or unrelated pack.
	check(session.prepare(other, approved) && !other.pins && !session.ready(other, true));
	other = {};
	other.exe = "Unrelated.exe";
	check(session.prepare(other, approved) && !other.pins && !session.ready(other, true));
	std::printf("CommandSim %d policy checks passed\n", count);
}
