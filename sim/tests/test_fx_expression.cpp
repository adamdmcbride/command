// Command particle property grammar. GPL v2 or later.
#include "../godot/fx_expression.h"

#include <cstdio>
#include <string>
#include <utility>
#include <vector>

using namespace command::ceg;

int main() {
	using Token = std::pair<Op, Text>;
	std::vector<Token> code;
	std::u32string warnings;
	auto compile = [&](Text text) {
		code.clear();
		warnings.clear();
		compile_scalar(text, [&](Op op, Text token) { code.emplace_back(op, token); },
			[&](size_t index) { warnings += text[index]; });
	};
	compile(U"-.25E+2 i-4 r 0.05 d+3 m2 k4. s1 p.5 y-2 x12 a19 q+16");
	const std::vector<Token> expected{
		{ADD, U"-.25E+2"}, {INDEX, U"-4"}, {RAND, U"0.05"}, {DAMAGE, U"+3"},
		{SAWTOOTH, U"2"}, {DISCRETE, U"4."}, {SINE, U"1"}, {POW, U".5"},
		{YANK, U"-2"}, {MULTIPLY, U"12"}, {ADDBUFF, U"19"}, {POWBUFF, U"+16"}
	};
	if (code != expected || !warnings.empty()) return 1;
	compile(U"-. 2e- x.5\t\U0001F4A5r");
	if (warnings != U"-.e-\t\U0001F4A5" || code != std::vector<Token>{{ADD, U"2"}, {MULTIPLY, U""}, {ADD, U".5"}}) return 2;
	compile(U"ry1.5x-3i\t+22");
	if (!warnings.empty() || code != std::vector<Token>{{RAND, U""}, {YANK, U"1"}, {ADD, U".5"}, {MULTIPLY, U"-3"}, {INDEX, U"+22"}}) return 3;
	Text parts[4];
	auto part = [&](int index, Text text) { parts[index] = text; };
	if (!compile_vector(U"dir; 1,2", 3, part) || !parts[0].empty()) return 4;
	if (compile_vector(U"1,", 4, part) || parts[0] != U"1" || !parts[1].empty()) return 5;
	if (compile_vector(U"1,2", 4, part) || parts[0] != U"1" || parts[1] != U"2" ||
	    parts[2] != U"1" || parts[3] != U"2") return 6;
	// Invalid input must never consume whitespace or the following operator.
	size_t cursor = 1;
	if (!number(U"r  -.", cursor, false).empty() || cursor != 1) return 7;
	if (number(U"r \t-15E-", cursor, false) != U"-15" || cursor != 6) return 8;
	float registers[17] = {};
	int draws = 0;
	auto run = [&](std::initializer_list<float> ops, bool integer = false) {
		return evaluate(ops.begin(), ops.size(), 0.5, 3, registers, integer, [&] { return ++draws * 0.25; });
	};
	if (run({RAND, 8, RAND, 2, DAMAGE, 4, INDEX, -1, YANK, 16}) != 0 || draws != 2 || registers[16] != 2) return 9;
	if (run({ADD, 3, POWBUFF, 16, ADDBUFF, 16, MULTIPLY, 16}) != 22) return 10;
	if (run({ADD, -1, SAWTOOTH, 4, POW, 2, DISCRETE, 4}) != 8) return 11;
	if (run({ADD, -1.75f}, true) != -1 || run({ADD, 0, SINE, 4, RAND}) != 0 || draws != 2) return 12;
	if (run({ADD, 1e32f, YANK, -1, ADDBUFF, 0}, true) != 0 || registers[0] != 1e32f) return 13;
	std::puts("FX_EXPRESSION_PASS");
}
