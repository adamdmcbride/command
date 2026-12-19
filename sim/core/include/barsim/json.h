// BAR native simulation core. Follows Recoil's rules (GPL v2 or later).
//
// Minimal JSON reader for definition and scenario files. Objects keep their
// key order, so iteration is deterministic.
#pragma once

#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace barsim {

class Json {
public:
	enum class Type { Null, Bool, Number, String, Array, Object };

	// (defined where the type is complete: clang with libstdc++ looks into the pair
	// in `object` as soon as one of these is made up here)
	Json();
	Json(const Json&);
	Json(Json&&) noexcept;
	Json& operator=(const Json&);
	Json& operator=(Json&&) noexcept;
	~Json();

	Type type = Type::Null;
	bool boolean = false;
	double number = 0.0;
	std::string string;
	std::vector<Json> array;
	std::vector<std::pair<std::string, Json>> object;

	// Returns false and fills `error` (with a byte offset) on malformed input.
	static bool Parse(std::string_view text, Json& out, std::string& error);

	bool IsNull() const { return type == Type::Null; }
	bool IsObject() const { return type == Type::Object; }
	bool IsArray() const { return type == Type::Array; }
	bool IsNumber() const { return type == Type::Number; }
	bool IsString() const { return type == Type::String; }

	// Object lookup; returns a shared null value when the key is absent.
	const Json& operator[](std::string_view key) const;
	bool Has(std::string_view key) const;

	float Float(std::string_view key, float fallback) const;
	int Int(std::string_view key, int fallback) const;
	bool Bool(std::string_view key, bool fallback) const;
	std::string Str(std::string_view key, std::string_view fallback) const;
};

}  // namespace barsim
