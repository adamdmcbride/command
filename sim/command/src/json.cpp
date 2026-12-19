// Command native simulation core. Follows Recoil's rules (GPL v2 or later).
#include "commandsim/json.h"

#include <cstdlib>

namespace commandsim {

namespace {

struct Parser {
	std::string_view text;
	size_t pos = 0;
	std::string error;

	bool Fail(const char* what) {
		if (error.empty()) error = std::string(what) + " at byte " + std::to_string(pos);
		return false;
	}

	void SkipSpace() {
		while (pos < text.size()) {
			const char c = text[pos];
			if (c == ' ' || c == '\t' || c == '\n' || c == '\r') ++pos; else break;
		}
	}

	bool Literal(std::string_view word) {
		if (text.substr(pos, word.size()) != word) return Fail("unexpected token");
		pos += word.size();
		return true;
	}

	bool ParseString(std::string& out) {
		if (pos >= text.size() || text[pos] != '"') return Fail("expected string");
		++pos;
		out.clear();
		while (pos < text.size()) {
			const char c = text[pos++];
			if (c == '"') return true;
			if (c != '\\') { out.push_back(c); continue; }
			if (pos >= text.size()) break;
			const char e = text[pos++];
			switch (e) {
				case '"': out.push_back('"'); break;
				case '\\': out.push_back('\\'); break;
				case '/': out.push_back('/'); break;
				case 'b': out.push_back('\b'); break;
				case 'f': out.push_back('\f'); break;
				case 'n': out.push_back('\n'); break;
				case 'r': out.push_back('\r'); break;
				case 't': out.push_back('\t'); break;
				case 'u': {
					if (pos + 4 > text.size()) return Fail("short unicode escape");
					unsigned code = 0;
					for (int i = 0; i < 4; ++i) {
						const char h = text[pos++];
						code <<= 4;
						if (h >= '0' && h <= '9') code |= unsigned(h - '0');
						else if (h >= 'a' && h <= 'f') code |= unsigned(h - 'a' + 10);
						else if (h >= 'A' && h <= 'F') code |= unsigned(h - 'A' + 10);
						else return Fail("bad unicode escape");
					}
					// UTF-8 encode the BMP code point (surrogate pairs are not combined)
					if (code < 0x80) {
						out.push_back(char(code));
					} else if (code < 0x800) {
						out.push_back(char(0xC0 | (code >> 6)));
						out.push_back(char(0x80 | (code & 0x3F)));
					} else {
						out.push_back(char(0xE0 | (code >> 12)));
						out.push_back(char(0x80 | ((code >> 6) & 0x3F)));
						out.push_back(char(0x80 | (code & 0x3F)));
					}
					break;
				}
				default: return Fail("bad escape");
			}
		}
		return Fail("unterminated string");
	}

	bool ParseValue(Json& out, int depth) {
		if (depth > 64) return Fail("nesting too deep");
		SkipSpace();
		if (pos >= text.size()) return Fail("unexpected end");
		const char c = text[pos];
		if (c == '{') {
			++pos;
			out.type = Json::Type::Object;
			SkipSpace();
			if (pos < text.size() && text[pos] == '}') { ++pos; return true; }
			while (true) {
				SkipSpace();
				std::string key;
				if (!ParseString(key)) return false;
				SkipSpace();
				if (pos >= text.size() || text[pos] != ':') return Fail("expected ':'");
				++pos;
				Json value;
				if (!ParseValue(value, depth + 1)) return false;
				out.object.emplace_back(std::move(key), std::move(value));
				SkipSpace();
				if (pos < text.size() && text[pos] == ',') { ++pos; continue; }
				if (pos < text.size() && text[pos] == '}') { ++pos; return true; }
				return Fail("expected ',' or '}'");
			}
		}
		if (c == '[') {
			++pos;
			out.type = Json::Type::Array;
			SkipSpace();
			if (pos < text.size() && text[pos] == ']') { ++pos; return true; }
			while (true) {
				Json value;
				if (!ParseValue(value, depth + 1)) return false;
				out.array.push_back(std::move(value));
				SkipSpace();
				if (pos < text.size() && text[pos] == ',') { ++pos; continue; }
				if (pos < text.size() && text[pos] == ']') { ++pos; return true; }
				return Fail("expected ',' or ']'");
			}
		}
		if (c == '"') {
			out.type = Json::Type::String;
			return ParseString(out.string);
		}
		if (c == 't') { out.type = Json::Type::Bool; out.boolean = true; return Literal("true"); }
		if (c == 'f') { out.type = Json::Type::Bool; out.boolean = false; return Literal("false"); }
		if (c == 'n') { out.type = Json::Type::Null; return Literal("null"); }

		// number: let strtod parse it, on a bounded copy
		size_t end = pos;
		while (end < text.size()) {
			const char d = text[end];
			if ((d >= '0' && d <= '9') || d == '-' || d == '+' || d == '.' || d == 'e' || d == 'E') ++end; else break;
		}
		if (end == pos) return Fail("unexpected character");
		const std::string token(text.substr(pos, end - pos));
		char* parsedEnd = nullptr;
		const double value = std::strtod(token.c_str(), &parsedEnd);
		if (parsedEnd == nullptr || *parsedEnd != '\0') return Fail("bad number");
		out.type = Json::Type::Number;
		out.number = value;
		pos = end;
		return true;
	}
};

const Json kNull;

}  // namespace

bool Json::Parse(std::string_view text, Json& out, std::string& error) {
	Parser p;
	p.text = text;
	out = Json();
	if (!p.ParseValue(out, 0)) { error = p.error; return false; }
	p.SkipSpace();
	if (p.pos != text.size()) { error = "trailing data at byte " + std::to_string(p.pos); return false; }
	return true;
}

const Json& Json::operator[](std::string_view key) const {
	if (type == Type::Object) {
		for (const auto& entry : object) {
			if (entry.first == key) return entry.second;
		}
	}
	return kNull;
}

bool Json::Has(std::string_view key) const { return !(*this)[key].IsNull(); }

float Json::Float(std::string_view key, float fallback) const {
	const Json& v = (*this)[key];
	if (v.type == Type::Number) return float(v.number);
	if (v.type == Type::Bool) return v.boolean ? 1.0f : 0.0f;
	return fallback;
}

int Json::Int(std::string_view key, int fallback) const {
	const Json& v = (*this)[key];
	if (v.type == Type::Number) return int(v.number);
	if (v.type == Type::Bool) return v.boolean ? 1 : 0;
	return fallback;
}

bool Json::Bool(std::string_view key, bool fallback) const {
	const Json& v = (*this)[key];
	if (v.type == Type::Bool) return v.boolean;
	if (v.type == Type::Number) return v.number != 0.0;
	return fallback;
}

// Converted content may predate the product rename. Writers only emit the current namespace.
bool Json::HasSimSchema(std::string_view type_and_version) const {
	const std::string schema = Str("schema", "");
	const auto dot = schema.find('.');
	if (dot == std::string::npos) return false;
	const std::string_view name(schema);
	const auto prefix = name.substr(0, dot);
	return (prefix == "commandsim" || prefix == "barsim") && name.substr(dot + 1) == type_and_version;
}

std::string Json::Str(std::string_view key, std::string_view fallback) const {
	const Json& v = (*this)[key];
	if (v.type == Type::String) return v.string;
	return std::string(fallback);
}

}  // namespace commandsim
