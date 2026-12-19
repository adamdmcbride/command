// Sharing long loops out to the machine's cores. What comes out never depends on how many there are.
#pragma once
#include "../../threads.h"

#include <algorithm>
#include <cstdlib>
#include <vector>

namespace fx {

// A growing row of plain things that does not clear what it makes room for.
template <class T>
struct Pile {
	T *p = nullptr;
	size_t n = 0, room = 0;
	Pile() = default;
	Pile(const Pile &) = delete;
	Pile &operator=(const Pile &) = delete;
	~Pile() { std::free(static_cast<void *>(p)); }
	T *grow(size_t k) { // k more; where they begin
		if (n + k > room) {
			room = (n + k) + (n + k) / 2 + 64;
			p = static_cast<T *>(std::realloc(static_cast<void *>(p), room * sizeof(T)));
		}
		n += k;
		return p + n - k;
	}
	void clear() { n = 0; }
	size_t size() const { return n; }
	T &operator[](size_t i) { return p[i]; }
	const T &operator[](size_t i) const { return p[i]; }
};

class Crew {
public:
	static constexpr int PARTS = 16;
	// how many parts n things are done in, each of `least` or more
	static int parts(size_t n, size_t least) { return int(std::min<size_t>(std::max<size_t>(n / least, 1), PARTS)); }
	// f(part, from, to) for each part, on any core, all done when this returns
	template <class F>
	static void share(size_t n, int count, F f) {
		command::share_out(count, 2, [&](int k) { f(k, n * k / count, n * (k + 1) / count); });
	}
};

} // namespace fx
