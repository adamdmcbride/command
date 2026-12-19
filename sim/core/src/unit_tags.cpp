// BAR native simulation core.
//
// Unit tags and tag expressions (WP-PA-15): build lists, target choices and
// what a transport may carry, written as sets of units rather than lists of
// names, so that a new unit appears wherever its tags match. The idea and
// its small grammar come from the Planetary Annihilation modding documents
// (the fan-written "Fetch Syntax" notes); the code is Command's own.
//
//   expression := term (op term)*      read left to right, no precedence
//   term       := tag | '(' expression ')'
//   op         := '|' or, '&' and, '-' and not
//
// A tag is letters, digits, '_', ':' and '.', compared in lower case. BAR's
// data declares no tags and no expressions, so everything here leaves the
// Recoil profile as it was: the named build lists, the category masks and the
// transports' rules are the ones loaded (sim/tests/test_tags.cpp checks that
// over every unit of the exported data).
#include <algorithm>
#include <map>
#include <string>
#include <vector>

#include "barsim/defs.h"

namespace barsim {

namespace {

std::string LowerTag(std::string_view s) {
	std::string out(s);
	for (char& c : out) {
		if (c >= 'A' && c <= 'Z') c = char(c - 'A' + 'a');
	}
	return out;
}

bool TagChar(char c) {
	return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' || c == ':' || c == '.';
}

void AddTag(std::vector<std::string>& tags, std::string_view tag) {
	if (!tag.empty()) tags.push_back(LowerTag(tag));
}

// A recursive reader over one expression.
struct TagReader {
	const DefTable& defs;
	std::string_view text;
	bool unknownMatchesNothing;
	size_t at = 0;
	std::string error;

	void Space() {
		while (at < text.size() && (text[at] == ' ' || text[at] == '\t' || text[at] == '\n' || text[at] == '\r')) ++at;
	}

	bool Term(std::vector<uint8_t>& out, int depth) {
		Space();
		if (at >= text.size()) { error = "a tag is missing at the end"; return false; }
		if (text[at] == '(') {
			if (depth >= 64) { error = "parentheses nest too deep"; return false; }
			++at;
			if (!Expression(out, depth + 1)) return false;
			Space();
			if (at >= text.size() || text[at] != ')') { error = "a ')' is missing"; return false; }
			++at;
			return true;
		}
		const size_t start = at;
		while (at < text.size() && TagChar(text[at])) ++at;
		if (at == start) { error = std::string("unexpected '") + text[at] + "'"; return false; }
		const std::string tag = LowerTag(text.substr(start, at - start));
		out.assign(defs.unitDefs.size(), 0);
		if (!defs.MarkTag(tag, out) && !unknownMatchesNothing) { error = "no unit has the tag '" + tag + "'"; return false; }
		return true;
	}

	bool Expression(std::vector<uint8_t>& out, int depth) {
		if (!Term(out, depth)) return false;
		std::vector<uint8_t> next;
		for (;;) {
			Space();
			if (at >= text.size() || text[at] == ')') return true;
			const char op = text[at];
			if (op != '|' && op != '&' && op != '-') { error = std::string("expected '|', '&' or '-' before '") + op + "'"; return false; }
			++at;
			if (!Term(next, depth)) return false;
			for (size_t i = 0; i < out.size(); ++i) {
				if (op == '|') out[i] = uint8_t(out[i] | next[i]);
				else if (op == '&') out[i] = uint8_t(out[i] & next[i]);
				else out[i] = uint8_t(out[i] & !next[i]);
			}
		}
	}
};

}  // namespace

bool DefTable::MarkTag(const std::string& tag, std::vector<uint8_t>& out) const {
	const auto it = std::lower_bound(tagNames_.begin(), tagNames_.end(), tag);
	if (it == tagNames_.end() || *it != tag) return false;
	for (const int i : tagIndex_[size_t(it - tagNames_.begin())]) out[size_t(i)] = 1;
	return true;
}

bool DefTable::HasTag(const UnitDef& ud, std::string_view tag) const {
	const std::string lower = LowerTag(tag);
	return std::binary_search(ud.tags.begin(), ud.tags.end(), lower);
}

bool DefTable::MatchTags(std::string_view expr, std::vector<uint8_t>& out, std::string& error, bool unknownMatchesNothing) const {
	TagReader reader{*this, expr, unknownMatchesNothing, 0, {}};
	if (!reader.Expression(out, 0) || (reader.Space(), reader.at < expr.size())) {
		if (reader.error.empty()) reader.error = "an unmatched ')'";
		error = "tags \"" + std::string(expr) + "\": " + reader.error;
		return false;
	}
	return true;
}

// Every unit's tags, the index from a tag to its units, then the tagged build
// options and transport sets. Run after the unit definitions are loaded and
// again after the combat definitions (their categories are tags as well);
// ResolveBuildOptions runs first and gives the named options. Not `strict`
// (the unit file alone): a tag nobody has yet may be a combat category.
bool DefTable::ResolveTags(std::string& error, bool strict) {
	std::map<std::string, size_t> byName;
	for (size_t i = 0; i < unitDefs.size(); ++i) byName.emplace(unitDefs[i].name, i);

	for (UnitDef& ud : unitDefs) {
		ud.tags.clear();
		AddTag(ud.tags, ud.name);
		for (const std::string& t : ud.declaredTags) AddTag(ud.tags, t);
		if (ud.isFactory) AddTag(ud.tags, "factory");
		if (ud.isBuilder) AddTag(ud.tags, "builder");
		if (ud.isBuilding) AddTag(ud.tags, "building");
		if (ud.IsAirUnit()) AddTag(ud.tags, "air");
		if (ud.IsTransportUnit()) AddTag(ud.tags, "transport");
		if (const CombatUnitDef* cu = CombatOf(ud)) {
			for (const std::string& c : cu->categoryNames) AddTag(ud.tags, c);
		}
	}
	for (const UnitDef& builder : unitDefs) {
		const std::string tag = "builtby:" + LowerTag(builder.name);
		for (const std::string& name : builder.buildOptionNames) {
			const auto it = byName.find(name);
			if (it != byName.end()) AddTag(unitDefs[it->second].tags, tag);
		}
	}

	std::map<std::string, std::vector<int>> index;
	for (size_t i = 0; i < unitDefs.size(); ++i) {
		std::vector<std::string>& tags = unitDefs[i].tags;
		std::sort(tags.begin(), tags.end());
		tags.erase(std::unique(tags.begin(), tags.end()), tags.end());
		for (const std::string& t : tags) index[t].push_back(int(i));
	}
	tagNames_.clear();
	tagIndex_.clear();
	for (auto& [tag, units] : index) {
		tagNames_.push_back(tag);
		tagIndex_.push_back(std::move(units));
	}

	std::vector<uint8_t> match;
	for (UnitDef& ud : unitDefs) {
		// a builder builds what names it ("builtby:<name>") and what its
		// buildTags match, after its named options
		match.assign(unitDefs.size(), 0);
		MarkTag("builtby:" + LowerTag(ud.name), match);
		if (!ud.buildTags.empty()) {
			std::vector<uint8_t> tagged;
			if (!MatchTags(ud.buildTags, tagged, error, !strict)) { error = "defs: unit " + ud.name + " buildTags: " + error; return false; }
			for (size_t i = 0; i < match.size(); ++i) match[i] = uint8_t(match[i] | tagged[i]);
		}
		for (size_t i = 0; i < match.size(); ++i) {
			if (!match[i]) continue;
			const int id = unitDefs[i].id;
			if (std::find(ud.buildOptions.begin(), ud.buildOptions.end(), id) == ud.buildOptions.end()) ud.buildOptions.push_back(id);
		}

		ud.transportable.clear();
		if (ud.HasTransportTags()) {
			if (!MatchTags(ud.transportTags, match, error, !strict)) { error = "defs: unit " + ud.name + " transportTags: " + error; return false; }
			for (size_t i = 0; i < match.size(); ++i) if (match[i]) ud.transportable.push_back(unitDefs[i].id);
			std::sort(ud.transportable.begin(), ud.transportable.end());
		}
	}
	return true;
}

// Target tags: each expression a weapon gives becomes one more category bit,
// set on the units it matches, so the targeting code's mask tests answer it
// unchanged (Recoil's category bits, 32 in all; BAR uses 22).
bool DefTable::ResolveTargetTags(std::string& error) {
	std::map<std::string, uint32_t> bits;
	std::vector<uint8_t> match;
	auto bitOf = [&](const std::string& expr, uint32_t& bit) {
		const auto known = bits.find(expr);
		if (known != bits.end()) { bit = known->second; return true; }
		if (!MatchTags(expr, match, error)) return false;
		if (combat.categories.size() >= 32) { error = "more than 32 categories with the target tags"; return false; }
		bit = 1u << combat.categories.size();
		combat.categories.push_back("tags(" + expr + ")");
		bits.emplace(expr, bit);
		for (size_t i = 0; i < unitDefs.size(); ++i) {
			const int c = unitDefs[i].combat;
			if (!match[i] || c < 0) continue;
			combat.units[size_t(c)].category |= bit;
			for (ExactCombatUnit& f : exactCombatUnits_) {
				if (f.index == size_t(c)) { f.def[0].category |= bit; f.def[1].category |= bit; }
			}
		}
		return true;
	};
	auto apply = [&](std::vector<UnitDefWeapon>& weapons, const std::string& unitName) {
		for (UnitDefWeapon& w : weapons) {
			uint32_t bit = 0;
			if (!w.onlyTargetTags.empty()) {
				if (!bitOf(w.onlyTargetTags, bit)) { error = "combat defs: unit " + unitName + " onlyTargetTags: " + error; return false; }
				w.onlyTargetCat = w.onlyTargetNames.empty() ? bit : (w.onlyTargetCat | bit);
			}
			if (!w.badTargetTags.empty()) {
				if (!bitOf(w.badTargetTags, bit)) { error = "combat defs: unit " + unitName + " badTargetTags: " + error; return false; }
				w.badTargetCat |= bit;
			}
		}
		return true;
	};
	for (CombatUnitDef& cu : combat.units) {
		if (!apply(cu.weapons, cu.name)) return false;
	}
	for (ExactCombatUnit& f : exactCombatUnits_) {
		if (!apply(f.def[0].weapons, f.def[0].name) || !apply(f.def[1].weapons, f.def[1].name)) return false;
	}
	return true;
}

}  // namespace barsim
