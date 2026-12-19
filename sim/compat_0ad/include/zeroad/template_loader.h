// Command Engine: 0 A.D. compatibility layer. GPL v2 or later.
//
// 0 A.D.'s virtual file system and entity template loader (Pyrogenesis
// source/ps/TemplateLoader.cpp).
//
// Vfs: mods mounted in order ("mod", then "public", then user mods); a later
// mount overrides an earlier one's file, as in Pyrogenesis. Directories only
// for now; a release's public.zip needs the zip reader (docs/ZEROAD_COMPAT.md).
//
// TemplateLoader::Load(name):
//   "a|b|c"  loads c, then b on top, then a on top (split at the first '|',
//            right side first).
//   a name   searched as simulation/templates/special/filter/<name>.xml, then
//            mixins/<name>.xml, then <name>.xml; first found wins.
//   parent="x" on the root element: x is loaded first, this file on top.
//   depth over 100: an inheritance loop.
// Results are cached by the full name.
#pragma once

#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "zeroad/param_node.h"

namespace zeroad {

class Vfs {
public:
	void Mount(std::string directory) { mounts_.push_back(std::move(directory)); }
	bool Exists(std::string_view path) const;
	std::optional<std::string> Read(std::string_view path) const;
	// Paths under `dir` ending in `suffix`, sorted, each once (later mounts win).
	std::vector<std::string> List(std::string_view dir, std::string_view suffix) const;
	const std::vector<std::string>& Mounts() const { return mounts_; }

private:
	std::vector<std::string> mounts_;
};

class TemplateLoader {
public:
	explicit TemplateLoader(const Vfs& vfs) : vfs_(vfs) {}

	// The whole tree (its one child is "Entity"), or nullptr with Error() set.
	const ParamNode* Load(std::string_view name);
	const std::string& Error() const { return error_; }
	const std::vector<std::string>& Warnings() const { return warnings_; }

	bool TemplateExists(std::string_view name) const;
	// Templates a player can place: skips template_*, special/ and mixins/.
	std::vector<std::string> FindTemplates() const;

private:
	bool LoadInto(std::string_view name, ParamNode& node, int depth);
	std::string ResolvePath(std::string_view name) const;

	const Vfs& vfs_;
	std::map<std::string, ParamNode, std::less<>> cache_;
	std::string error_;
	std::vector<std::string> warnings_;
};

}  // namespace zeroad
