#pragma once
#include <cstdint>
#include <optional>
#include <string_view>

namespace DozenIdentity {
// Parse the same untrimmed Windows tokens as godot_windows.cpp. Main::setup
// strips edge whitespace and converts malformed indices to zero.
constexpr int32_t raw_gpu_index(int argc, const wchar_t *const *argv) {
    if (!argv || argc < 3 || !argv[0] || !argv[0][0]) return -1;
    int32_t slot = -1;
    bool user = false;
    for (int i = 1; i < argc; ++i) {
        if (!argv[i]) return -1;
        const std::wstring_view raw(argv[i]);
        auto token = raw;
        while (!token.empty() && token.front() <= L' ') token.remove_prefix(1);
        while (!token.empty() && token.back() <= L' ') token.remove_suffix(1);
        if (token == L"--" || token == L"++") {
            user = true;
        } else if (token.find(L"--gpu-index") == 0) {
            if (user || slot != -1 || raw != L"--gpu-index" || ++i == argc || !argv[i]) return -1;
            const std::wstring_view value(argv[i]);
            if (value.size() != 1 || value[0] < L'0' || value[0] > L'3') return -1;
            slot = int32_t(value[0] - L'0');
        }
    }
    return slot;
}
struct Boot { uint64_t low, high; };
struct Adapter { uint32_t vendor, device; uint64_t luid; };
// Missing must never decode as an explicit request for the first adapter.
struct Intent { Boot boot; Adapter target; std::optional<uint32_t> slot{}; };
struct Facts { Boot boot; Adapter physical; std::optional<uint32_t> original_slot{}; uint32_t raw_count; };
struct Grant { Intent intent; uint64_t nonce_low, nonce_high; };

constexpr bool same(Adapter a, Adapter b) {
    return a.vendor == b.vendor && a.device == b.device && a.luid == b.luid;
}
constexpr bool prepare(Intent i, Boot current, int32_t requested) {
    const auto a = i.target;
    const bool supported = (a.vendor == 0x10de && a.device == 0x1b82) ||
            (a.vendor == 0x1002 && a.device == 0x164e) ||
            (a.vendor == 0x8086 && a.device == 0xe20b);
    return supported && a.luid && (current.low || current.high) &&
            current.low == i.boot.low && current.high == i.boot.high &&
            requested >= 0 && i.slot && *i.slot < 4 && uint32_t(requested) == *i.slot;
}
// A second DXGI record sharing either identity makes selection ambiguous.
struct Dxgi {
    unsigned matches = 0;
    bool conflict = false;
    constexpr void observe(Adapter target, Adapter row, bool software) {
        if (row.luid == target.luid || (row.vendor == target.vendor && row.device == target.device)) {
            ++matches;
            conflict |= software || !same(row, target);
        }
    }
};
constexpr bool confirm(Intent i, int32_t requested, Facts f, Dxgi dx) {
    return prepare(i, f.boot, requested) && same(i.target, f.physical) &&
            (f.raw_count == 3 || f.raw_count == 4) && f.original_slot && *f.original_slot < f.raw_count &&
            f.original_slot == i.slot && dx.matches == 1 && !dx.conflict;
}

// One serialized CORE -> SCENE attempt in this child. The broker must also
// consume the authenticated nonce across processes and verify the child handle.
class Attempt {
    enum class State { Fresh, Ready, Spent };
    State state = State::Fresh;
    Grant grant{};
public:
    constexpr Attempt() = default;
    Attempt(const Attempt &) = delete;
    Attempt &operator=(const Attempt &) = delete;

    template<class Receive>
    constexpr bool begin(int32_t requested, Receive receive) {
        const bool fresh = state == State::Fresh;
        state = State::Spent;
        Grant incoming{};
        Boot current{};
        if (!fresh || !receive(incoming, current) || !(incoming.nonce_low || incoming.nonce_high) ||
                !prepare(incoming.intent, current, requested)) return false;
        grant = incoming;
        state = State::Ready;
        return true;
    }
    constexpr Adapter target() const { return grant.intent.target; }

    template<class Consume>
    constexpr bool finish(int32_t requested, Facts facts, Dxgi dx, Consume consume) {
        const bool ready = state == State::Ready;
        state = State::Spent;
        Boot current{};
        if (!ready || !consume(static_cast<const Grant &>(grant), current)) return false;
        facts.boot = current;
        return confirm(grant.intent, requested, facts, dx);
    }
};
} // namespace DozenIdentity
