// SPDX-License-Identifier: MIT
#pragma once
#include <charconv>
#include <cstdint>
#include <cstdio>
#include <optional>
#include <string_view>

namespace reset78 {
using U = std::uint64_t;
struct Sample {
    U client, global_before, attributed, global_after, begin_us, end_us;
};
enum class Stage { before, finished, readback, closed };
inline const char *name(Stage stage) {
    switch(stage) {
    case Stage::before: return "before";
    case Stage::finished: return "finished";
    case Stage::readback: return "readback";
    case Stage::closed: return "final_finish";
    }
    return "unknown";
}
// Private diagnostic clients. Stamp count is fixed by the build.
constexpr unsigned draws = VOTE_STAMPS;
static_assert(draws == 10 || draws == 40);
constexpr unsigned final_index = draws * 3;
class Guard {
    U client = 0, last_us = 0;
    unsigned next = 0;
    bool stopped = false;
public:
    bool accept(unsigned draw, Stage stage, const std::optional<Sample> &s) {
        if(stopped) return false;
        stopped = true;
        if(!s || !s->client || (client && s->client != client) ||
           s->global_before || s->global_after || s->attributed ||
           !s->begin_us || s->begin_us < last_us || s->end_us < s->begin_us)
            return false;
        if(next > final_index || (next == final_index ? draw != draws || stage != Stage::closed :
            draw != 1+next/3 || stage != static_cast<Stage>(next%3))) return false;
        client = s->client;
        last_us = s->end_us;
        ++next;
        stopped = false;
        return true;
    }
    bool complete() const { return !stopped && next == final_index + 1; }
};
inline bool checkpoint(Guard &guard,unsigned draw,Stage stage,const std::optional<Sample> &s) {
    bool ok = guard.accept(draw,stage,s);
    if(s) {
        auto n=[](U x){return static_cast<unsigned long long>(x);};
        if(std::fprintf(stderr,"RESET_CHECK stamp=%u phase=%s id=%llu global=%llu client=%llu global2=%llu mono_us=%llu,%llu ok=%u\n",
            draw,name(stage),n(s->client),n(s->global_before),n(s->attributed),
            n(s->global_after),n(s->begin_us),n(s->end_us),unsigned(ok)) < 0 || std::fflush(stderr)) return false;
    }
    if(!ok)std::fprintf(stderr,"RESET_HOLD stamp=%u phase=%s measured=%u\n",draw,name(stage),unsigned(bool(s)));
    return ok;
}
}
