// Command Engine: 0 A.D. compatibility layer. GPL v2 or later.
#include "zeroad/xml.h"

#include <cstdint>
#include <cstdlib>

namespace zeroad {

const std::string* XmlElement::Attribute(std::string_view key) const {
	for (const auto& [k, v] : attributes)
		if (k == key) return &v;
	return nullptr;
}

namespace {

bool IsSpace(char c) { return c == ' ' || c == '\t' || c == '\n' || c == '\r'; }
bool IsNameChar(char c) {
	return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') ||
		c == '_' || c == '-' || c == '.' || c == ':' || static_cast<unsigned char>(c) >= 0x80;
}

void AppendUtf8(std::string& out, uint32_t cp) {
	if (cp < 0x80) out += static_cast<char>(cp);
	else if (cp < 0x800) { out += static_cast<char>(0xC0 | (cp >> 6)); out += static_cast<char>(0x80 | (cp & 0x3F)); }
	else if (cp < 0x10000) { out += static_cast<char>(0xE0 | (cp >> 12)); out += static_cast<char>(0x80 | ((cp >> 6) & 0x3F)); out += static_cast<char>(0x80 | (cp & 0x3F)); }
	else { out += static_cast<char>(0xF0 | (cp >> 18)); out += static_cast<char>(0x80 | ((cp >> 12) & 0x3F)); out += static_cast<char>(0x80 | ((cp >> 6) & 0x3F)); out += static_cast<char>(0x80 | (cp & 0x3F)); }
}

std::string_view Trim(std::string_view s) {
	size_t a = 0, b = s.size();
	while (a < b && IsSpace(s[a])) ++a;
	while (b > a && IsSpace(s[b - 1])) --b;
	return s.substr(a, b - a);
}

struct Parser {
	std::string_view t;
	size_t p = 0;
	std::string error;

	bool Fail(const std::string& what) {
		if (error.empty()) {
			size_t line = 1;
			for (size_t i = 0; i < p && i < t.size(); ++i) if (t[i] == '\n') ++line;
			error = what + " at line " + std::to_string(line);
		}
		return false;
	}
	bool StartsWith(std::string_view s) const { return t.substr(p, s.size()) == s; }
	void SkipSpace() { while (p < t.size() && IsSpace(t[p])) ++p; }

	bool SkipUntil(std::string_view end) {
		const size_t at = t.find(end, p);
		if (at == std::string_view::npos) return Fail("unterminated " + std::string(end));
		p = at + end.size();
		return true;
	}

	// Comments, processing instructions, DOCTYPE (no internal subset with '>').
	bool SkipMisc() {
		for (;;) {
			SkipSpace();
			if (StartsWith("<!--")) { if (!SkipUntil("-->")) return false; }
			else if (StartsWith("<?")) { if (!SkipUntil("?>")) return false; }
			else if (StartsWith("<!DOCTYPE")) {
				int depth = 0;
				for (; p < t.size(); ++p) {
					if (t[p] == '[') ++depth; else if (t[p] == ']') --depth;
					else if (t[p] == '>' && depth == 0) { ++p; break; }
				}
			} else return true;
		}
	}

	bool Name(std::string& out) {
		const size_t start = p;
		while (p < t.size() && IsNameChar(t[p])) ++p;
		if (p == start) return Fail("expected a name");
		out.assign(t.substr(start, p - start));
		return true;
	}

	bool Decode(std::string_view raw, std::string& out) {
		out.clear();
		for (size_t i = 0; i < raw.size(); ++i) {
			if (raw[i] != '&') { out += raw[i]; continue; }
			const size_t semi = raw.find(';', i);
			if (semi == std::string_view::npos) return Fail("bad entity");
			const std::string_view ent = raw.substr(i + 1, semi - i - 1);
			if (ent == "lt") out += '<';
			else if (ent == "gt") out += '>';
			else if (ent == "amp") out += '&';
			else if (ent == "quot") out += '"';
			else if (ent == "apos") out += '\'';
			else if (!ent.empty() && ent[0] == '#') {
				const bool hex = ent.size() > 1 && (ent[1] == 'x' || ent[1] == 'X');
				const std::string digits(ent.substr(hex ? 2 : 1));
				char* stop = nullptr;
				const unsigned long cp = std::strtoul(digits.c_str(), &stop, hex ? 16 : 10);
				if (digits.empty() || *stop != '\0' || cp > 0x10FFFF) return Fail("bad character reference");
				AppendUtf8(out, static_cast<uint32_t>(cp));
			} else return Fail("unknown entity &" + std::string(ent) + ";");
			i = semi;
		}
		return true;
	}

	bool Element(XmlElement& e) {
		if (p >= t.size() || t[p] != '<') return Fail("expected '<'");
		++p;
		if (!Name(e.name)) return false;
		for (;;) {
			SkipSpace();
			if (p >= t.size()) return Fail("unterminated tag");
			if (t[p] == '/') {
				if (!StartsWith("/>")) return Fail("expected '/>'");
				p += 2;
				return true;
			}
			if (t[p] == '>') { ++p; break; }
			std::string key, value;
			if (!Name(key)) return false;
			SkipSpace();
			if (p >= t.size() || t[p] != '=') return Fail("expected '=' after attribute " + key);
			++p;
			SkipSpace();
			if (p >= t.size() || (t[p] != '"' && t[p] != '\'')) return Fail("expected a quoted value");
			const char q = t[p++];
			const size_t end = t.find(q, p);
			if (end == std::string_view::npos) return Fail("unterminated attribute value");
			if (!Decode(t.substr(p, end - p), value)) return false;
			p = end + 1;
			e.attributes.emplace_back(std::move(key), std::move(value));
		}
		std::string text, piece;
		for (;;) {
			if (p >= t.size()) return Fail("missing </" + e.name + ">");
			if (StartsWith("</")) {
				p += 2;
				std::string close;
				if (!Name(close)) return false;
				if (close != e.name) return Fail("</" + close + "> closes <" + e.name + ">");
				SkipSpace();
				if (p >= t.size() || t[p] != '>') return Fail("expected '>'");
				++p;
				e.text.assign(Trim(text));
				return true;
			}
			if (StartsWith("<!--")) { if (!SkipUntil("-->")) return false; continue; }
			if (StartsWith("<?")) { if (!SkipUntil("?>")) return false; continue; }
			if (StartsWith("<![CDATA[")) {
				p += 9;
				const size_t end = t.find("]]>", p);
				if (end == std::string_view::npos) return Fail("unterminated CDATA");
				text += t.substr(p, end - p);
				p = end + 3;
				continue;
			}
			if (t[p] == '<') {
				e.children.emplace_back();
				if (!Element(e.children.back())) return false;
				continue;
			}
			const size_t end = t.find('<', p);
			const size_t stop = end == std::string_view::npos ? t.size() : end;
			if (!Decode(t.substr(p, stop - p), piece)) return false;
			text += piece;
			p = stop;
		}
	}
};

}  // namespace

bool ParseXml(std::string_view text, XmlElement& root, std::string& error) {
	Parser ps;
	ps.t = text;
	if (ps.t.substr(0, 3) == "\xEF\xBB\xBF") ps.p = 3;  // byte order mark
	root = XmlElement{};
	if (!ps.SkipMisc() || !ps.Element(root) || !ps.SkipMisc()) { error = ps.error; return false; }
	if (ps.p != ps.t.size()) { ps.Fail("content after the root element"); error = ps.error; return false; }
	return true;
}

}  // namespace zeroad
