// net_crypto's tests: the drafts' and RFCs' vectors (vectors.txt), the class's
// rules, passwords, a fuzz.
//   net_crypto_tests [FUZZ_INPUTS]     everything (default 20000 inputs)
//   net_crypto_tests cases             cases on stdin for cpace_reference.py
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iostream>
#include <map>
#include <memory>
#include <random>
#include <sstream>
#include <string>

#include "net_crypto/cpace.h"
#include "net_crypto/opaque_string.h"

using namespace net_crypto;
using Data = std::vector<uint8_t>;

namespace {

int checks = 0, failures = 0;

void Expect(bool ok, const std::string& what) {
	++checks;
	if (!ok) {
		++failures;
		std::printf("FAIL %s\n", what.c_str());
	}
}

Data Hex(const std::string& text) {
	Data out;
	if (text == "-") return out;
	for (size_t at = 0; at + 1 < text.size(); at += 2) out.push_back(uint8_t(std::stoul(text.substr(at, 2), nullptr, 16)));
	return out;
}

std::string ToHex(Bytes bytes) {
	std::string out;
	char two[3];
	for (size_t at = 0; at < bytes.size; ++at) {
		std::snprintf(two, sizeof two, "%02x", bytes.data[at]);
		out += two;
	}
	return out;
}

Bytes Of(const Data& data) { return {data.data(), data.size()}; }
Data Str(const char* text) { return Data(text, text + std::strlen(text)); }
bool Same(const uint8_t* got, const Data& want) { return std::memcmp(got, want.data(), want.size()) == 0; }

std::map<std::string, std::vector<std::vector<Data>>> vectors;

void ReadVectors() {
	std::string path = __FILE__;
	std::ifstream file(path.substr(0, path.find_last_of('/')) + "/vectors.txt");
	std::string line;
	while (std::getline(file, line)) {
		std::istringstream words(line.substr(0, line.find('#')));
		std::string name, word;
		if (!(words >> name)) continue;
		std::vector<Data> row;
		while (words >> word) row.push_back(Hex(word));
		vectors[name].push_back(row);
	}
}

const Data& One(const char* name) { return vectors.at(name).at(0).at(0); }

void TestVectors() {
	uint8_t out[64];
	const auto& multiples = vectors["multiple"];
	Expect(multiples.size() == 16 && vectors["invalid"].size() == 29 && vectors["uniform"].size() == 11 && vectors["hmac"].size() == 7, "all vectors are there");
	Data sum(32, 0);
	for (size_t index = 0; index < multiples.size(); ++index) {
		uint8_t scalar[32] = {uint8_t(index)};
		// (the multiple 0 is the identity, which is never one to go on with)
		Expect(draft::BaseMult(scalar, out) == (index > 0) && Same(out, multiples[index][0]), "multiple " + std::to_string(index));
		Expect(draft::IsValidPoint(multiples[index][0].data()) && sum == multiples[index][0], "sum " + std::to_string(index));
		draft::Add(sum.data(), multiples[1][0].data(), out);
		sum.assign(out, out + 32);
		Expect(draft::ScalarMultVfy(scalar, multiples[1][0].data(), out) == (index > 0), "times the generator " + std::to_string(index));
	}
	for (const auto& row : vectors["invalid"]) {
		const uint8_t scalar[32] = {3};
		Expect(!draft::IsValidPoint(row[0].data()) && !draft::ScalarMultVfy(scalar, row[0].data(), out), "invalid " + ToHex(Of(row[0])));
		auto guest = std::make_unique<Cpace>();
		const Data pw = Str("pw"), none;
		Expect(guest->Start(Cpace::Role::Guest, Of(pw), Of(none), Of(none), Of(none)) && !guest->Finish(Of(row[0]), Of(none)) && guest->Message().size == 0 && !guest->Tag(out), "an invalid point ends it");
	}
	for (const auto& row : vectors["uniform"]) Expect(draft::FromUniform(row[0].data(), out) && Same(out, row[1]), "uniform");
	for (const auto& row : vectors["hmac"]) {
		draft::Hmac512(Of(row[0]), Of(row[1]), out);
		Expect(Same(out, row[2]), "hmac");
	}
	for (const auto& row : vectors["lv"]) {
		Data said;
		draft::AppendLv(said, Of(row[0]));
		Expect(said == row[1], "prepend_len");
	}
	for (const auto& row : vectors["transcript_ir"]) Expect(draft::TranscriptIr(Of(row[0]), Of(row[1]), Of(row[2]), Of(row[3])) == row[4], "transcript_ir");
	// B.3
	const Data &prs = One("prs"), &ci = One("ci"), &sid = One("sid"), &ada = One("ADa"), &adb = One("ADb");
	draft::Sha512(Of(draft::GeneratorString(Of(prs), Of(ci), Of(sid))), out);
	Expect(Same(out, One("hash")), "B.3.1 hash");
	Expect(draft::Generator(Of(prs), Of(ci), Of(sid), out) && Same(out, One("g")), "B.3.1 generator");
	Cpace a, b;
	Expect(a.StartWithScalar(Cpace::Role::Host, Of(prs), Of(sid), Of(ci), Of(ada), One("ya").data()) && Same(a.Message().data, One("Ya")), "B.3.2 Ya");
	Expect(b.StartWithScalar(Cpace::Role::Guest, Of(prs), Of(sid), Of(ci), Of(adb), One("yb").data()) && Same(b.Message().data, One("Yb")), "B.3.3 Yb");
	Expect(draft::ScalarMultVfy(One("ya").data(), One("Yb").data(), out) && Same(out, One("K")), "B.3.4 K, A's");
	Expect(draft::ScalarMultVfy(One("yb").data(), One("Ya").data(), out) && Same(out, One("K")), "B.3.4 K, B's");
	const Data ir = draft::TranscriptIr(Of(One("Ya")), Of(ada), Of(One("Yb")), Of(adb)), oc = draft::TranscriptOc(Of(One("Ya")), Of(ada), Of(One("Yb")), Of(adb));
	draft::Isk(Of(sid), One("K").data(), Of(ir), out);
	Expect(Same(out, One("ISK_IR")), "B.3.5 ISK");
	draft::Isk(Of(sid), One("K").data(), Of(oc), out);
	Expect(Same(out, One("ISK_SY")), "B.3.6 ISK");
	for (const auto& entry : {std::make_pair(&ir, "sid_out_IR"), std::make_pair(&oc, "sid_out_SY")}) {
		Data said = Str("CPaceSidOutput");
		said.insert(said.end(), entry.first->begin(), entry.first->end());
		draft::Sha512(Of(said), out);
		Expect(Same(out, One(entry.second)), "B.3.7 session id");
	}
	Expect(draft::ScalarMultVfy(One("s").data(), One("X").data(), out) && Same(out, One("sX")), "B.3.10");
	Expect(vectors["Y_i"].size() == 2, "8.3.1 points are there");
	for (const auto& row : vectors["Y_i"]) {
		Expect(!draft::ScalarMultVfy(One("s").data(), row[0].data(), out), "8.3.1, B.3.11 " + ToHex(Of(row[0])));
		for (const auto role : {Cpace::Role::Host, Cpace::Role::Guest}) {
			Cpace one;
			one.Start(role, Of(prs), Of(sid), Of(ci), Of(ada));
			Expect(!one.Finish(Of(row[0]), Of(adb)) && !one.Tag(out), "and the protocol is aborted");
		}
	}
}

struct Run {
	Data prs_a = Str("Password"), prs_b = Str("Password"), sid_a = Str("sid"), sid_b = Str("sid"), ci_a = Str("ci"), ci_b = Str("ci");
	Data ada = Str("host"), ada_seen = Str("host"), adb = Str("guest"), adb_seen = Str("guest");
	// 0 both convinced; 1 the host is not; 2 the guest is not
	int Go() const {
		Cpace host, guest;
		uint8_t tb[kTagBytes], ta[kTagBytes];
		if (!host.Start(Cpace::Role::Host, Of(prs_a), Of(sid_a), Of(ci_a), Of(ada)) || !guest.Start(Cpace::Role::Guest, Of(prs_b), Of(sid_b), Of(ci_b), Of(adb))) return 3;
		if (!guest.Finish(host.Message(), Of(ada_seen)) || !guest.Tag(tb)) return 3;
		if (!host.Finish(guest.Message(), Of(adb_seen))) return 3;
		if (host.Tag(ta)) return 4;  // never before the guest's was right
		if (!host.Check({tb, sizeof tb})) return host.Tag(ta) ? 4 : 1;
		if (!host.Tag(ta)) return 4;
		return guest.Check({ta, sizeof ta}) ? 0 : 2;
	}
};

void TestRules() {
	Expect(Run().Go() == 0, "the right password");
	for (Data Run::*field : {&Run::prs_b, &Run::sid_b, &Run::ci_b, &Run::ada_seen, &Run::adb_seen}) {
		Run run;
		(run.*field).push_back('x');
		Expect(run.Go() == 1, "another password, session, channel or data of the other side");
		(run.*field).clear();
		if (field != &Run::prs_b) Expect(run.Go() == 1, "none of it");
	}
	// what is moved from one input to the next is another input
	Run moved;
	moved.ci_a = Str("ab"), moved.sid_a = Str("c"), moved.ci_b = Str("a"), moved.sid_b = Str("bc");
	Expect(moved.Go() == 1, "inputs have their ends");
	const Data pw = Str("pw"), none, big(kMaxInput + 1), word(kMaxPassword + 1, 'a');
	for (int index = 0; index < 5; ++index) {
		Cpace one;
		Expect(!one.Start(Cpace::Role::Host, index == 0 ? Of(none) : index == 1 ? Of(word) : Of(pw), index == 2 ? Of(big) : Of(none), index == 3 ? Of(big) : Of(none), index == 4 ? Of(big) : Of(none)) && one.Message().size == 0, "inputs that are too much or nothing");
	}
	// once each, in order, and dead after a failure
	uint8_t tag[kTagBytes] = {};
	Cpace host, guest;
	Expect(!host.Tag(tag) && host.Message().size == 0, "nothing before it begins");
	Expect(host.Start(Cpace::Role::Host, Of(pw), Of(none), Of(none), Of(none)) && guest.Start(Cpace::Role::Guest, Of(pw), Of(none), Of(none), Of(none)), "begun");
	const Data ya(host.Message().data, host.Message().data + 32), yb(guest.Message().data, guest.Message().data + 32);
	Expect(!host.Start(Cpace::Role::Host, Of(pw), Of(none), Of(none), Of(none)), "once");
	Expect(Data(host.Message().data, host.Message().data + 32) == ya, "and as it was");
	Expect(guest.Finish(Of(ya), Of(none)) && guest.Tag(tag), "the guest has its tag at once");
	Expect(host.Finish(Of(yb), Of(none)), "finished");
	uint8_t wrong[kTagBytes];
	std::memcpy(wrong, tag, sizeof tag);
	wrong[63] ^= 1;
	Expect(!host.Check({wrong, sizeof wrong}) && !host.Check({tag, sizeof tag}) && !host.Tag(tag), "one attempt, then nothing");
	Expect(!guest.Finish(Of(ya), Of(none)) && !guest.Tag(tag), "not twice");
	for (size_t size : {size_t(0), size_t(31), size_t(33), size_t(64)}) {
		Cpace one;
		one.Start(Cpace::Role::Host, Of(pw), Of(none), Of(none), Of(none));
		const Data said(size, 1);
		Expect(!one.Finish(Of(said), Of(none)), "a point of another length");
	}
	for (size_t size : {size_t(0), size_t(32), size_t(63), size_t(65)}) {
		Cpace a, b;
		a.Start(Cpace::Role::Host, Of(pw), Of(none), Of(none), Of(none));
		b.Start(Cpace::Role::Guest, Of(pw), Of(none), Of(none), Of(none));
		b.Finish(a.Message(), Of(none));
		a.Finish(b.Message(), Of(none));
		const Data said(size, 1);
		Expect(!a.Check(Of(said)) && !a.Check({tag, sizeof tag}), "a tag of another length");
	}
	// what the host said, sent back to it: its own value and the guest's tag over it, or another host's
	Cpace one, other;
	one.Start(Cpace::Role::Host, Of(pw), Of(none), Of(none), Of(Str("host")));
	other.Start(Cpace::Role::Host, Of(pw), Of(none), Of(none), Of(Str("host")));
	Expect(one.Finish(other.Message(), Of(Str("guest"))) && other.Finish(one.Message(), Of(Str("guest"))) && !one.Tag(tag) && !other.Tag(tag), "two hosts have nothing for each other");
	Cpace mirror;
	mirror.Start(Cpace::Role::Guest, Of(pw), Of(none), Of(none), Of(Str("guest")));
	const Data own(mirror.Message().data, mirror.Message().data + 32);
	Expect(mirror.Finish(Of(own), Of(Str("host"))) && mirror.Tag(tag) && !mirror.Check({tag, sizeof tag}), "a guest's own tag is no host's");
	// a fresh scalar each time
	std::map<std::string, int> seen;
	for (int index = 0; index < 300; ++index) {
		Cpace fresh;
		fresh.Start(Cpace::Role::Host, Of(pw), Of(none), Of(none), Of(none));
		seen[ToHex(fresh.Message())]++;
	}
	Expect(seen.size() == 300, "no scalar twice");
}

PasswordFault Prepare(const std::u32string& text, std::string* out = nullptr) {
	Data bytes;
	const PasswordFault fault = PreparePassword(text.data(), text.size(), bytes);
	if (out) *out = std::string(bytes.begin(), bytes.end());
	Expect(fault == PasswordFault::None || bytes.empty(), "nothing is kept of what is none");
	return fault;
}

void TestPasswords() {
	std::string out;
	// RFC 8265 4.3
	Expect(Prepare(U"correct horse battery staple", &out) == PasswordFault::None && out == "correct horse battery staple", "12");
	Expect(Prepare(U"Correct Horse Battery Staple", &out) == PasswordFault::None && out == "Correct Horse Battery Staple", "13");
	Expect(Prepare(U"πßå", &out) == PasswordFault::None && out == "\xcf\x80\xc3\x9f\xc3\xa5", "14");
	Expect(Prepare(U"Jack of ♦s", &out) == PasswordFault::None && out == "Jack of \xe2\x99\xa6s", "15");
	Expect(Prepare(U"foo bar", &out) == PasswordFault::None && out == "foo bar", "16");
	Expect(Prepare(U"", &out) == PasswordFault::Empty, "17");
	Expect(Prepare(U"my cat is a \tby", &out) == PasswordFault::Character, "18");
	for (char32_t code : {0xa0, 0x2000, 0x200a, 0x202f, 0x205f, 0x3000}) Expect(Prepare(std::u32string(1, code), &out) == PasswordFault::None && out == " ", "spaces are one");
	for (char32_t code : {0x0, 0x7f, 0x85, 0xad, 0x200b, 0x200d, 0x202e, 0x2060, 0xfeff, 0xfdd0, 0xfffe, 0x1fffe, 0x10ffff, 0x110000, 0xd800, 0xe0001, 0x1100, 0x640, 0xfe0f}) Expect(Prepare(std::u32string(U"a") + char32_t(code), &out) == PasswordFault::Character, "refused " + std::to_string(code));
	Expect(Prepare(U"١٢") == PasswordFault::None && Prepare(U"۱۲") == PasswordFault::None && Prepare(U"١۲") == PasswordFault::Character, "digits of one kind");
	Expect(Prepare(U"\U0001f600", &out) == PasswordFault::None && out == "\xf0\x9f\x98\x80", "four bytes");
	Expect(Prepare(std::u32string(128, U'a')) == PasswordFault::None && Prepare(std::u32string(129, U'a')) == PasswordFault::TooLong, "128 bytes");
	Expect(Prepare(std::u32string(64, U'ä')) == PasswordFault::None && Prepare(std::u32string(65, U'ä')) == PasswordFault::TooLong, "of UTF-8");
	// what is missing (NFC), said here so that it is noticed when it is not any more
	std::string composed, decomposed;
	Prepare(U"é", &composed);
	Prepare(U"é", &decomposed);
	Expect(composed != decomposed, "no normalisation");
}

void Fuzz(long inputs) {
	std::mt19937_64 random(20261124);
	long convinced = 0, points = 0;
	for (long index = 0; index < inputs; ++index) {
		Cpace one;
		const auto bytes = [&](size_t most) {
			Data out(random() % (most + 1));
			for (auto& byte : out) byte = uint8_t(random());
			return out;
		};
		// (a scalar multiplication is most of the time: a good part of the inputs goes to decoding)
		if (index % 8 != 0) {
			Data point = bytes(0);
			point.resize(32);
			for (auto& byte : point) byte = uint8_t(random());
			if (index % 3 == 0) point = vectors["invalid"][random() % 29][0];
			if (index % 3 == 1) {
				point = vectors["multiple"][random() % 16][0];
				point[random() % 32] ^= uint8_t(1u << (random() % 8));
			}
			points += draft::IsValidPoint(point.data());
			std::u32string text;
			for (size_t at = random() % 160; at > 0; --at) text.push_back(char32_t(random() % (index % 2 ? 0x300 : 0x120000)));
			Data out;
			PreparePassword(text.data(), text.size(), out);
			if (out.size() > kMaxPassword) ++failures;
			continue;
		}
		const Data prs = bytes(140), sid = bytes(80), ci = bytes(200), ad = bytes(200), other = bytes(200);
		if (!one.Start(random() % 2 ? Cpace::Role::Host : Cpace::Role::Guest, Of(prs), Of(sid), Of(ci), Of(ad))) continue;
		Data point = random() % 4 ? vectors["multiple"][random() % 16][0] : bytes(40);
		if (random() % 2 && point.size() > 0) point[random() % point.size()] ^= uint8_t(random());
		const Data tag = random() % 4 ? Data(kTagBytes, uint8_t(random())) : bytes(80);
		uint8_t out[kTagBytes];
		switch (random() % 4) {
			case 0: one.Check(Of(tag)); break;
			case 1: one.Finish(Of(point), Of(other)); one.Finish(Of(point), Of(other)); break;
			default: one.Finish(Of(point), Of(other)); break;
		}
		one.Tag(out);
		convinced += one.Check(Of(tag));
	}
	Expect(convinced == 0, "nobody is convinced by rubbish");
	std::printf("NET_CRYPTO_FUZZ inputs=%ld valid_points=%ld convinced=%ld\n", inputs, points, convinced);
}

void Time() {
	const Data pw = Str("correct horse"), sid(32, 1), ci(100, 2), ad(80, 3);
	const int rounds = 500;
	double parts[3] = {};
	uint8_t tag[kTagBytes];
	for (int index = 0; index < rounds; ++index) {
		Cpace host, guest;
		auto mark = std::chrono::steady_clock::now();
		const auto took = [&](int part) {
			const auto now = std::chrono::steady_clock::now();
			parts[part] += std::chrono::duration<double, std::micro>(now - mark).count() / rounds;
			mark = now;
		};
		host.Start(Cpace::Role::Host, Of(pw), Of(sid), Of(ci), Of(ad));
		took(0);
		guest.Start(Cpace::Role::Guest, Of(pw), Of(sid), Of(ci), Of(ad));
		guest.Finish(host.Message(), Of(ad));
		guest.Tag(tag);
		took(1);
		host.Finish(guest.Message(), Of(ad));
		host.Check({tag, sizeof tag});
		host.Tag(tag);
		took(2);
	}
	std::printf("NET_CRYPTO_TIME host_challenge=%.0fus guest_answer=%.0fus host_check=%.0fus\n", parts[0], parts[1], parts[2]);
}

int Cases() {
	std::string line;
	while (std::getline(std::cin, line)) {
		std::istringstream words(line);
		std::vector<Data> in;
		std::string word;
		while (words >> word) in.push_back(Hex(word));
		if (in.size() != 7) return 1;
		Cpace host, guest;
		uint8_t ta[kTagBytes], tb[kTagBytes];
		if (!host.StartWithScalar(Cpace::Role::Host, Of(in[0]), Of(in[1]), Of(in[2]), Of(in[3]), in[5].data()) || !guest.StartWithScalar(Cpace::Role::Guest, Of(in[0]), Of(in[1]), Of(in[2]), Of(in[4]), in[6].data())) return 1;
		if (!guest.Finish(host.Message(), Of(in[3])) || !guest.Tag(tb) || !host.Finish(guest.Message(), Of(in[4])) || !host.Check({tb, sizeof tb}) || !host.Tag(ta) || !guest.Check({ta, sizeof ta})) return 1;
		std::printf("%s %s %s %s\n", ToHex(host.Message()).c_str(), ToHex(guest.Message()).c_str(), ToHex({ta, sizeof ta}).c_str(), ToHex({tb, sizeof tb}).c_str());
	}
	return 0;
}

}  // namespace

int main(int count, char** words) {
	if (count > 1 && std::string(words[1]) == "cases") return Cases();
	ReadVectors();
	TestVectors();
	TestRules();
	TestPasswords();
	Fuzz(count > 1 ? std::atol(words[1]) : 20000);
	Time();
	std::printf("%s checks=%d failures=%d\n", failures ? "NET_CRYPTO_TESTS_FAIL" : "NET_CRYPTO_TESTS_PASS", checks, failures);
	return failures ? 1 : 0;
}
