// Userspace lifetime contract. Feed independently SHA-256 checked power4 traces.
// Does not alter kernel control flow or simulate DMA, IRQ delivery or MMIO.
#include <algorithm>
#include <array>
#include <fstream>
#include <iostream>
#include <set>
#include <sstream>
#include <stdexcept>
#include <string>

using std::string;
static void require(bool ok, const string &why) {
    if (!ok)
        throw std::runtime_error(why);
}

enum class Step { close_admission, finish_fences, join_irq, stop_dma, last_mapping, count };
class Lifetime {
    static constexpr unsigned all = (1u << static_cast<unsigned>(Step::count)) - 1;
    unsigned complete = 0;
    bool released = false;
    string first_error;

  public:
    void fail(const string &error) {
        require(!error.empty() && !released, "late or empty failure");
        if (first_error.empty())
            first_error = error;
        complete = 0; // No earlier stop acknowledgement survives a fault.
    }

    bool may_submit() const { return first_error.empty() && !released && complete == 0; }
    const string &fault() const { return first_error; }
    bool may_disable_clock() const {
        return first_error.empty() && !released &&
               (complete & (1u << static_cast<unsigned>(Step::stop_dma)));
    }

    // Stop acknowledgements are scoped to an admission-closed, serialized teardown.
    bool acknowledge(Step step) {
        if (released || !first_error.empty() || step == Step::count)
            return false;
        const auto bit = 1u << static_cast<unsigned>(step);
        if (step != Step::close_admission && !(complete & 1u))
            return false;
        if (complete & bit)
            return false;
        complete |= bit;
        return true;
    }
    bool release_pair() {
        if (released || !first_error.empty() || complete != all)
            return false;
        released = true; // Table and scratch share one release decision.
        return true;
    }
};

static void schedule_tests() {
    std::array<Step, 5> steps{Step::close_admission, Step::finish_fences, Step::join_irq,
                              Step::stop_dma, Step::last_mapping};
    unsigned permutations = 0, valid = 0;
    do {
        Lifetime clean;
        bool ordered = true;
        for (auto step : steps) {
            require(!clean.release_pair(), "early free");
            ordered &= clean.acknowledge(step);
        }
        require(clean.release_pair() == ordered, "wrong lifetime verdict");
        require(!clean.release_pair(), "double free");
        valid += ordered;
        for (unsigned split = 0; split <= steps.size(); ++split) {
            Lifetime fault;
            for (unsigned i = 0; i < split; ++i)
                fault.acknowledge(steps[i]);
            fault.fail("timeout");
            fault.fail("second");
            for (auto step : steps)
                require(!fault.acknowledge(step), "stale ack");
            require(!fault.release_pair() && !fault.may_submit() && !fault.may_disable_clock() &&
                        fault.fault() == "timeout",
                    "fault was cleared");
        }
        ++permutations;
    } while (std::next_permutation(steps.begin(), steps.end()));
    require(permutations == 120 && valid == 24, "incomplete schedules");
}

static bool contains(const std::set<string> &names, const string &key) {
    return names.count(key) != 0;
}

static void replay(std::istream &in) {
    const std::set<string> init{"mmuc", "tlb", "sms_reset", "reset_control"};
    const std::set<string> idle{"tmu", "l2", "gmp"};
    const std::set<string> pm{"busy", "sms_down"};
    const std::set<string> restart{"irq_reset", "irq_on",   "irq_cores_zero", "perf_on",
                                   "publish",   "resubmit", "start"};
    std::set<string> unique;
    std::array<int, 3> blocked{}, controls{};
    for (string line; std::getline(in, line);) {
        std::istringstream row(line);
        string variant, route, fault, extra;
        require(bool(row >> variant >> route >> fault >> extra), "short row");
        const int v = variant == "r26" ? 0 : variant == "off" ? 1 : variant == "on" ? 2 : -1;
        require(v >= 0 && unique.insert(variant + " " + route + " " + fault + " " + extra).second,
                "duplicate or bad variant");
        const bool reset = contains(init, fault);
        const bool suspend = route == "suspend" && contains(idle, fault);
        const bool teardown = (route == "remove" && contains(pm, fault)) ||
                              (route == "probe" && fault == "publish" && contains(pm, extra));
        const string trigger = teardown && route == "probe" ? extra : fault;
        Lifetime lifetime;
        bool exposed = false;
        string prev;
        for (string event; row >> event; prev = event) {
            if (event == "FAIL" && prev == trigger && (reset || suspend || teardown))
                lifetime.fail(trigger);
            if (lifetime.fault().empty())
                continue;
            if (reset && contains(restart, event)) {
                require(!lifetime.may_submit(), "restart after fault");
                exposed = true;
            }
            if (suspend && (event == "clock_off" || event == "rc=0")) {
                require(!lifetime.may_disable_clock(), "clock gated after timeout");
                exposed = true;
            }
            if (teardown && (event == "free_pt" || event == "free_scratch")) {
                require(!lifetime.release_pair(), "unsafe release");
                exposed = true;
            }
        }
        require(prev.rfind("rc=", 0) == 0, "missing terminal result");
        require(exposed == (reset || suspend || teardown), "baseline mismatch " + line);
        if (exposed) {
            require(lifetime.fault() == trigger && !lifetime.may_submit(), "lost fault");
            ++blocked[v];
        } else
            ++controls[v];
    }
    for (int i = 0; i < 3; ++i)
        require(controls[i] == 10 && blocked[i] == 19, "incomplete matrix");
}
int main(int argc, char **argv) try {
    require(argc == 2, "expected pinned traces.txt");
    std::ifstream input(argv[1]);
    require(bool(input), "missing traces");
    replay(input);
    schedule_tests();
    std::cout << "MODEL_OK 87 historical rows, 57 observed failures, 120 teardown orders, 720 "
                 "fault placements. Kernel unchanged. Physical HOLD.\n";
} catch (const std::exception &e) {
    std::cerr << "REFUSED " << e.what() << '\n';
    return 1;
}
