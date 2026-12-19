#pragma once
// Relay only: libdatachannel then only names relayed candidates, but libjuice's agent
// still sends its checks from its own socket to whatever address the other side
// named, which shows him ours. An agent made while command_rtc_relay_only_next(1) is
// set on the thread sends to its STUN and TURN servers and nowhere else.
//
// Patience: an agent gives its checks up after 39.5 s. A guest whose answer goes by
// hand has to go on (that is what keeps his router's hole open) until the host has
// been given it: one made while command_rtc_patient_next(milliseconds) is set repeats
// them every four seconds for so long, or until it is connected.
#ifdef __cplusplus
extern "C" {
#endif
void command_rtc_relay_only_next(int relay_only);
void command_rtc_patient_next(long milliseconds);
// (tests) datagrams that were not sent because of it
unsigned long command_rtc_relay_only_kept(void);
// (tests) what holds an agent, by its address alone
struct juice_agent;
void command_rtc_hold(struct juice_agent *agent, int relay_only, long patient, int *held_at);
int command_rtc_held(struct juice_agent *agent, unsigned long *given);
void command_rtc_give_back(int at, unsigned long given);
int command_rtc_is_relay_only(struct juice_agent *agent);
#ifdef __cplusplus
}
#endif
