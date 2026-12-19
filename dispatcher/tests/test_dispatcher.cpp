// The dispatcher's rules, and what made-up machines choose. Run from its folder: test_dispatcher [tests/machines [jobs file]]
#include "dispatcher.h"

#include <cstdio>
#include <fstream>
#include <sstream>
#include <string>

static int checks, bad;
static void check(bool ok, const char *what, const std::string &got = "") {
	checks++;
	if (!ok) { bad++; printf("FAILED %s\n%s\n", what, got.c_str()); }
}

struct D {
	Dispatcher *d = dispatcher_new();
	~D() { dispatcher_free(d); }
	std::string operator()(const std::string &s) { return dispatcher_say(d, s.c_str()); }
	bool uses(const char *job, const char *impl) { return (*this)("decide").find(std::string("use ") + job + " " + impl + "\n") != std::string::npos; }
};

static bool has(const std::string &s, const char *part) { return s.find(part) != std::string::npos; }
static const char *UP = "machine key=\"M\" api=metal has=mfx\njob up budget=3 default=off\nimpl off for=up ours\nimpl mfx for=up needs=mfx api=metalfx temporal\nhandoff metalfx 0\n";

static void rules() {
	{ D d; d(UP); check(has(d("sample up mfx gpu=1"), "error"), "a time alone says nothing"); d("picture up off score=70\npicture up mfx score=74 moving"); for (int i = 0; i < 3; i++) check(d("sample up off gpu=1\nsample up mfx gpu=1").empty(), "a time, and the picture that came with it"); check(d.uses("up", "mfx"), "are a measurement", d("report")); check(!has(d("keep"), "picture"), "and the picture is not kept"); }
	{
		D d;
		d(UP);
		d("picture up off score=70\npicture up mfx score=74");
		for (int i = 0; i < 3; i++) d("sample up off gpu=2\nsample up mfx gpu=1");
		check(d.uses("up", "off"), "a still picture cannot qualify a temporal handoff", d("report"));
	}
	{ D d; d(UP); check(d.uses("up", "off"), "nothing measured: ours"); check(has(d("report"), "not measured"), "says so"); }
	{ D d; d(UP); d("measure up off gpu=1 score=70\nmeasure up mfx gpu=1 score=74 moving"); check(d.uses("up", "mfx"), "clearly better picture", d("report")); check(has(d("handoffs"), "handed up mfx instead_of=off why=\"picture +4"), "and is on the list of what to get better at", d("handoffs")); d("today up off\ndecide"); check(has(d("handoffs"), "mfx not_drawn"), "not drawn yet", d("handoffs")); }
	{ D d; d(UP); d("measure up off gpu=1 score=70\nmeasure up mfx gpu=1 score=71.4 moving"); check(d.uses("up", "off"), "a tie stays ours"); check(has(d("report"), "a tie"), "and says tie", d("report")); }
	{ D d; d(UP); d("measure up off gpu=1 score=70\nmeasure up mfx gpu=1 score=74 moving score_noise=3"); check(d.uses("up", "off"), "better, but within the noise"); }
	{ D d; d(UP); d("measure up off gpu=1 score=70\nmeasure up mfx gpu=0.5 score=70 moving"); check(d.uses("up", "mfx"), "the same picture, clearly cheaper"); }
	{ D d; d(UP); d("measure up off gpu=1 score=70\nmeasure up mfx gpu=0.95 score=70 moving"); check(d.uses("up", "off"), "a little cheaper is a tie"); }
	{ D d; d(UP); d("measure up off gpu=1 score=70\nmeasure up mfx gpu=0.2 score=68 moving"); check(d.uses("up", "off"), "cheaper, worse"); }
	{ D d; d(UP); d("measure up off gpu=1 score=70\nmeasure up mfx gpu=3.5 score=90 moving"); check(d.uses("up", "off"), "better, over the budget"); }
	{ D d; d(UP); d("measure up off gpu=1 score=70\nmeasure up mfx gpu=1 score=90"); check(d.uses("up", "off"), "over time, scored still only"); }
	{ D d; d(UP); d("measure up off gpu=1 score=70\nmeasure up mfx gpu=1 score=90 moving\nhandoff metalfx 2.5"); check(d.uses("up", "off"), "the hand-over counts", d("report")); }
	{ D d; d("machine key=M api=vulkan has=mfx\njob up default=off\nimpl off for=up ours\nimpl mfx for=up needs=mfx api=metalfx\nmeasure up off gpu=1 score=70\nmeasure up mfx gpu=1 score=90"); check(d.uses("up", "off"), "a hand-over nobody measured is refused"); }
	{ D d; d("machine key=M\njob up default=x\nimpl x for=up"); check(has(d("decide"), "error: up has nothing of ours"), "every job needs one of ours that works everywhere"); }
	{ D d; d(UP); d("measure up off gpu=1 score=70\nmeasure up mfx gpu=1 score=90 moving\nfail up mfx why=broke"); check(d.uses("up", "off"), "a failed one goes back to ours"); check(d("trial menu") == "none why=\"everything that works here is measured\"\n", "and is not tried again", d("trial menu")); }
	{ D d; d(UP); d("measure up off gpu=1 score=70\nmeasure up mfx gpu=1 score=90 moving\ntoday up off"); check(d.uses("up", "off"), "today's stays until the owner sees it"); check(has(d("report"), "until the owner sees pictures"), "and says so", d("report")); d("approve up mfx"); check(d.uses("up", "mfx"), "then it changes"); }
	{ D d; d(UP); d("today up mfx"); check(d.uses("up", "mfx"), "today's other one stays, unmeasured"); d("fail up mfx why=broke"); check(d.uses("up", "off"), "unless it breaks"); }
	{ D d; d(UP); check(has(d("nonsense"), "error"), "unknown word"); check(has(d("impl x for=nothing"), "error"), "unknown job"); check(has(d("measure up off score=2"), "error"), "no time"); check(has(d("impl x for=up place=moon"), "error"), "no place"); }
	{ D d; d(UP); d("measure up off gpu=nan score=inf"); check(d.uses("up", "off"), "nan"); }
}

static void fused() {
	const char *both = "machine key=M api=metal has=mfx\njob dn budget=2 default=own\njob up budget=2 default=off after=dn\nimpl own for=dn ours\nimpl off for=up ours\nimpl mdn for=dn,up api=metalfx temporal\nhandoff metalfx 0.1\nmeasure dn own gpu=1 score=80\nmeasure up off gpu=1 score=80\n";
	{ D d; d(both); check(d.uses("dn", "own"), "a fused one unmeasured"); check(has(d("report"), "has not been measured against"), "says so"); }
	{ D d; d(both); d("measure dn+up mdn gpu=1 score=85 moving\nmeasure dn+up own+off gpu=2 score=80"); check(d.uses("dn", "mdn") && d.uses("up", "mdn"), "a fused one that beats the pair", d("report")); check(has(d("frame"), "dn+up"), "is one step of the frame", d("frame")); }
	{ D d; d(both); d("measure dn+up mdn gpu=1.9 score=80.5 moving\nmeasure dn+up own+off gpu=2 score=80"); check(d.uses("dn", "own") && d.uses("up", "off"), "a fused one that ties"); }
}

static void places() {
	const char *t = "machine key=M api=metal has=x\njob tiles when=lag lag=4 default=gpu\nimpl gpu for=tiles ours place=gpu_compute\nimpl cpu for=tiles ours place=cpu\nmeasure tiles gpu gpu=1 score=100\nmeasure tiles cpu cpu=1.2 delay=1 score=100\n";
	{ D d; d(t); check(d.uses("tiles", "gpu"), "a place that is no faster"); }
	{ D d; d(t); d("busy gpu"); check(d.uses("tiles", "cpu"), "moved off the graphics chip while it is the slow part", d("report")); d("busy cpu"); check(d.uses("tiles", "gpu"), "and back"); }
	{ D d; d("machine key=M\njob a default=a1\nimpl a1 for=a ours place=cpu\njob b default=b1\nimpl b1 for=b ours place=gpu\njob c default=c1 after=a,b\nimpl c1 for=c ours\nmeasure a a1 cpu=2 score=1\nmeasure b b1 gpu=3 score=1\nmeasure c c1 gpu=1 score=1\n");
	  std::string f = d("frame"); check(has(f, "a1                 on the processor's fast cores, beside b"), "overlap", f); check(has(f, "3.00 to   4.00 ms  c"), "and wait for both", f); }
	{ D d; d("machine key=M\njob a default=x after=b\nimpl x for=a ours\njob b default=y after=a\nimpl y for=b ours"); check(has(d("frame"), "wait for each other"), "a circle"); }
	{ D d; d("machine key=M\njob a default=x\nimpl x for=a ours\nimpl y for=a place=gpu2\nmeasure a x gpu=1 score=9\nmeasure a y gpu=0.1 score=99"); check(d.uses("a", "x"), "no second card here"); }
}

static void hold() {
	const char *j = "machine key=M api=metal\njob ao default=cheap\nimpl cheap for=ao ours\nimpl fine for=ao ours\njob units default=u1 matter=0\nimpl u1 for=units ours\nimpl u2 for=units ours\nmeasure ao cheap gpu=1 score=60\nmeasure ao fine gpu=4 score=80\nmeasure units u1 gpu=4 score=90\nmeasure units u2 gpu=1 score=89.9\n";
	{ D d; d(j); d("target 60\nrest gpu=2 cpu=3\nmeasure units u2 gpu=1 score=50"); check(d.uses("ao", "fine") && d.uses("units", "u1"), "60: all of it fits", d("report")); d("target 120"); check(d.uses("ao", "cheap") && d.uses("units", "u1"), "120: least seen first, units never", d("report")); }
	{ D d; d(j); d("target 60\nrest gpu=2 cpu=30"); check(d.uses("ao", "fine"), "a slow processor does not make it ugly"); check(has(d("report"), "the processor is the slow part"), "and says so"); }
	{ D d; d(j); d("target 60\nrest gpu=40"); d("decide"); check(has(d("report"), "out of reach"), "out of reach"); }
	{ D d; d(j); d("rest gpu=0"); d("target 30"); std::string a = d("decide"); d("target 60"); check(a == d("decide"), "a fast machine looks the same at 30 and 60"); }
}

static void keeping() {
	D a; a(UP); a("measure up off gpu=1 score=70\nmeasure up mfx gpu=1 score=90 moving\napprove up mfx\nstart up mfx");
	std::string kept = a("keep");
	{ D d; d(UP); d(kept); check(d.uses("up", "off"), "it died while it was tried: ours", d("report")); }
	{ D d; d("machine key=other api=metal has=mfx\njob up budget=3 default=off\nimpl off for=up ours\nimpl mfx for=up needs=mfx api=metalfx temporal\nhandoff metalfx 0\n"); check(has(d(kept), "measured anew"), "another machine or version"); check(d.uses("up", "off"), "measures anew"); d("measure up off gpu=1 score=70\nmeasure up mfx gpu=1 score=90 moving"); check(d.uses("up", "mfx"), "and tries the failed one again"); }
	a("ran up mfx"); kept = a("keep");
	{ D d; d(UP); d(kept); check(d.uses("up", "mfx"), "kept and read"); check(d("keep") == kept, "the same again", d("keep")); }
	{ D d; d(UP); std::string order; for (int i = 0; i < 7; i++) { std::string t = d("trial menu"); order += t; if (has(t, "none")) break; std::string k = has(t, " off ") ? "off" : "mfx"; d("start up " + k); d("ran up " + k); d("sample up " + k + " gpu=1 score=70 moving"); }
	  check(has(order, "up off round=1\ntrial up mfx round=1\ntrial up off round=2") && has(order, "none"), "in turn, three rounds", order); check(has(d("trial fight"), "only in a menu"), "never in a fight"); }
}

static void play() {
	D d; d(UP); d("job up budget=3 default=off least=60\nimpl ugly for=up ours\nmeasure up off gpu=5 score=70\nmeasure up mfx gpu=3 score=66 moving\nmeasure up ugly gpu=0 score=50 moving\ntoday up off"); d("decide");
	auto run = [&](int n, float gpu, int can) { for (int i = 0; i < n; i++) if (dispatcher_frame(d.d, 4, gpu, 16.7f, can)) return i; return -1; };
	{ D t; t("job r default=a\nimpl a for=r ours\nimpl b for=r ours\nmeasure r a gpu=5 score=70\nmeasure r b gpu=1 score=70 moving\ntoday r a\nstill r\ndecide"); int n = 0; for (int i = 0; i < 2000; i++) n += dispatcher_frame(t.d, 4, 20, 16.7f, 1); check(n == 0, "a job that is still stays"); }
	check(run(250, 20, 1) < 0, "what is seen does not go at once"); check(run(600, 20, 1) >= 0, "late for long: it does, as the frame rate was asked for", d("report"));
	std::string w = d("switch"); check(has(w, "from=off to=mfx"), "the one that loses least, and nothing under the job's least", w);
	check(run(1500, 20, 1) < 0, "not the ugly one, ever", d("report")); check(run(4000, 8, 1) >= 0 && has(d("switch"), "to=off"), "and back with room");
	D f; f("machine key=M\njob r default=a\nimpl a for=r ours\nimpl b for=r ours temporal\nmeasure r a gpu=5 score=70 score_noise=0.2\nmeasure r b gpu=1 score=69.5 moving\ntoday r a\ndecide\napprove r b");
	auto go = [&](int n, float gpu, int can) { for (int i = 0; i < n; i++) if (dispatcher_frame(f.d, 4, gpu, 16.7f, can)) return i; return -1; };
	check(go(600, 14, 1) < 0, "in time: nothing moves", f("report"));
	check(go(600, 20, 0) < 0, "late, but never in a shot");
	check(go(60, 20, 1) >= 0, "late: the cheaper one");
	{ D t; t("job r default=a\nimpl a for=r ours\nimpl b for=r ours\nmeasure r a gpu=5 score=70\nmeasure r b gpu=1 score=70 moving\ndecide\ntoday r a\ndecide");
	  for (int i = 0; i < 600; i++) dispatcher_frame(t.d, 4, 20, 16.7f, 0);
	  for (int i = 0; i < 200; i++) dispatcher_frame(t.d, 4, 8, 16.7f, 0);
	  check(!dispatcher_frame(t.d, 4, 8, 16.7f, 1), "one that waited is dropped when the frames are in time again"); }
	std::string s = f("switch"); check(has(s, "switch r from=a to=b reset_history"), "with its history reset", s);
	check(go(100, 20, 1) < 0, "then it settles");
	check(go(1000, 13, 1) < 0, "no room yet to go back");
	int back = go(3000, 8, 1); check(back >= 500, "back only after a long time of room"); s = f("switch"); check(has(s, "from=b to=a"), "back", s);
	check(go(900, 20, 1) >= 0, "late again"); f("switch");
	int later = go(6000, 8, 1); check(later > back + 400, "a job that bounces waits twice as long");
}

// Every made-up machine: its file says what it has and what was measured on it, and "expect" what it chooses.
static void machines(const std::string &folder, const std::string &jobs_file) {
	// (the game's own jobs, from between the quotes of its file)
	std::ifstream jobs(jobs_file);
	std::stringstream whole; whole << jobs.rdbuf();
	std::string job_text = whole.str();
	size_t from = job_text.find("\"\"\""), to = job_text.rfind("\"\"\"");
	check(from != std::string::npos && to > from, "the jobs file", jobs_file);
	if (to <= from || from == std::string::npos) return;
	job_text = job_text.substr(from + 3, to - from - 3);
	for (const char *name : {"mac_intel_2015", "mac_m1", "mac_m5_max", "pc_amd_windows", "pc_nvidia_windows", "pc_nvidia_linux", "pc_intel_arc_windows", "pc_old_no_vulkan"}) {
		std::ifstream file(folder + "/" + name + ".txt");
		check(file.good(), name);
		std::string line, text, expects;
		while (std::getline(file, line)) (line.rfind("expect ", 0) == 0 ? expects : text) += line + "\n";
		D d;
		std::string first = text.substr(0, text.find('\n') + 1), errors = d(first + job_text + text.substr(first.size()));
		check(errors.empty(), name, errors);
		std::string got = d("decide");
		check(!has(got, "error"), name, got);
		printf("%s\n", name);
		std::stringstream lines(expects);
		while (std::getline(lines, line)) {
			std::string want = line.substr(7);
			check(has(got, ("use " + want + "\n").c_str()), (std::string(name) + " " + want).c_str(), d("report"));
			std::string job = want.substr(0, want.find(' ')), r = d("report " + job);
			printf("  %-36s %s\n", want.c_str(), r.substr(r.find('\n') + 1, r.find('\n', r.find('\n') + 1) - r.find('\n') - 1).c_str());
		}
	}
}

int main(int argc, char **argv) {
	rules(); fused(); places(); hold(); keeping(); play();
	machines(argc > 1 ? argv[1] : "tests/machines", argc > 2 ? argv[2] : "../godot/foundation/dispatcher_jobs_v1.gd");
	printf("DISPATCHER_TEST_%s %d checks, %d failed\n", bad ? "FAIL" : "PASS", checks, bad);
	return bad ? 1 : 0;
}
