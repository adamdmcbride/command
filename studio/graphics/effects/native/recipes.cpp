// Effects as text. See effects.fx for the form.
#include "stage.h"

#include <sstream>

namespace fx {
namespace {

const char *const NAMES[] = { "flash", "fire", "smoke", "dust", "sparks", "embers", "shock", "debris", "light", "scar", "haze" };

Color hex(uint32_t v) {
	auto line = [](uint32_t b) { // sRGB to linear light
		float f = (b & 255) / 255.0f;
		return f <= 0.04045f ? f / 12.92f : std::pow((f + 0.055f) / 1.055f, 2.4f);
	};
	return Color(line(v >> 16), line(v >> 8), line(v));
}

// what one word of each kind already gives, for an effect about 1 metre across
Part usual(Make m) {
	Part p;
	p.make = m;
	switch (m) {
		case Make::FLASH:
			p.life = { 0.14f, 0.18f };
			p.size = { 1.6f, 1.8f };
			p.grow = 1.3f;
			p.bright = 10;
			p.color = hex(0xffd9a0);
			break;
		case Make::FIRE:
			p.count = { 12, 16 };
			p.life = { 0.5f, 1.0f };
			p.size = { 0.3f, 0.5f };
			p.speed = { 0.6f, 2.2f };
			p.spin = { -0.8f, 0.8f };
			p.radius = 0.15f;
			p.grow = 2.0f;
			p.drag = 3;
			p.gravity = -0.8f;
			p.bright = 2.2f;
			p.heat = 1;
			p.opacity = 0.9f;
			p.color = hex(0xff9a3c);
			p.smoke = hex(0x4a4642);
			break;
		case Make::SMOKE:
			p.count = { 6, 9 };
			p.life = { 1.6f, 2.8f };
			p.size = { 0.35f, 0.55f };
			p.speed = { 0.3f, 1.0f };
			p.spin = { -0.4f, 0.4f };
			p.radius = 0.2f;
			p.grow = 2.6f;
			p.drag = 1.5f;
			p.gravity = -0.5f;
			p.opacity = 0.7f;
			p.smoke = hex(0x7c766e);
			break;
		case Make::DUST:
			p.count = { 14, 18 };
			p.life = { 0.8f, 1.6f };
			p.size = { 0.25f, 0.4f };
			p.speed = { 1.6f, 3.2f };
			p.spin = { -0.4f, 0.4f };
			p.radius = 0.3f;
			p.grow = 2.6f;
			p.drag = 2.6f;
			p.gravity = -0.1f;
			p.opacity = 0.5f;
			p.flat = true;
			p.smoke = hex(0xa8957a);
			break;
		case Make::SPARKS:
			p.count = { 20, 28 };
			p.life = { 0.35f, 0.9f };
			p.size = { 0.015f, 0.03f };
			p.speed = { 3, 9 };
			p.grow = 1;
			p.drag = 1.2f;
			p.gravity = 9.8f;
			p.stretch = 0.05f;
			p.bright = 9;
			p.color = hex(0xffb45a);
			break;
		case Make::EMBERS:
			p.count = { 10, 14 };
			p.life = { 0.8f, 2.0f };
			p.size = { 0.03f, 0.06f };
			p.speed = { 0.5f, 2.0f };
			p.radius = 0.3f;
			p.drag = 1.5f;
			p.gravity = -0.6f;
			p.bright = 7;
			p.color = hex(0xff8a3a);
			break;
		case Make::SHOCK:
			p.life = { 0.4f, 0.4f };
			p.size = { 0.4f, 0.4f };
			p.grow = 7;
			p.bright = 0.7f;
			p.color = hex(0xffe0b8);
			break;
		case Make::DEBRIS:
			p.count = { 7, 10 };
			p.life = { 1.8f, 3.2f };
			p.size = { 0.05f, 0.12f };
			p.speed = { 2.5f, 5.5f };
			p.spin = { 4, 16 };
			p.spread = 65;
			p.gravity = 9.8f;
			p.bright = 0;
			p.heat = 0.5f;
			p.color = hex(0xff7a2a);
			p.smoke = hex(0x4c4844);
			break;
		case Make::LIGHT:
			p.life = { 0.5f, 0.5f };
			p.range = 8;
			p.bright = 5;
			p.color = hex(0xffb870);
			break;
		case Make::SCAR:
			p.life = { 40, 40 };
			p.size = { 1.2f, 1.4f };
			p.bright = 2.5f;
			p.heat = 2.5f; // seconds it glows
			p.opacity = 0.9f;
			p.color = hex(0xff6a20);
			p.smoke = hex(0x1a1714);
			break;
		case Make::HAZE:
			p.life = { 0.5f, 0.5f };
			p.size = { 3, 3 };
			break;
		default:
			break;
	}
	return p;
}

} // namespace

bool read_number(const std::string &s, float &v) {
	char *end = nullptr;
	v = std::strtof(s.c_str(), &end);
	return end != s.c_str() && *end == 0 && std::isfinite(v);
}

bool read_range(const std::string &s, Range &r) {
	size_t dots = s.find("..");
	if (dots == std::string::npos) {
		return read_number(s, r.a) && read_number(s, r.b);
	}
	return read_number(s.substr(0, dots), r.a) && read_number(s.substr(dots + 2), r.b);
}

bool read_color(const std::string &s, Color &c) {
	char *end = nullptr;
	uint32_t v = s.size() == 7 && s[0] == '#' ? uint32_t(std::strtoul(s.c_str() + 1, &end, 16)) : 0;
	if (!end || *end) {
		return false;
	}
	c = hex(v);
	return true;
}

namespace {

// "" when the word and its value were taken
std::string take(Part &p, const std::string &key, const std::string &value) {
	struct {
		const char *key;
		Range *r;
		float *f;
	} const known[] = { { "count", &p.count, nullptr }, { "life", &p.life, nullptr }, { "size", &p.size, nullptr }, { "speed", &p.speed, nullptr },
		{ "spin", &p.spin, nullptr }, { "delay", nullptr, &p.delay }, { "rate", nullptr, &p.rate }, { "for", nullptr, &p.during },
		{ "grow", nullptr, &p.grow }, { "spread", nullptr, &p.spread }, { "radius", nullptr, &p.radius }, { "gravity", nullptr, &p.gravity },
		{ "drag", nullptr, &p.drag }, { "stretch", nullptr, &p.stretch }, { "up", nullptr, &p.up }, { "bright", nullptr, &p.bright },
		{ "heat", nullptr, &p.heat }, { "wear", nullptr, &p.wear }, { "opacity", nullptr, &p.opacity }, { "range", nullptr, &p.range },
		{ "strength", nullptr, &p.strength } };
	for (auto &k : known) {
		if (key == k.key) {
			bool ok = k.r ? read_range(value, *k.r) : read_number(value, *k.f);
			return ok ? "" : "'" + value + "' is not a number" + (k.r ? " or a range like 1..2" : "");
		}
	}
	if (key == "color" || key == "smoke") {
		return read_color(value, key == "color" ? p.color : p.smoke) ? "" : "'" + value + "' is not a colour like #ff8030";
	}
	if (key == "flat") {
		p.flat = value == "yes";
		return value == "yes" || value == "no" ? "" : "flat is yes or no";
	}
	std::string all = "no '" + key + "'; there is";
	for (auto &k : known) {
		all += std::string(" ") + k.key;
	}
	return all + " color smoke flat";
}

} // namespace

std::string read_recipes(const std::string &text, std::vector<Recipe> &into) {
	std::string faults, line;
	std::istringstream lines(text);
	Recipe *now = nullptr;
	for (int at = 1; std::getline(lines, line); at++) {
		auto fault = [&](const std::string &what) { faults += "line " + std::to_string(at) + ": " + what + "\n"; };
		std::istringstream in(line);
		std::vector<std::string> words;
		for (std::string w; in >> w && w != "#" && (w[0] != '#' || !words.empty());) {
			words.push_back(w);
		}
		if (words.empty()) {
			continue;
		}
		if (words[0] == "effect") {
			if (words.size() != 2) {
				fault("an effect has one name: effect NAME");
				now = nullptr;
				continue;
			}
			into.push_back({ words[1], {} });
			now = &into.back();
			continue;
		}
		int make = -1;
		for (int i = 0; i < int(Make::COUNT); i++) {
			if (words[0] == NAMES[i]) {
				make = i;
			}
		}
		if (make < 0) {
			std::string all;
			for (auto n : NAMES) {
				all += std::string(" ") + n;
			}
			fault("no '" + words[0] + "'; there is" + all);
			continue;
		}
		if (!now) {
			fault("'" + words[0] + "' comes after a line 'effect NAME'");
			continue;
		}
		if (now->parts.size() == 16) {
			fault("an effect has 16 parts at most");
			continue;
		}
		Part p = usual(Make(make));
		if (words.size() % 2 == 0) {
			fault("'" + words.back() + "' has no value");
		}
		for (size_t i = 1; i + 1 < words.size(); i += 2) {
			std::string wrong = take(p, words[i], words[i + 1]);
			if (!wrong.empty()) {
				fault(wrong);
			}
		}
		// values that would stop the game or hang it
		p.life.a = std::max(p.life.a, 0.01f);
		p.life.b = std::max(p.life.b, 0.01f);
		p.rate = std::clamp(p.rate, 0.0f, 2000.0f);
		p.count.a = std::clamp(p.count.a, 0.0f, 2000.0f);
		p.count.b = std::clamp(p.count.b, 0.0f, 2000.0f);
		now->parts.push_back(p);
	}
	return faults;
}

} // namespace fx
