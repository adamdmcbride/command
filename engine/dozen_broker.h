#pragma once
#include "dozen_identity.h"
#include <mutex>
#include <set>
#include <utility>
#ifdef _WIN32
#include <windows.h>
#endif

// Supervisor only. This does not implement the child's receive_child_grant or
// consume_child_grant. Neither messages nor the environment supply observations.
namespace DozenIdentity {
struct Child {
    uint32_t pid;
    uint64_t created; // raw creation FILETIME, never rounded or converted to seconds
    bool matches(Child other) const {
        return pid && created && pid == other.pid && created == other.created;
    }
};

#ifdef _WIN32
// The supervisor must retain the original child handle. The second handle must
// independently identify the authenticated transport peer. A PID in a message
// or a PID opened after the original handle was released cannot substitute.
inline Child live_child(HANDLE process) {
    FILETIME start{}, end{}, kernel{}, user{};
    if (!process || process == INVALID_HANDLE_VALUE) return {};
    const DWORD pid = GetProcessId(process);
    if (!pid || !GetProcessTimes(process, &start, &end, &kernel, &user) ||
            WaitForSingleObject(process, 0) != WAIT_TIMEOUT) return {};
    return {pid, (uint64_t(start.dwHighDateTime) << 32) | start.dwLowDateTime};
}

class WindowsObservations {
public:
    virtual ~WindowsObservations() = default;
    virtual HANDLE retained_process() const = 0;
    virtual HANDLE authenticated_peer() const = 0;
    virtual Boot current_boot() const = 0;
    Child child() const { return live_child(retained_process()); }
    Child peer() const { return live_child(authenticated_peer()); }
    uint64_t now_ms() const { return GetTickCount64(); }
};
#endif

// One instance per supervisor lifetime, one outstanding launch at a time.
// Only the trusted supervisor can issue, using its own random nonce and a
// deadline on its monotonic clock. Keep the ledger across child processes.
// Provider methods must be local bounded queries and must not reenter the broker.
template<class Observations>
class GrantBroker {
    enum class Stage { Idle, Issued, Delivered };
    Stage stage = Stage::Idle;
    std::mutex gate;
    Observations &source;
    std::set<std::pair<uint64_t, uint64_t>> nonces;
    std::set<std::pair<uint32_t, uint64_t>> children;
    Grant expected{};
    Child bound{};
    uint64_t last = 0, deadline = 0;

    bool fresh(Boot &boot) {
        boot = source.current_boot();
        const uint64_t now = source.now_ms();
        if (now < last) return false;
        last = now;
        return now < deadline && boot.low == expected.intent.boot.low &&
                boot.high == expected.intent.boot.high;
    }
    bool advance(Stage required, Boot &boot) {
        const auto previous = stage;
        stage = Stage::Idle; // denial and duplicate calls also retire this attempt
        return previous == required && bound.matches(source.child()) &&
                bound.matches(source.peer()) && fresh(boot);
    }
public:
    explicit GrantBroker(Observations &provider) : source(provider) {}
    bool issue(Grant grant, uint64_t expires_ms) {
        std::lock_guard<std::mutex> lock(gate);
        if (stage != Stage::Idle || !(grant.nonce_low || grant.nonce_high) ||
                !grant.intent.slot || *grant.intent.slot >= 4) return false;
        expected = grant;
        deadline = expires_ms;
        bound = source.child();
        Boot boot{};
        if (!bound.matches(bound) || !fresh(boot) ||
                !prepare(grant.intent, boot, int32_t(*grant.intent.slot)) ||
                !nonces.emplace(grant.nonce_low, grant.nonce_high).second ||
                !children.emplace(bound.pid, bound.created).second) return false;
        stage = Stage::Issued;
        return true;
    }
    bool receive(Grant &out, Boot &boot) {
        std::lock_guard<std::mutex> lock(gate);
        out = {};
        boot = {};
        Boot current{};
        if (!advance(Stage::Issued, current)) return false;
        stage = Stage::Delivered;
        out = expected;
        boot = current;
        return true;
    }
    bool consume(const Grant &seen, Boot &boot) {
        std::lock_guard<std::mutex> lock(gate);
        boot = {};
        Boot current{};
        if (!advance(Stage::Delivered, current) ||
                seen.nonce_low != expected.nonce_low || seen.nonce_high != expected.nonce_high ||
                seen.intent.boot.low != current.low || seen.intent.boot.high != current.high ||
                !same(seen.intent.target, expected.intent.target) ||
                seen.intent.slot != expected.intent.slot) return false;
        boot = current;
        return true;
    }
    void cancel() {
        std::lock_guard<std::mutex> lock(gate);
        stage = Stage::Idle;
    }
};
} // namespace DozenIdentity
