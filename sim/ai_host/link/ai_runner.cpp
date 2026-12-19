// Command Engine, Skirmish AI host (GPL v2 or later).
#include "ai_host/ai_runner.h"

#include <cstdio>
#include <fstream>
#include <iterator>
#include <map>
#include <regex>
#include <string>

#include "barsim/combat.h"
#include "barsim/state_hash.h"

const char* AihEntryName(int index);   // link/ai_link.cpp

namespace aih {

// Every Listener call goes on to the listener that was there first, then, where
// Recoil calls eoh-> right after eventHandler, to the AIs (tools/listener_tee.py).
class AiRunner::Tee : public barsim::Sim::Listener {
public:
	using UnitEvent = barsim::Sim::UnitEvent;
	using FactoryEvent = barsim::Sim::FactoryEvent;
	using Command = barsim::Command;
	using Vec3 = barsim::Vec3;
	using ExplosionParams = barsim::ExplosionParams;
	using StateSink = barsim::StateSink;

	Tee(barsim::Sim::Listener* inner, AiEvents& ai) : inner_(inner), ai_(ai) {}
	barsim::Sim::Listener* Inner() const { return inner_; }

#include "listener_tee.inc"

private:
	barsim::Sim::Listener* inner_;
	AiEvents& ai_;
};

std::map<std::string, std::string> ReadAiInfo(const std::string& path) {
	std::map<std::string, std::string> info;
	std::ifstream in(path);
	std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
	// strip Lua comments ("--" to the end of the line)
	std::string clean;
	for (size_t i = 0; i < text.size(); ++i) {
		if (text[i] == '-' && i + 1 < text.size() && text[i + 1] == '-') { while (i < text.size() && text[i] != '\n') ++i; }
		if (i < text.size()) clean += text[i];
	}
	const std::regex pair(R"(key\s*=\s*['"]([^'"]*)['"]\s*,\s*value\s*=\s*['"]([^'"]*)['"])");
	for (std::sregex_iterator it(clean.begin(), clean.end(), pair), end; it != end; ++it) info[(*it)[1]] = (*it)[2];
	return info;
}

namespace {
barsim::Json Num(double v) { barsim::Json j; j.type = barsim::Json::Type::Number; j.number = v; return j; }
barsim::Json Str(const std::string& v) { barsim::Json j; j.type = barsim::Json::Type::String; j.string = v; return j; }
barsim::Json Bool(bool v) { barsim::Json j; j.type = barsim::Json::Type::Bool; j.boolean = v; return j; }
}  // namespace

barsim::Json PacketJson(const AiNetPacket& p) {
	barsim::Json a;
	a.type = barsim::Json::Type::Array;
	auto& v = a.array;
	switch (p.kind) {
	case AiNetPacket::Kind::AiCommand: {
		v = {Str("aicommand"), Num(p.player), Num(p.team), Num(p.unitId), Num(p.cmdId), Num(p.timeOut), Num(p.options)};
		barsim::Json params;
		params.type = barsim::Json::Type::Array;
		for (const float f : p.params) params.array.push_back(Num(double(f)));
		v.push_back(params);
		break;
	}
	case AiNetPacket::Kind::AiShare:
		v = {Str("aishare"), Num(p.player), Num(p.team), Num(p.toTeam), Num(double(p.metal)), Num(double(p.energy))};
		break;
	case AiNetPacket::Kind::StartPos:
		// CPlayer::PLAYER_RDYSTATE_READIED 1, _UPDATED 0
		v = {Str("startpos"), Num(p.player), Num(p.team), Num(p.ready ? 1 : 0), Num(double(p.pos[0])), Num(double(p.pos[1])), Num(double(p.pos[2]))};
		break;
	}
	(void)Bool;
	return a;
}

std::string PacketText(const AiNetPacket& p) {
	const barsim::Json a = PacketJson(p);
	std::string out = "[";
	char buf[64];
	for (size_t i = 0; i < a.array.size(); ++i) {
		const barsim::Json& e = a.array[i];
		if (i > 0) out += ", ";
		if (e.IsString()) out += "\"" + e.string + "\"";
		else if (e.IsArray()) {
			out += "[";
			for (size_t k = 0; k < e.array.size(); ++k) {
				std::snprintf(buf, sizeof(buf), "%s%.9g", k > 0 ? ", " : "", e.array[k].number);
				out += buf;
			}
			out += "]";
		} else {
			std::snprintf(buf, sizeof(buf), "%.9g", e.number);
			out += buf;
		}
	}
	return out + "]";
}

AiRunner::AiRunner(barsim::Sim& sim) : sim_(sim), events_(sim) {}

AiRunner::~AiRunner() {
	Stop(0);
	if (tee_ != nullptr && sim_.GetListener() == tee_.get()) sim_.SetListener(tee_->Inner());
}

void AiRunner::Add(const AiLinkConfig& config) { configs_.push_back(config); }

void AiRunner::Start() {
	if (configs_.empty() || tee_ != nullptr) return;
	tee_ = std::make_unique<Tee>(sim_.GetListener(), events_);
	sim_.SetListener(tee_.get());
	for (const AiLinkConfig& c : configs_) {
		auto link = std::make_unique<AiLink>(sim_, c);
		// (as CEngineOutHandler::CreateSkirmishAI: listed before EVENT_INIT, so
		// what the AI does in its init already counts)
		if (link->Start()) {
			events_.Add(link.get());
			// CEngineOutHandler::CreateSkirmishAI, not a saved game: PostLoad
			events_.SendUnitEvents(link.get());
		} else {
			std::fprintf(stderr, "barsim_run: skirmish AI of team %d did not start: %s\n", c.team, link->Error().c_str());
		}
		links_.push_back(std::move(link));
	}
}

void AiRunner::Update(int frame) { events_.Update(frame); }

int AiRunner::Running() const {
	int n = 0;
	for (const auto& l : links_) n += l->Running();
	return n;
}

std::vector<AiNetPacket> AiRunner::TakePackets() {
	std::vector<AiNetPacket> out;
	for (auto& l : links_) {
		std::vector<AiNetPacket> p = l->TakePackets();
		out.insert(out.end(), p.begin(), p.end());
	}
	return out;
}

void AiRunner::Stop(int reason) {
	for (auto& l : links_) {
		const bool wasRunning = l->Running();
		if (wasRunning) l->Stop(reason);
		uint64_t calls = 0, stubCalls = 0;
		int entries = 0, stubEntries = 0;
		std::string topStubs;
		std::multimap<uint64_t, int, std::greater<uint64_t>> byCount;
		for (size_t i = 0; i < l->Calls().size(); ++i) {
			calls += l->Calls()[i];
			entries += l->Calls()[i] != 0;
			const uint64_t s = l->Stubs().Counts()[i];
			stubCalls += s;
			stubEntries += s != 0;
			if (s != 0) byCount.emplace(s, int(i));
		}
		int shown = 0;
		for (const auto& kv : byCount) {
			if (shown++ == 12) break;
			topStubs += std::string(shown > 1 ? ", " : "") + AihEntryName(kv.second) + " " + std::to_string(kv.first);
		}
		std::fprintf(stderr, "SKIRMISH_AI team %d: %s; %llu calls of %d entries, %llu of them to %d stubs%s%s\n", l->Team(),
		             wasRunning ? "ran to the end" : ("stopped early: " + l->Error()).c_str(), static_cast<unsigned long long>(calls), entries,
		             static_cast<unsigned long long>(stubCalls), stubEntries, topStubs.empty() ? "" : "; most asked stubs: ", topStubs.c_str());
	}
	events_.Clear();
	links_.clear();
}

}  // namespace aih
