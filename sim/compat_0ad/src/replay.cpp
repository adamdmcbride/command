// Command Engine: 0 A.D. compatibility layer. GPL v2 or later.
#include "zeroad/replay.h"

#include <charconv>

namespace zeroad {

namespace {

bool ToInt(std::string_view s, int& out) {
	const auto r = std::from_chars(s.data(), s.data() + s.size(), out);
	return r.ec == std::errc() && r.ptr == s.data() + s.size();
}

}  // namespace

bool ParseReplay(std::string_view text, Replay& out, std::string& error) {
	out = Replay{};
	size_t lineNo = 0;
	ReplayTurn* open = nullptr;   // the turn whose commands are being read
	ReplayTurn* last = nullptr;   // the turn a following hash belongs to
	auto fail = [&](const std::string& what) {
		error = "line " + std::to_string(lineNo) + ": " + what;
		return false;
	};

	size_t pos = 0;
	while (pos < text.size()) {
		size_t end = text.find('\n', pos);
		if (end == std::string_view::npos) end = text.size();
		std::string_view line = text.substr(pos, end - pos);
		pos = end + 1;
		++lineNo;
		if (!line.empty() && line.back() == '\r') line.remove_suffix(1);
		if (line.empty()) continue;

		const size_t sp = line.find(' ');
		const std::string_view word = line.substr(0, sp);
		const std::string_view rest = sp == std::string_view::npos ? std::string_view{} : line.substr(sp + 1);

		if (word == "start") {
			out.startJson.assign(rest);
			std::string jerr;
			if (!barsim::Json::Parse(rest, out.start, jerr)) return fail("start: " + jerr);
		} else if (word == "turn") {
			if (open) return fail("turn inside a turn");
			const size_t sp2 = rest.find(' ');
			ReplayTurn t;
			if (sp2 == std::string_view::npos || !ToInt(rest.substr(0, sp2), t.number) || !ToInt(rest.substr(sp2 + 1), t.lengthMs))
				return fail("bad turn line");
			out.turns.push_back(std::move(t));
			open = &out.turns.back();
			last = nullptr;
		} else if (word == "cmd") {
			if (!open) return fail("cmd outside a turn");
			const size_t sp2 = rest.find(' ');
			ReplayCommand c;
			if (sp2 == std::string_view::npos || !ToInt(rest.substr(0, sp2), c.player)) return fail("bad cmd line");
			c.json.assign(rest.substr(sp2 + 1));
			std::string jerr;
			if (!barsim::Json::Parse(c.json, c.parsed, jerr)) return fail("cmd: " + jerr);
			open->commands.push_back(std::move(c));
		} else if (word == "end") {
			if (!open) return fail("end outside a turn");
			last = open;
			open = nullptr;
		} else if (word == "hash" || word == "hash-quick") {
			if (!last) return fail("hash without a finished turn");
			last->hash.assign(rest);
			last->quickHash = word == "hash-quick";
		} else {
			return fail("unknown line '" + std::string(word) + "'");
		}
	}
	if (open) { ++lineNo; return fail("last turn has no end"); }
	return true;
}

}  // namespace zeroad
