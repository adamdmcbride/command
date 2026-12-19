// Which cores a match's steps would use here (scripts/linux-build/test-fast-cores.sh).
#include "barsim/worker_pool.h"

#include <cstdio>

int main() {
	const int fast = barsim::FastCores();
	std::printf("fast=%d threads=%d logical=%u\n", fast, barsim::StepThreadsFor(fast), std::thread::hardware_concurrency());
}
