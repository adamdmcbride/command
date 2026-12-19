// Command Engine: 0 A.D. compatibility layer. GPL v2 or later.
//
// A small XML reader for 0 A.D.'s data files (entity templates, actors, map
// XML). Keeps document order of attributes and children, decodes the five
// predefined entities and numeric references, skips comments, processing
// instructions and DOCTYPE, keeps CDATA as text. Element text is the
// concatenation of the element's own text pieces with surrounding whitespace
// trimmed, as Pyrogenesis's XMB conversion stores it.
#pragma once

#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace zeroad {

struct XmlElement {
	std::string name;
	std::vector<std::pair<std::string, std::string>> attributes;
	std::string text;
	std::vector<XmlElement> children;

	const std::string* Attribute(std::string_view key) const;
};

// Returns false and fills `error` (with a line number) on malformed input.
bool ParseXml(std::string_view text, XmlElement& root, std::string& error);

}  // namespace zeroad
