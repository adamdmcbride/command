// dispatcher FILE...: reads lines for the dispatcher (a program's jobs, a machine, what is kept), decides,
// and prints "job, who draws it, why, ours against theirs". "-" reads what is typed.
#include "dispatcher.h"

#include <cstdio>
#include <fstream>
#include <iostream>
#include <iterator>
#include <string>

int main(int argc, char **argv) {
	if (argc < 2) { fprintf(stderr, "dispatcher FILE...  (docs/DISPATCHER.md)\n"); return 2; }
	Dispatcher *d = dispatcher_new();
	bool ok = true;
	for (int i = 1; i < argc; i++) {
		std::string text, name = argv[i];
		if (name == "-") text.assign(std::istreambuf_iterator<char>(std::cin), {});
		else {
			std::ifstream file(name);
			if (!file) { fprintf(stderr, "dispatcher: cannot read %s\n", name.c_str()); return 2; }
			text.assign(std::istreambuf_iterator<char>(file), {});
		}
		std::string said = dispatcher_say(d, text.c_str());
		ok = ok && said.find("error") == std::string::npos;
		fputs(said.c_str(), stdout);
	}
	fputs(dispatcher_say(d, "decide\nreport"), stdout);
	dispatcher_free(d);
	return ok ? 0 : 1;
}
