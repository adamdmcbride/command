// BAR native simulation, Godot binding. Follows Recoil's rules (GPL v2 or later).
//
// Recoil's native Skirmish AIs (BARb) in a match of the binding, through the
// Skirmish AI host (sim/ai_host, lane A): what barsim_run does with
// --skirmish-ai, for the game. Each AI runs in a process of its own
// (barsim_ai_host), is given Recoil's events where its EngineOutHandler gives
// them and answered from the live Sim; its orders come back as the network
// packets Recoil sends (NETMSG_AICOMMAND, AISHARE, STARTPOS) and are applied
// before the next frame, as CGame::ClientReadNet applies them. The packets go
// into the match record, so a replay needs no AI (BARb is not
// frame-reproducible, even on Recoil: its worker threads). Without
// BARSIM_AI_HOST (a build without the host: iOS) every call says no.
#include "barsim_native.h"
#include "barsim_skirmish_ai.h"

#include <algorithm>
#include <climits>

#include <godot_cpp/variant/char_string.hpp>

#include "barsim/json.h"

namespace godot {

namespace {

std::string ai_text(const String& s) {
	const CharString utf8 = s.utf8();
	return std::string(utf8.get_data(), size_t(utf8.length()));
}

}  // namespace

void BarSimNative::SkirmishAisDelete::operator()(SkirmishAis* ais) const { delete ais; }

Dictionary BarSimNative::skirmish_ai_start(const Dictionary& config) {
	ahead_.Settle();
	Dictionary result;
	result["ok"] = false;
	result["running"] = 0;
#ifdef BARSIM_AI_HOST
	if (!sim_ || lua_host_ == nullptr || skirmish_ != nullptr || sim_->Frame() > 0) {
		result["error"] = "native_skirmish_ai_needs_a_lua_match_before_its_first_frame";
		return result;
	}
	const Array ais = config.get("ais", Array());
	if (ais.is_empty()) {
		result["error"] = "native_skirmish_ai_none";
		return result;
	}
	skirmish_.reset(new SkirmishAis(*sim_));
	const Dictionary sides = config.get("sides", Dictionary());
	for (int64_t i = 0; i < ais.size(); ++i) {
		const Dictionary ai = ais[i];
		aih::AiLinkConfig c;
		c.hostExecutable = ai_text(config.get("host", ""));
		c.library = ai_text(ai.get("library", ""));
		c.dataDir = ai_text(ai.get("data_dir", ""));
		c.vfsRoots = {ai_text(config.get("vfs_dir", "")) + "/game"};
		c.gameConstants = ai_text(config.get("constants", ""));
		c.luaDefsDir = ai_text(config.get("lua_defs_dir", ""));
		c.defExport = ai_text(config.get("def_export", ""));
		c.defExportFeatures = bool(config.get("def_export_features", false));
		c.writeDir = ai_text(config.get("write_dir", ""));
		c.setupScript = ai_text(config.get("setup_script", ""));
		c.skirmishAIId = int(i);
		c.team = int(ai.get("team", -1));
		c.hostPlayer = int(config.get("host_player", 0));
		c.info = aih::ReadAiInfo(c.dataDir + "/AIInfo.lua");
		const Array teams = sides.keys();
		for (int64_t k = 0; k < teams.size(); ++k) c.teamSides[int(teams[k])] = ai_text(sides[teams[k]]);
		const Dictionary options = ai.get("options", Dictionary());
		const Array keys = options.keys();
		for (int64_t k = 0; k < keys.size(); ++k) c.options[ai_text(keys[k])] = ai_text(options[keys[k]]);
		if (sim_->GetTeam(c.team) == nullptr) {
			skirmish_.reset();
			result["error"] = "native_skirmish_ai_team_unknown";
			return result;
		}
		skirmish_->runner.Add(c);
	}
	ai_packets_.clear();
	ai_packets_applied_ = 0;
	ai_packets_refused_ = 0;
	ai_packets_deliver_ = bool(config.get("deliver", true));
	ai_packets_catch_up_ = bool(config.get("catch_up", false));
	// (after the Lua host: the AIs' listener stands in front of it and passes all on)
	skirmish_->runner.Start();
	const int running = skirmish_->runner.Running();
	result["running"] = running;
	result["ok"] = running == int(ais.size());
	if (running != int(ais.size())) result["error"] = "native_skirmish_ai_did_not_start";
#else
	(void)config;
	result["error"] = "native_skirmish_ai_not_in_this_build";
#endif
	return result;
}

// Before the frame about to be simulated (after Lua's match start): what the AIs
// ordered while the last frame was handled comes in, as packets do
// (CGame::ClientReadNet); what they ordered while starting comes in before frame 1.
// Recorded with the frame they are applied before, so the record's checkpoint of a
// frame (taken right after its step) is before them, live and replayed alike; a
// replay gives a frame's rows as it arrives there, so between two steps a replay may
// already have what the live match takes at the start of the next (CX-PORT-2: tried
// the other way, taken after the step, and the checkpoints came apart).
void BarSimNative::skirmish_take_packets() {
#ifdef BARSIM_AI_HOST
	if (skirmish_ == nullptr || sim_->Frame() < 0) return;
	for (const aih::AiNetPacket& p : skirmish_->runner.TakePackets()) {
		std::string text = aih::PacketText(p);
		// (a resumed match catching up: the record's packets drive it, the AIs only watch)
		if (ai_packets_catch_up_ || text.size() > MAX_AI_PACKET) continue;
		if (ai_packets_deliver_) apply_ai_packet(text, -1);
		ai_packets_.emplace_back(sim_->Frame(), std::move(text));
	}
#endif
}

// CGame::SimFrame's end: EVENT_UPDATE for the frame just simulated
void BarSimNative::skirmish_after_frame() {
#ifdef BARSIM_AI_HOST
	if (skirmish_ != nullptr) skirmish_->runner.Update(sim_->Frame());
#endif
}

// barsim_run's NetReplay for the three packets an AI sends: AINetOrder (the unit is
// the AI's team's), AISHARE through BAR's rules, STARTPOS through the game's.
bool BarSimNative::apply_ai_packet(const std::string& text, int from_player) {
	barsim::Json a;
	std::string error;
	if (!sim_ || text.size() > MAX_AI_PACKET || !barsim::Json::Parse(text, a, error) || !a.IsArray() || a.array.empty() || !a.array[0].IsString()) return false;
	const auto num = [&a](size_t i) { return (i < a.array.size() && a.array[i].IsNumber()) ? a.array[i].number : 0.0; };
	const auto integer = [&num](size_t i) { return int(std::clamp(num(i), double(INT_MIN), double(INT_MAX))); };
	const std::string& kind = a.array[0].string;
	const int player = integer(1), team = integer(2);
	// (over the network: only the player whose machine runs the team's AI, who leads it)
	if (from_player >= 0) {
		const auto led = std::find_if(lua_teams_.begin(), lua_teams_.end(), [&](const barsim::lua::TeamSetup& t) { return t.team == team; });
		if (player != from_player || led == lua_teams_.end() || !led->isAI || led->leader != from_player) return false;
	}
	if (kind == "aicommand") {
		if (a.array.size() != 8 || !a.array[7].IsArray()) return false;
		barsim::Command c;
		c.id = integer(4);
		c.timeOut = integer(5);
		c.options = uint8_t(integer(6));
		for (const barsim::Json& v : a.array[7].array) if (!v.IsNumber() || !c.PushParam(float(v.number))) return false;
		const barsim::Unit* u = sim_->GetUnit(integer(3));
		if (u == nullptr || u->team != team) return false;
		if (lua_host_ != nullptr) lua_host_->SetActingPlayer(player);
		const bool taken = sim_->GiveOrder(u->id, c);
		if (lua_host_ != nullptr) lua_host_->SetActingPlayer(0);
		++(taken ? ai_packets_applied_ : ai_packets_refused_);
		return taken;
	}
	if (kind == "aishare") {
		if (sim_->GetTeam(team) == nullptr || sim_->GetTeam(integer(3)) == nullptr || lua_host_ == nullptr) return false;
		lua_host_->ShareResources(team, integer(3), float(num(4)), float(num(5)));
		++ai_packets_applied_;
		return true;
	}
	if (kind == "startpos") {
		if (lua_host_ == nullptr) return false;
		lua_host_->StartPosition(player, team, integer(3), barsim::Vec3(float(num(4)), float(num(5)), float(num(6))));
		++ai_packets_applied_;
		return true;
	}
	return false;
}

Array BarSimNative::take_skirmish_ai_packets() {
	ahead_.Settle();
	Array rows;
	for (const auto& [frame, text] : ai_packets_) {
		Array row;
		row.push_back(frame);
		row.push_back(String::utf8(text.c_str(), int64_t(text.size())));
		rows.push_back(row);
	}
	ai_packets_.clear();
	return rows;
}

bool BarSimNative::apply_skirmish_ai_packet(const String& text) {
	ahead_.Settle();
	return apply_ai_packet(ai_text(text), -1);
}

Dictionary BarSimNative::skirmish_ai_status() const {
	ahead_.Settle();
	Dictionary d;
#ifdef BARSIM_AI_HOST
	d["running"] = skirmish_ != nullptr ? skirmish_->runner.Running() : 0;
#else
	d["running"] = 0;
#endif
	d["applied"] = ai_packets_applied_;
	d["refused"] = ai_packets_refused_;
	d["waiting"] = int64_t(ai_packets_.size());
	return d;
}

bool BarSimNative::set_map_damage(bool enabled) {
	ahead_.Settle();
	if (!sim_ || sim_->Frame() > 0) return false;
	barsim::Sim::CombatRules rules = sim_->GetCombatRules();
	rules.mapDamage = enabled;
	sim_->SetCombatRules(rules);
	return true;
}

void BarSimNative::skirmish_ai_stop() {
	ahead_.Settle();
	skirmish_.reset();
}

}  // namespace godot
