// Command Engine, Skirmish AI host (GPL v2 or later).
//
// Native skirmish AIs in a match the runner (or another host) drives: the AI
// links, the event routing, and a listener that stands in front of the one
// the Sim had (the Lua host) and passes everything on to it. Made only when
// a match asks for an AI: without one nothing of this exists and the Sim's
// listener is left as it was.
#pragma once

#include <map>
#include <memory>
#include <string>
#include <vector>

#include "ai_host/ai_events.h"
#include "ai_host/ai_link.h"
#include "barsim/json.h"
#include "barsim/sim.h"

namespace aih {

// AIInfo.lua's key/value pairs (shortName, version, ...): the simple
// "key = '...', value = '...'" form every AI ships; no Lua is run.
std::map<std::string, std::string> ReadAiInfo(const std::string& path);
// A packet in the shape sim/oracle/demo.py gives a recorded one (barsim_run_net.h
// applies it): ["aicommand", player, team, unit, cmd, timeout, opts, [params]],
// ["aishare", player, from, to, metal, energy], ["startpos", player, team, ready, x, y, z].
// AISHARE's units: Recoil 2026.06.08's handler reads none (demo.py), so none go.
barsim::Json PacketJson(const AiNetPacket& p);
std::string PacketText(const AiNetPacket& p);   // the same as JSON text

class AiRunner {
public:
	explicit AiRunner(barsim::Sim& sim);
	~AiRunner();

	// One AI; started at Start().
	void Add(const AiLinkConfig& config);
	bool Empty() const { return configs_.empty(); }

	// Puts the listener in front of the Sim's (call after the Lua host set
	// its own), starts every AI (EVENT_INIT). AIs that do not start are
	// reported and left out; the match goes on.
	void Start();
	// CGame::SimFrame's end: EVENT_UPDATE for the frame just simulated
	void Update(int frame);
	// what the AIs sent since the last call (NETMSG_AICOMMAND and the rest), in order
	std::vector<AiNetPacket> TakePackets();
	// EVENT_RELEASE; the processes end. A line per AI on stderr: calls, stubs, refusals
	void Stop(int reason);
	// how many AIs run (started and not ended)
	int Running() const;

private:
	class Tee;
	barsim::Sim& sim_;
	AiEvents events_;
	std::vector<AiLinkConfig> configs_;
	std::vector<std::unique_ptr<AiLink>> links_;
	std::unique_ptr<Tee> tee_;
};

}  // namespace aih
