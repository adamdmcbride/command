// Command Engine: 0 A.D. compatibility layer tests. GPL v2 or later.
//
//   zeroad_tests [path/to/commands.txt]
// The optional replay is a real 0 A.D. replay; without it that check is skipped.
#include <algorithm>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>

#include "zeroad/fixed.h"
#include "zeroad/param_node.h"
#include "zeroad/replay.h"
#include "zeroad/template_loader.h"
#include "zeroad/xml.h"

using namespace zeroad;

static int g_failed = 0;
static int g_checks = 0;

#define CHECK(cond) do { ++g_checks; if (!(cond)) { ++g_failed; std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); } } while (0)
#define CHECK_EQ(a, b) do { ++g_checks; const auto va = (a); const auto vb = (b); if (!(va == vb)) { ++g_failed; std::printf("FAIL %s:%d: %s == %s\n", __FILE__, __LINE__, #a, #b); } } while (0)

static std::string Str(const ParamNode* n) { return n ? n->Value() : std::string("<missing>"); }

static ParamNode Layers(std::initializer_list<const char*> xmls) {
	ParamNode node;
	for (const char* x : xmls) {
		XmlElement e;
		std::string err;
		if (!ParseXml(x, e, err)) { std::printf("XML: %s\n", err.c_str()); ++g_failed; continue; }
		node.ApplyLayer(e);
	}
	return node;
}

static void TestFixed() {
	CHECK_EQ(Fixed::FromString("1").value, 65536);
	CHECK_EQ(Fixed::FromString("0.1").value, 6553);   // truncated, not rounded
	CHECK_EQ(Fixed::FromString("0.3").value, 19660);
	CHECK_EQ(Fixed::FromString("-2.5").value, -163840);
	CHECK_EQ(Fixed::FromString("+.5").value, 32768);
	CHECK_EQ(Fixed::FromString(" 5").value, 0);       // no whitespace skipping
	CHECK_EQ(Fixed::FromString("12abc").value, 12 * 65536);
	CHECK_EQ(Fixed::FromString("1e3").value, 65536);
	CHECK_EQ(Fixed::FromString("0.123456789").value, Fixed::FromString("0.12345").value);  // five digits
	CHECK_EQ(Fixed::FromString("").value, 0);

	CHECK_EQ(Fixed::FromRaw(6553).ToString(), std::string("0.1"));
	CHECK_EQ(Fixed::FromRaw(32768).ToString(), std::string("0.5"));
	CHECK_EQ(Fixed::FromInt(-3).ToString(), std::string("-3"));
	CHECK_EQ(Fixed::FromString("-2.5").ToString(), std::string("-2.5"));
	CHECK_EQ(Fixed::FromString("1.25").ToString(), std::string("1.25"));
	// every fraction survives a round trip through its own string
	bool roundTrip = true;
	for (int32_t raw = -70000; raw <= 70000; raw += 7)
		if (Fixed::FromString(Fixed::FromRaw(raw).ToString()).value != raw) roundTrip = false;
	CHECK(roundTrip);

	CHECK_EQ(Fixed::FromString("-2.5").ToIntRoundToNearest(), -2);  // halves go up
	CHECK_EQ(Fixed::FromString("-2.6").ToIntRoundToNearest(), -3);
	CHECK_EQ(Fixed::FromString("2.5").ToIntRoundToNearest(), 3);
	CHECK_EQ(Fixed::FromRaw(-1).Multiply(Fixed::FromRaw(1)).value, -1);  // floor
	CHECK_EQ(Fixed::FromString("1.5").Multiply(Fixed::FromString("1.5")).ToString(), std::string("2.25"));
}

static void TestXml() {
	XmlElement e;
	std::string err;
	CHECK(ParseXml("<?xml version=\"1.0\"?>\n<!-- c -->\n<Entity parent=\"a&amp;b\">\n  <A x='1'>  hi &lt;there&gt; &#65;&#x42;  </A>\n  <B/><C><![CDATA[ <raw> ]]></C>\n</Entity>\n", e, err));
	CHECK_EQ(e.name, std::string("Entity"));
	CHECK_EQ(*e.Attribute("parent"), std::string("a&b"));
	CHECK_EQ(e.children.size(), size_t(3));
	CHECK_EQ(e.children[0].text, std::string("hi <there> AB"));
	CHECK_EQ(*e.children[0].Attribute("x"), std::string("1"));
	CHECK_EQ(e.children[2].text, std::string("<raw>"));
	CHECK(!ParseXml("<a><b></a>", e, err));
	CHECK(!ParseXml("<a>&nope;</a>", e, err));
	CHECK(!ParseXml("<a/><b/>", e, err));
}

static void TestParamNode() {
	// plain values, child order sorted, attributes as @children
	ParamNode n = Layers({"<Entity a='1'><Z>z</Z><Health><Max>100</Max></Health></Entity>"});
	CHECK_EQ(Str(n.Find("Entity/Health/Max")), std::string("100"));
	CHECK_EQ(Str(n.Find("Entity/@a")), std::string("1"));
	CHECK_EQ(n.Dump(), std::string("Entity=\nEntity/@a=1\nEntity/Health=\nEntity/Health/Max=100\nEntity/Z=z\n"));

	// override, disable, replace
	n = Layers({
		"<Entity><Health><Max>100</Max><Regen>1</Regen></Health><Cost><Food>50</Food><Wood>20</Wood></Cost><Armour>x</Armour></Entity>",
		"<Entity><Health><Max>150</Max></Health><Cost replace=''><Stone>5</Stone></Cost><Armour disable=''/></Entity>"});
	CHECK_EQ(Str(n.Find("Entity/Health/Max")), std::string("150"));
	CHECK_EQ(Str(n.Find("Entity/Health/Regen")), std::string("1"));
	CHECK(n.Find("Entity/Cost/Food") == nullptr);
	CHECK_EQ(Str(n.Find("Entity/Cost/Stone")), std::string("5"));
	CHECK(n.Find("Entity/Cost/@replace") == nullptr);
	CHECK(n.Find("Entity/Armour") == nullptr);

	// merge applies only when present and keeps the text
	n = Layers({"<Entity><A>old<X>1</X></A></Entity>", "<Entity><A merge=''>new<Y>2</Y></A><B merge=''><Y>2</Y></B></Entity>"});
	CHECK_EQ(Str(n.Find("Entity/A")), std::string("old"));
	CHECK_EQ(Str(n.Find("Entity/A/X")), std::string("1"));
	CHECK_EQ(Str(n.Find("Entity/A/Y")), std::string("2"));
	CHECK(n.Find("Entity/B") == nullptr);

	// filtered keeps only the named children (attributes survive)
	n = Layers({"<Entity><A/><B>b</B><C/></Entity>", "<Entity filtered='' k='v'><B/></Entity>"});
	CHECK(n.Find("Entity/A") == nullptr);
	CHECK(n.Find("Entity/C") == nullptr);
	CHECK(n.Find("Entity/B") != nullptr);
	CHECK_EQ(Str(n.Find("Entity/@k")), std::string("v"));

	// ops in fixed point
	n = Layers({"<Entity><Speed>9</Speed><Hp>100</Hp><Pop>3</Pop><New op='add'>2</New></Entity>",
		"<Entity><Speed op='mul'>1.1</Speed><Hp op='add'>-12.5</Hp><Pop op='mul_round'>0.5</Pop></Entity>"});
	CHECK_EQ(Str(n.Find("Entity/Speed")), Fixed::FromInt(9).Multiply(Fixed::FromString("1.1")).ToString());
	CHECK_EQ(Str(n.Find("Entity/Hp")), std::string("87.5"));
	CHECK_EQ(Str(n.Find("Entity/Pop")), std::string("2"));  // 1.5 rounds half up
	CHECK_EQ(Str(n.Find("Entity/New")), std::string("2"));
	CHECK(n.Find("Entity/Speed/@op") == nullptr);

	// tokens
	n = Layers({"<Entity><C datatype='tokens'>a b c</C></Entity>",
		"<Entity><C datatype='tokens'>-b d a -x -d d</C></Entity>"});
	// "-b" drops b; "d" appends; "a" already old; "-x" warns; "-d" drops d; "d" not in old list: appends
	CHECK_EQ(Str(n.Find("Entity/C")), std::string("a c d"));
	CHECK_EQ(Str(n.Find("Entity/C/@datatype")), std::string("tokens"));
	n = Layers({"<Entity><C datatype='tokens'>a b</C></Entity>", "<Entity><C datatype='tokens' replace=''>z  y</C></Entity>"});
	CHECK_EQ(Str(n.Find("Entity/C")), std::string("z y"));
}

static void WriteFile(const std::filesystem::path& p, const std::string& text) {
	std::filesystem::create_directories(p.parent_path());
	std::ofstream(p, std::ios::binary) << text;
}

static void TestTemplateLoader(const std::filesystem::path& scratch) {
	namespace fs = std::filesystem;
	const fs::path pub = scratch / "public", user = scratch / "user";
	fs::remove_all(scratch);
	const fs::path t = pub / "simulation/templates";
	WriteFile(t / "template_unit.xml", "<Entity><Health><Max>100</Max></Health><Identity><Classes datatype='tokens'>Unit</Classes></Identity></Entity>");
	WriteFile(t / "template_unit_infantry.xml", "<Entity parent='template_unit'><Identity><Classes datatype='tokens'>Infantry</Classes></Identity></Entity>");
	WriteFile(t / "units/athen/infantry_spearman_b.xml", "<Entity parent='template_unit_infantry'><Health><Max op='mul'>1.5</Max></Health></Entity>");
	WriteFile(t / "mixins/garrisonable.xml", "<Entity><Garrisonable><Size>1</Size></Garrisonable></Entity>");
	WriteFile(t / "special/filter/preview.xml", "<Entity filtered=''><Identity merge=''/></Entity>");
	WriteFile(t / "loop_a.xml", "<Entity parent='loop_b'/>");
	WriteFile(t / "loop_b.xml", "<Entity parent='loop_a'/>");
	// a user mod overriding a public file
	WriteFile(user / "simulation/templates/template_unit.xml", "<Entity><Health><Max>80</Max></Health><Identity><Classes datatype='tokens'>Unit Organic</Classes></Identity></Entity>");

	Vfs vfs;
	vfs.Mount(pub.string());
	TemplateLoader loader(vfs);
	const ParamNode* s = loader.Load("units/athen/infantry_spearman_b");
	CHECK(s != nullptr);
	CHECK_EQ(Str(s ? s->Find("Entity/Health/Max") : nullptr), std::string("150"));
	CHECK_EQ(Str(s ? s->Find("Entity/Identity/Classes") : nullptr), std::string("Unit Infantry"));
	CHECK_EQ(Str(s ? s->Find("Entity/@parent") : nullptr), std::string("template_unit_infantry"));

	// mixin resolved from mixins/, right side first, then the left on top
	const ParamNode* m = loader.Load("garrisonable|units/athen/infantry_spearman_b");
	CHECK(m && m->Find("Entity/Garrisonable/Size"));
	CHECK_EQ(Str(m ? m->Find("Entity/Health/Max") : nullptr), std::string("150"));
	// a filter keeps only Identity
	const ParamNode* p = loader.Load("preview|units/athen/infantry_spearman_b");
	CHECK(p && p->Find("Entity/Identity/Classes") && !p->Find("Entity/Health"));

	CHECK(loader.Load("loop_a") == nullptr);
	CHECK(loader.Error().find("infinite inheritance loop") != std::string::npos);
	CHECK(loader.Load("nope") == nullptr);
	CHECK(loader.Load("actor|props/x.xml") == nullptr);
	CHECK(loader.TemplateExists("preview|units/athen/infantry_spearman_b"));
	const auto found = loader.FindTemplates();
	CHECK_EQ(found.size(), size_t(3));  // loop_a, loop_b, the spearman
	CHECK(std::find(found.begin(), found.end(), "units/athen/infantry_spearman_b") != found.end());

	Vfs modded;
	modded.Mount(pub.string());
	modded.Mount(user.string());
	TemplateLoader moddedLoader(modded);
	const ParamNode* u = moddedLoader.Load("units/athen/infantry_spearman_b");
	CHECK_EQ(Str(u ? u->Find("Entity/Health/Max") : nullptr), std::string("120"));
	CHECK_EQ(Str(u ? u->Find("Entity/Identity/Classes") : nullptr), std::string("Unit Organic Infantry"));
	fs::remove_all(scratch);
}

static void TestReplay(const char* path) {
	Replay r;
	std::string err;
	const char* sample =
		"start {\"engine_version\":\"0.27.0\",\"map\":\"maps/skirmishes/x\"}\n"
		"turn 0 200\nend\nhash 00ff\n"
		"turn 1 200\ncmd 1 {\"type\":\"walk\",\"entities\":[5],\"x\":1.5,\"z\":2}\ncmd 2 {\"type\":\"stop\"}\nend\nhash-quick 0a0b\n";
	CHECK(ParseReplay(sample, r, err));
	CHECK_EQ(r.EngineVersion(), std::string("0.27.0"));
	CHECK_EQ(r.turns.size(), size_t(2));
	CHECK_EQ(r.turns[1].commands.size(), size_t(2));
	CHECK_EQ(r.turns[1].commands[0].parsed.Str("type", ""), std::string("walk"));
	CHECK(r.turns[1].quickHash && !r.turns[0].quickHash);
	CHECK_EQ(r.turns[0].hash, std::string("00ff"));
	CHECK(!ParseReplay("turn 0 200\ncmd 1 {}\n", r, err));
	CHECK(!ParseReplay("cmd 1 {}\n", r, err));

	if (!path) { std::printf("ZEROAD_REAL_REPLAY_SKIPPED (no path given)\n"); return; }
	std::ifstream in(path, std::ios::binary);
	if (!in) { std::printf("ZEROAD_REAL_REPLAY_SKIPPED (%s not readable)\n", path); return; }
	std::ostringstream ss;
	ss << in.rdbuf();
	const bool parsed = ParseReplay(ss.str(), r, err);
	CHECK(parsed);
	if (!parsed) std::printf("replay: %s\n", err.c_str());
	size_t cmds = 0, full = 0;
	for (const ReplayTurn& t : r.turns) { cmds += t.commands.size(); full += !t.hash.empty() && !t.quickHash; }
	std::printf("real replay: engine %s, map %s, %zu turns, %zu commands, %zu full hashes\n",
		r.EngineVersion().c_str(), r.Map().c_str(), r.turns.size(), cmds, full);
	CHECK(!r.turns.empty());
}

int main(int argc, char** argv) {
	TestFixed();
	TestXml();
	TestParamNode();
	TestTemplateLoader(std::filesystem::temp_directory_path() / ("zeroad_tests_" + std::to_string(static_cast<long long>(std::hash<std::string>{}(argv[0]) & 0xffffff))));
	TestReplay(argc > 1 ? argv[1] : nullptr);
	std::printf("%s: %d checks, %d failed\n", g_failed ? "ZEROAD_TESTS_FAIL" : "ZEROAD_TESTS_PASS", g_checks, g_failed);
	return g_failed ? 1 : 0;
}
