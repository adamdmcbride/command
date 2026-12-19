#include "../dozen_broker.h"
#include <atomic>
#include <cstdlib>
#include <thread>
using namespace DozenIdentity;

#ifdef _WIN32
template class DozenIdentity::GrantBroker<WindowsObservations>;
#endif

namespace {
constexpr Boot boot{4, 9};
constexpr Adapter gpu{0x10de, 0x1b82, 0x100000023};
constexpr Grant grant{{boot, gpu, 0}, 11, 17};
struct Source {
    Child process{300, 0x1234567800000001};
    Child remote = process;
    Boot id = boot;
    uint64_t tick = 10;
    Child child() const { return process; }
    Child peer() const { return remote; }
    Boot current_boot() const { return id; }
    uint64_t now_ms() const { return tick; }
};
void check(bool result) { if (!result) std::abort(); }
template<class Mutate>
void refuse(Mutate mutate) {
    Source s;
    GrantBroker<Source> ledger(s);
    Grant sent{};
    Boot current{};
    check(ledger.issue(grant, 20) && ledger.receive(sent, current));
    mutate(s, sent);
    check(!ledger.consume(sent, current) && !current.low && !current.high);
    s = Source{};
    check(!ledger.consume(grant, current));
    check(!ledger.issue(grant, 21));
}
}

int main() {
    refuse([](Source &s, Grant &) { ++s.remote.pid; });
    refuse([](Source &s, Grant &) { ++s.process.pid; });
    refuse([](Source &s, Grant &) { s.process.created += 1ULL << 32; });
    refuse([](Source &s, Grant &) { ++s.remote.created; });
    refuse([](Source &s, Grant &) { s.process = {}; });
    refuse([](Source &s, Grant &) { s.remote = {}; });
    refuse([](Source &s, Grant &) { s.tick = 20; });
    refuse([](Source &s, Grant &) { s.tick = 21; });
    refuse([](Source &s, Grant &) { s.tick = 9; });
    refuse([](Source &s, Grant &) { ++s.id.low; });
    refuse([](Source &, Grant &g) { ++g.intent.boot.high; });
    refuse([](Source &, Grant &g) { ++g.intent.target.luid; });
    refuse([](Source &, Grant &g) { ++g.intent.target.device; });
    refuse([](Source &, Grant &g) { ++g.intent.target.vendor; });
    refuse([](Source &, Grant &g) { g.intent.slot = {}; });
    refuse([](Source &, Grant &g) { g.intent.slot = 1; });
    refuse([](Source &, Grant &g) { ++g.nonce_high; });
    refuse([](Source &, Grant &g) { ++g.nonce_low; });

    Source s;
    GrantBroker<Source> ledger(s);
    Boot current{};
    Grant sent{}, next=grant;
    check(!ledger.issue(grant,10));
    check(ledger.issue(grant,20));
    check(!ledger.issue(grant,20));
    ++s.remote.created;
    check(!ledger.receive(sent,current));
    s = Source{};
    ++next.nonce_low;
    check(!ledger.issue(next,20)); // same child
    s.remote.created = ++s.process.created;
    check(!ledger.issue(grant,20)); // same nonce with recycled PID
    ++next.nonce_low;
    check(ledger.issue(next,20));
    check(!ledger.consume(next,current) && !ledger.receive(sent,current));
    s.remote.created = ++s.process.created;
    ++next.nonce_low;
    check(ledger.issue(next,20));
    s.tick = 20;
    check(!ledger.receive(sent,current));
    s.remote.created = ++s.process.created;
    ++next.nonce_low;
    check(ledger.issue(next,30));
    ledger.cancel();
    check(!ledger.receive(sent,current));

    s.remote.created = ++s.process.created;
    ++next.nonce_low;
    check(ledger.issue(next,30));
    Attempt attempt;
    Dxgi dx{};
    dx.observe(gpu,gpu,false);
    check(attempt.begin(0,[&](Grant &g,Boot &b){return ledger.receive(g,b);}));
    check(attempt.finish(0,{boot,gpu,0,4},dx,[&](const Grant &g,Boot &b){return ledger.consume(g,b);}));
    check(!ledger.consume(next,current));

    s.remote.created = ++s.process.created;
    ++next.nonce_low;
    check(ledger.issue(next,30) && ledger.receive(sent,current));
    std::atomic<int> won{0};
    auto spend = [&]() { Boot b{}; if (ledger.consume(sent,b)) ++won; };
    std::thread a(spend), b(spend);
    a.join();
    b.join();
    check(won==1);
}
