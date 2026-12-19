// Command Engine: 0 A.D. compatibility layer. GPL v2 or later.
//
// 0 A.D.'s entity template tree (Pyrogenesis CParamNode,
// source/simulation2/system/ParamNode.cpp), ported rule for rule. A template
// is built by applying XML layers: the parent's file first, then the child's.
// Per element, in document order of its attributes:
//   disable   removes the child of that name and stops;
//   replace   removes the child of that name, then applies this element;
//   filtered  afterwards keeps only the children this layer named;
//   merge     applies only if the child already exists, keeping its text;
//   op        add | mul | mul_round on the old value as Fixed;
//   datatype="tokens"  space-separated list: "x" appends (unless already
//             there), "-x" removes the first x.
// Every other attribute is stored as a child "@name". Children are kept sorted
// by name (a std::map), as in Pyrogenesis.
#pragma once

#include <functional>
#include <map>
#include <string>
#include <string_view>

#include "zeroad/fixed.h"
#include "zeroad/xml.h"

namespace zeroad {

class ParamNode {
public:
	using Children = std::map<std::string, ParamNode, std::less<>>;
	using Warn = std::function<void(const std::string&)>;

	// Applies one XML layer: `root` becomes (or changes) the child root.name.
	void ApplyLayer(const XmlElement& element, const Warn& warn = {});

	const ParamNode* Child(std::string_view name) const;
	// Path with '/' between names, e.g. "Entity/Health/Max" or "Entity/@parent".
	const ParamNode* Find(std::string_view path) const;
	const std::string& Value() const { return value_; }
	const Children& Childs() const { return children_; }

	Fixed ToFixed() const { return Fixed::FromString(value_); }
	int32_t ToInt() const;      // strtol, base 10
	float ToFloat() const;      // strtof
	bool ToBool() const { return value_ == "true"; }

	// Deterministic dump for tests and diffs: one "path=value" line per node.
	std::string Dump() const;

private:
	void DumpInto(std::string& out, const std::string& prefix) const;

	std::string value_;
	Children children_;
};

}  // namespace zeroad
