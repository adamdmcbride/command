// Command Engine: 0 A.D. compatibility layer. GPL v2 or later.
// Port of Pyrogenesis source/ps/TemplateLoader.cpp (see template_loader.h).
#include "zeroad/template_loader.h"

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <set>
#include <sstream>

namespace zeroad {

namespace fs = std::filesystem;

namespace {
constexpr std::string_view kTemplateRoot = "simulation/templates/";
}

bool Vfs::Exists(std::string_view path) const {
	for (auto it = mounts_.rbegin(); it != mounts_.rend(); ++it) {
		std::error_code ec;
		if (fs::is_regular_file(fs::path(*it) / fs::path(path), ec)) return true;
	}
	return false;
}

std::optional<std::string> Vfs::Read(std::string_view path) const {
	for (auto it = mounts_.rbegin(); it != mounts_.rend(); ++it) {
		const fs::path full = fs::path(*it) / fs::path(path);
		std::error_code ec;
		if (!fs::is_regular_file(full, ec)) continue;
		std::ifstream in(full, std::ios::binary);
		std::ostringstream ss;
		ss << in.rdbuf();
		return ss.str();
	}
	return std::nullopt;
}

std::vector<std::string> Vfs::List(std::string_view dir, std::string_view suffix) const {
	std::set<std::string> found;
	for (const std::string& mount : mounts_) {
		const fs::path base = fs::path(mount) / fs::path(dir);
		std::error_code ec;
		if (!fs::is_directory(base, ec)) continue;
		for (fs::recursive_directory_iterator it(base, ec), end; it != end; it.increment(ec)) {
			if (ec) break;
			if (!it->is_regular_file()) continue;
			std::string rel = fs::relative(it->path(), fs::path(mount)).generic_string();
			if (rel.size() >= suffix.size() && rel.compare(rel.size() - suffix.size(), suffix.size(), suffix) == 0)
				found.insert(std::move(rel));
		}
	}
	return {found.begin(), found.end()};
}

std::string TemplateLoader::ResolvePath(std::string_view name) const {
	const std::string n(name);
	for (const std::string& candidate : {
			std::string(kTemplateRoot) + "special/filter/" + n + ".xml",
			std::string(kTemplateRoot) + "mixins/" + n + ".xml"}) {
		if (vfs_.Exists(candidate)) return candidate;
	}
	return std::string(kTemplateRoot) + n + ".xml";
}

bool TemplateLoader::LoadInto(std::string_view name, ParamNode& node, int depth) {
	if (depth > 100) {
		error_ = "Probable infinite inheritance loop in entity template '" + std::string(name) + "'";
		return false;
	}
	if (name.rfind("actor|", 0) == 0) {
		// Pyrogenesis builds these from special/actor plus an inline layer; not ported yet.
		error_ = "actor| templates are not supported yet ('" + std::string(name) + "')";
		return false;
	}
	const size_t bar = name.find('|');
	if (bar != std::string_view::npos) {
		if (!LoadInto(name.substr(bar + 1), node, depth + 1)) return false;
		return LoadInto(name.substr(0, bar), node, depth + 1);
	}

	const std::string path = ResolvePath(name);
	const std::optional<std::string> text = vfs_.Read(path);
	if (!text) {
		error_ = "Failed to load entity template '" + std::string(name) + "' (" + path + ")";
		return false;
	}
	XmlElement root;
	std::string xmlError;
	if (!ParseXml(*text, root, xmlError)) {
		error_ = path + ": " + xmlError;
		return false;
	}
	if (const std::string* parent = root.Attribute("parent"); parent && !parent->empty()) {
		if (!LoadInto(*parent, node, depth + 1)) return false;
	}
	node.ApplyLayer(root, [this, &path](const std::string& w) { warnings_.push_back(path + ": " + w); });
	return true;
}

const ParamNode* TemplateLoader::Load(std::string_view name) {
	if (const auto it = cache_.find(name); it != cache_.end()) return &it->second;
	ParamNode node;
	if (!LoadInto(name, node, 0)) return nullptr;
	return &cache_.insert_or_assign(std::string(name), std::move(node)).first->second;
}

bool TemplateLoader::TemplateExists(std::string_view name) const {
	const size_t bar = name.rfind('|');
	const std::string_view base = bar == std::string_view::npos ? name : name.substr(bar + 1);
	return vfs_.Exists(std::string(kTemplateRoot) + std::string(base) + ".xml");
}

std::vector<std::string> TemplateLoader::FindTemplates() const {
	std::vector<std::string> out;
	for (const std::string& path : vfs_.List(kTemplateRoot, ".xml")) {
		std::string name = path.substr(kTemplateRoot.size(), path.size() - kTemplateRoot.size() - 4);
		const std::string file = name.substr(name.rfind('/') == std::string::npos ? 0 : name.rfind('/') + 1);
		if (file.rfind("template_", 0) == 0) continue;
		if (name.rfind("special/", 0) == 0 || name.rfind("mixins/", 0) == 0) continue;
		out.push_back(std::move(name));
	}
	return out;
}

}  // namespace zeroad
