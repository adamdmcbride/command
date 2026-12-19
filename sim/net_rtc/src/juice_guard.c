#include "juice_guard.h"

#include "juice/juice.h"

#include "addr.h"
#include "agent.h"
#include "conn.h"
#include "thread.h"
#include "timestamp.h"

#include <stdatomic.h>
#include <string.h>

#define MOST_AGENTS 256

juice_agent_t *command_rtc_juice_create(const juice_config_t *config);
void command_rtc_juice_destroy(juice_agent_t *agent);
int command_rtc_conn_send(juice_agent_t *agent, const addr_record_t *dst, const char *data, size_t size, int ds);

#if defined(_MSC_VER)
static __declspec(thread) int next_is_relay_only = 0;
static __declspec(thread) long next_is_patient = 0;
#else
static _Thread_local int next_is_relay_only = 0;
static _Thread_local long next_is_patient = 0;
#endif
#define AGAIN 2000 // msecs; doubled by libjuice after each check

typedef struct {
	_Atomic(juice_agent_t *) agent;
	unsigned long given; // whose it is, told apart from another agent at the same address
	// (written before the agent is, read after)
	int relay_only;
	timestamp_t patient_until;
} held_t;
static held_t held[MOST_AGENTS];
static atomic_flag making = ATOMIC_FLAG_INIT;
static atomic_ulong kept;

void command_rtc_patient_next(long milliseconds) { next_is_patient = milliseconds; }
void command_rtc_relay_only_next(int relay_only) { next_is_relay_only = relay_only; }
unsigned long command_rtc_relay_only_kept(void) { return atomic_load(&kept); }

static void lock(void) {
	while (atomic_flag_test_and_set(&making)) {
	}
}

static void unlock(void) { atomic_flag_clear(&making); }

// An agent may be made at the address of one that is being destroyed, whose place is
// not given back yet: that place is the new one's then (or nobody's).
void command_rtc_hold(juice_agent_t *agent, int relay_only, long patient, int *held_at) {
	static unsigned long given = 0;
	int wanted = relay_only || patient > 0;
	held_t *place = NULL;
	lock();
	for (int i = 0; i < MOST_AGENTS; ++i)
		if (atomic_load(&held[i].agent) == agent) {
			place = &held[i];
			atomic_store(&place->agent, NULL);
		}
	for (int i = 0; i < MOST_AGENTS && place == NULL; ++i)
		if (atomic_load(&held[i].agent) == NULL)
			place = &held[i];
	if (place != NULL) {
		place->given = ++given;
		place->relay_only = relay_only;
		place->patient_until = patient > 0 ? current_timestamp() + patient : 0;
		if (wanted)
			atomic_store(&place->agent, agent);
	}
	*held_at = place != NULL ? (int)(place - held) : -1;
	unlock();
}

// The place an agent has: [its number, whose it is]; given back only if it still is.
int command_rtc_held(juice_agent_t *agent, unsigned long *given) {
	int at = -1;
	lock();
	for (int i = 0; i < MOST_AGENTS && at < 0; ++i)
		if (atomic_load(&held[i].agent) == agent) {
			at = i;
			*given = held[i].given;
		}
	unlock();
	return at;
}

void command_rtc_give_back(int at, unsigned long given) {
	if (at < 0)
		return;
	lock();
	if (held[at].given == given)
		atomic_store(&held[at].agent, NULL);
	unlock();
}

int command_rtc_is_relay_only(juice_agent_t *agent) {
	for (int i = 0; i < MOST_AGENTS; ++i)
		if (atomic_load(&held[i].agent) == agent)
			return held[i].relay_only;
	return 0;
}

juice_agent_t *command_rtc_juice_create(const juice_config_t *config) {
	juice_agent_t *agent = juice_create(config);
	if (agent == NULL)
		return NULL;
	int at = -1;
	command_rtc_hold(agent, next_is_relay_only, next_is_patient, &at);
	if (at < 0 && next_is_relay_only) {
		juice_destroy(agent); // (rather none than one that is not held)
		return NULL;
	}
	return agent;
}

void command_rtc_juice_destroy(juice_agent_t *agent) {
	unsigned long given = 0;
	int at = command_rtc_held(agent, &given);
	juice_destroy(agent); // (its thread may send until then)
	command_rtc_give_back(at, given);
}

int command_rtc_conn_send(juice_agent_t *agent, const addr_record_t *dst, const char *data, size_t size, int ds) {
	const held_t *place = NULL;
	for (int i = 0; i < MOST_AGENTS && place == NULL; ++i)
		if (atomic_load(&held[i].agent) == agent)
			place = &held[i];
	const int relay_only = place != NULL && place->relay_only;
	if (place != NULL && place->patient_until != 0 && atomic_load(&agent->selected_entry) == NULL && current_timestamp() < place->patient_until) {
		// (checks are sent with the agent's lock held)
		for (int i = 0; i < agent->entries_count; ++i) {
			agent_stun_entry_t *entry = agent->entries + i;
			if (entry->type == AGENT_STUN_ENTRY_TYPE_CHECK && entry->state == AGENT_STUN_ENTRY_STATE_PENDING && entry->retransmission_timeout > AGAIN) {
				entry->retransmission_timeout = AGAIN;
				entry->retransmissions = MAX_STUN_CHECK_RETRANSMISSION_COUNT;
			}
		}
	}
	if (relay_only) {
		int server = 0;
		for (int i = 0; i < agent->entries_count && !server; ++i) {
			const agent_stun_entry_t *entry = agent->entries + i;
			server = (entry->type == AGENT_STUN_ENTRY_TYPE_SERVER || entry->type == AGENT_STUN_ENTRY_TYPE_RELAY) && addr_record_is_equal(&entry->record, dst, true);
		}
		if (!server) {
			atomic_fetch_add(&kept, 1);
			return (int)size; // (as lost on the way: that is what checks are ready for)
		}
	}
	return conn_send(agent, dst, data, size, ds);
}
