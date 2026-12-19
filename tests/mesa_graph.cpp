// Build with engine/mesa_graph.cpp. Exercise the same C boundary Mesa calls.
#include <cassert>
#include <cstdint>
#include <cstdlib>
#include <initializer_list>

extern "C" void *command_graph_create(uint32_t, uint32_t, int);
extern "C" void command_graph_destroy(void *);
extern "C" void command_graph_interrupt(void *, int64_t);
extern "C" bool command_graph_begin(void *, bool);
extern "C" void command_graph_end(void *, int64_t, int64_t, bool);

extern "C" uint64_t command_graph_copy_ticket(void *);
extern "C" void command_graph_copy_record(void *, uint64_t, int64_t, bool);

struct Client {
	void *graph = command_graph_create(1280, 720, 0);
	int64_t clock = 1000000000;
	int combined = 0;
	int metal = 0;

	void copy(int usec, int interval = 4000, bool refused = false, uint64_t delayed = 0, int64_t period_ns = 0) {
		uint64_t ticket = delayed ? delayed : command_graph_copy_ticket(graph);
		bool native = (ticket & 1) && !refused;
		metal += native;
		bool fused = command_graph_begin(graph, true);
		assert(!fused || !ticket);
		command_graph_copy_record(graph, ticket, native ? usec * 1000 : 21000, native);
		clock += period_ns ? period_ns : 1000 * (native ? interval : 4000);
		command_graph_end(graph, clock - 30000, clock, true);
	}
	~Client() { command_graph_destroy(graph); }

	void present(int cost_us = 12, int interval_us = 4000, bool eligible = true, bool success = true) {
		bool fused = command_graph_begin(graph, eligible);
		assert(!fused || eligible);
		combined += fused;
		clock += 1000 * (fused ? interval_us : 4000);
		command_graph_end(graph, clock - 1000 * (fused ? cost_us : 40), clock, success);
	}
};

int main() {
	setenv("COMMAND_MESA_GRAPH", "0", 1);
	assert(!command_graph_create(1280, 720, 0));
	command_graph_destroy(nullptr);
	unsetenv("COMMAND_MESA_GRAPH");
	Client grouped, win, noise, veto, reversal, failed, unsupported, hitch;
	for (int i = 0; i < 62; ++i) {
		for (auto *client : {&grouped, &win, &noise, &veto, &reversal, &failed, &hitch}) {
			client->present();
			assert(client->combined == 0);
		}
	}
	for (int i = 0; i < 100; ++i) {
		grouped.present();
		win.present();
		noise.present(39);
		veto.present(12, 6000);
		reversal.present(i < 24 ? 12 : 45);
		failed.present();
		unsupported.present(12, 4000, false);
		hitch.present();
	}
	assert(win.combined == 76 && unsupported.combined == 0);
	assert(noise.combined == 22 && veto.combined == 22 && reversal.combined == 22);
	command_graph_interrupt(grouped.graph, grouped.clock);
	failed.present(12, 4000, true, false);
	hitch.present(12, 600000);
	win.present(12, 4000, false);
	for (int i = 0; i < 30; ++i) {
		win.present();
		failed.present();
		grouped.present();
		hitch.present();
	}
	assert(grouped.combined == 76);
	Client quick, slow, refused, stale, missed, paced, interrupted;
	for (int i = 0; i < 108; ++i) {
		for (auto *client : {&quick, &slow, &refused, &stale, &missed, &paced, &interrupted}) {
			assert(!command_graph_copy_ticket(client->graph));
			client->copy(5);
		}
	}
	const auto initial = command_graph_copy_ticket(stale.graph);
	assert(initial && !(initial & 1));
	for (int i = 0; i < 232; ++i) {
		quick.copy(5);
		missed.copy(5, 17000);
		paced.copy(5, 4000, false, 0, i % 3 ? 16666667 : 16666666);
		if (i == 3) interrupted.present(40);
		else interrupted.copy(5);
		slow.copy(5, 6000);
		refused.copy(5, 4000, true);
		stale.copy(5, 4000, false, i >= 48 && i < 64 ? initial : 0);
	}
	// 88 trial frames plus 52 settled. Ignore all 16 delayed results.
	assert(quick.metal == 140 && slow.metal == 88 && refused.metal == 0);
	assert(command_graph_copy_ticket(quick.graph) & 1);
	assert(paced.metal == 140 && (command_graph_copy_ticket(paced.graph) & 1));
	assert(interrupted.metal == 136 && (command_graph_copy_ticket(interrupted.graph) & 1));
	assert(missed.metal == 1 && !(command_graph_copy_ticket(missed.graph) & 1));
	assert(!(command_graph_copy_ticket(slow.graph) & 1));
	assert(!(command_graph_copy_ticket(refused.graph) & 1));
	assert(stale.metal == 124 && (command_graph_copy_ticket(stale.graph) & 1));
	command_graph_interrupt(quick.graph, quick.clock);
	assert(!command_graph_copy_ticket(quick.graph));
	assert(win.combined == 76 && failed.combined == 77 && hitch.combined == 77);
}
