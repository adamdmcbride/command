// Command particle properties. GPL v2 or later.
#pragma once

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <string_view>

namespace command::ceg {

enum Op { ADD = 1, RAND, DAMAGE, INDEX, SAWTOOTH, DISCRETE, SINE, YANK, MULTIPLY, ADDBUFF, POW, POWBUFF };
using Text = std::u32string_view;

inline bool digit(char32_t c) { return c >= U'0' && c <= U'9'; }

// Leave the cursor unchanged on failure. The next character can be another
// operation. A malformed exponent belongs to the subsequent input as well.
inline Text number(Text text, size_t& cursor, bool integer) {
	size_t p = cursor;
	while (p < text.size() && (text[p] == U' ' || text[p] == U'\t' || text[p] == U'\n' || text[p] == U'\r')) ++p;
	const size_t begin = p;
	if (p < text.size() && (text[p] == U'-' || text[p] == U'+')) ++p;
	const size_t whole = p;
	while (p < text.size() && digit(text[p])) ++p;
	bool valid = p > whole;
	if (!integer && p < text.size() && text[p] == U'.') {
		const size_t fraction = ++p;
		while (p < text.size() && digit(text[p])) ++p;
		valid |= p > fraction;
	}
	if (!valid) return {};
	if (!integer && p < text.size() && (text[p] == U'e' || text[p] == U'E')) {
		size_t q = p + 1;
		if (q < text.size() && (text[q] == U'-' || text[q] == U'+')) ++q;
		if (q < text.size() && digit(text[q])) {
			while (q < text.size() && digit(text[q])) ++q;
			p = q;
		}
	}
	cursor = p;
	return text.substr(begin, p - begin);
}

inline bool uses_register(Op op) {
	return op == YANK || op == MULTIPLY || op == ADDBUFF || op == POWBUFF;
}

template<class Emit, class Warn>
void compile_scalar(Text text, Emit emit, Warn warn) {
	size_t p = 0;
	while (p < text.size()) {
		const char32_t c = text[p++];
		Op op;
		switch (c) {
			case U' ': continue;
			case U'i': op = INDEX; break;
			case U'r': op = RAND; break;
			case U'd': op = DAMAGE; break;
			case U'm': op = SAWTOOTH; break;
			case U'k': op = DISCRETE; break;
			case U's': op = SINE; break;
			case U'p': op = POW; break;
			case U'y': op = YANK; break;
			case U'x': op = MULTIPLY; break;
			case U'a': op = ADDBUFF; break;
			case U'q': op = POWBUFF; break;
			default:
				if (!digit(c) && c != U'.' && c != U'-') {
					warn(p - 1);
					continue;
				}
				op = ADD;
				--p;
		}
		if (p == text.size()) break;
		const Text token = number(text, p, uses_register(op));
		if (token.empty() && op == ADD) {
			warn(p++);
			continue;
		}
		emit(op, token);
	}
}

// A missing comma wraps to the first component. A final comma instead
// leaves the remaining components at their class defaults.
template<class Emit>
bool compile_vector(Text text, int length, Emit emit) {
	if (text.substr(0, text.find(U';')) == U"dir") return true;
	size_t start = 0;
	for (int i = 0; i < length && start < text.size(); ++i) {
		const size_t end = text.find(U',', start + 1);
		emit(i, text.substr(start, end - start));
		start = end == Text::npos ? 0 : end + 1;
	}
	return false;
}

// All properties of one object share the registers and consume random numbers
// in script order. The caller supplies either the batch RNG or the game's RNG.
template <typename Random>
inline float evaluate(const float* code, size_t count, double damage, int64_t index,
                      float (&registers)[17], bool integer, Random random) {
	double val = 0.0;
	for (size_t i = 0; i + 1 < count; i += 2) {
		const double operand = code[i + 1];
		const auto reg = [&] { return operand > 0 ? (operand < 16 ? int(operand) : 16) : 0; };
		if (!(code[i] >= float(ADD) && code[i] <= float(POWBUFF))) continue;
		switch (int(code[i])) {
			case ADD: val += operand; break;
			case RAND: val += random() * operand; break;
			case DAMAGE: val += damage * operand; break;
			case INDEX: val += double(index) * operand; break;
			case SAWTOOTH: val -= operand * std::floor(val / operand); break;
			case DISCRETE: val = operand != 0.0 ? operand * std::floor(val / operand) : 0.0; break;
			case SINE: val = operand * std::sin(val); break;
			case YANK: registers[reg()] = float(val); val = 0.0; break;
			case MULTIPLY: val *= registers[reg()]; break;
			case ADDBUFF: val += registers[reg()]; break;
			case POW: val = std::pow(val, operand); break;
			case POWBUFF: val = std::pow(val, double(registers[reg()])); break;
			default: break;
		}
	}
	if (!integer) return float(val);
	return val >= -0x1p63 && val < 0x1p63 ? float(int64_t(val)) : 0.0f;
}

}  // namespace command::ceg
