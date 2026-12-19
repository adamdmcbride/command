// BAR native simulation, Lua host. Follows Recoil's rules (GPL v2 or later).
#include "vfs.h"
#include "barsim/data_file.h"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <sstream>

namespace barsim::lua {

std::string Vfs::Normalize(const std::string& path) {
	std::string out;
	out.reserve(path.size());
	for (char c : path) {
		if (c == '\\') c = '/';
		out.push_back(char(std::tolower(static_cast<unsigned char>(c))));
	}
	while (out.size() >= 2 && out[0] == '.' && out[1] == '/') out.erase(0, 2);
	while (!out.empty() && out[0] == '/') out.erase(0, 1);
	// collapse "//"
	std::string::size_type p;
	while ((p = out.find("//")) != std::string::npos) out.erase(p, 1);
	return out;
}

// FileSystem::ConvertGlobToRegex with icase: '*' and '?' only
bool Vfs::GlobMatch(const char* pattern, const char* text) {
	for (; *pattern != '\0'; ++pattern, ++text) {
		if (*pattern == '*') {
			while (*pattern == '*') ++pattern;
			if (*pattern == '\0') return true;
			for (; *text != '\0'; ++text) {
				if (GlobMatch(pattern, text)) return true;
			}
			return false;
		}
		if (*text == '\0') return false;
		if (*pattern != '?' && std::tolower(static_cast<unsigned char>(*pattern)) != std::tolower(static_cast<unsigned char>(*text))) return false;
	}
	return *text == '\0';
}

bool Vfs::Open(const std::string& dir, std::string& error) {
	sections_.clear();
	static const struct { char mode; const char* name; } kSections[] = {{'M', "game"}, {'m', "map"}, {'b', "base"}};
	for (const auto& spec : kSections) {
		Section s;
		s.mode = spec.mode;
		s.root = dir + "/" + spec.name + "/";
		std::string listing;
		if (!ReadDataFile(s.root + ".vfs_index", listing)) continue;
		std::istringstream index(listing);
		std::string line;
		while (std::getline(index, line)) {
			const std::string::size_type tab = line.find('\t');
			if (tab == std::string::npos) continue;
			s.files[Normalize(line.substr(tab + 1))] = std::atol(line.substr(0, tab).c_str());
		}
		sections_.push_back(std::move(s));
	}
	if (sections_.empty()) {
		error = "no unpacked archives under " + dir + " (run sim/oracle/export_lua_vfs.py)";
		return false;
	}
	return true;
}

std::string Vfs::SyncedModes(const char* given) {
	std::string out;
	const std::string modes = (given != nullptr) ? given : "Mmb";
	for (char c : modes) {
		if ((c == 'M' || c == 'm' || c == 'b') && out.find(c) == std::string::npos) out.push_back(c);
	}
	return out;
}

bool Vfs::Exists(const std::string& path, const std::string& modes) const {
	const std::string name = Normalize(path);
	for (char mode : modes) {
		for (const Section& s : sections_) {
			if (s.mode == mode && s.files.count(name) != 0) return true;
		}
	}
	return false;
}

bool Vfs::Load(const std::string& path, const std::string& modes, std::string& data) const {
	const std::string name = Normalize(path);
	for (char mode : modes) {
		for (const Section& s : sections_) {
			if (s.mode != mode || s.files.count(name) == 0) continue;
			if (const auto added = s.added.find(name); added != s.added.end()) {
				data = added->second;
				return true;
			}
			return ReadDataFile(s.root + name, data);   // false: in the archive but not unpacked (not a text file)
		}
	}
	return false;
}

void Vfs::AddFile(const std::string& path, const std::string& data) {
	const std::string name = Normalize(path);
	auto game = std::find_if(sections_.begin(), sections_.end(), [](const Section& s) { return s.mode == 'M'; });
	if (game == sections_.end()) {
		Section s;
		s.mode = 'M';
		game = sections_.insert(sections_.begin(), std::move(s));
	}
	game->files[name] = long(data.size());
	game->added[name] = data;
}

void Vfs::SetDirFilter(const std::string& dir, const std::set<std::string>& baseNames) {
	std::string key = Normalize(dir);
	if (!key.empty() && key.back() != '/') key.push_back('/');
	dirFilters_[key] = baseNames;
}

void Vfs::SetDirExclude(const std::string& dir, const std::set<std::string>& baseNames) {
	std::string key = Normalize(dir);
	if (!key.empty() && key.back() != '/') key.push_back('/');
	dirExcludes_[key] = baseNames;
}

std::vector<std::string> Vfs::DirList(const std::string& dir, const std::string& pattern, const std::string& modes, bool recursive) const {
	std::string key = Normalize(dir);
	if (!key.empty() && key.back() != '/') key.push_back('/');
	std::string prefix = dir;
	if (prefix.empty() || (prefix.back() != '/' && prefix.back() != '\\')) prefix.push_back('/');
	const auto filter = dirFilters_.find(key);
	const auto exclude = dirExcludes_.find(key);

	std::vector<std::string> out;
	for (char mode : modes) {
		for (const Section& s : sections_) {
			if (s.mode != mode) continue;
			for (auto it = s.files.lower_bound(key); it != s.files.end() && it->first.compare(0, key.size(), key) == 0; ++it) {
				const std::string rest = it->first.substr(key.size());
				if (rest.empty()) continue;
				if (!recursive && rest.find('/') != std::string::npos) continue;
				if (!GlobMatch(pattern.c_str(), rest.c_str())) continue;
				if (filter != dirFilters_.end() || exclude != dirExcludes_.end()) {
					const std::string base = rest.substr(0, rest.rfind('.'));
					if (filter != dirFilters_.end() && filter->second.count(base) == 0) continue;
					if (exclude != dirExcludes_.end() && exclude->second.count(base) != 0) continue;
				}
				out.push_back(prefix + rest);
			}
		}
	}
	// CFileHandler::DirList: one sorted set over all sections
	std::sort(out.begin(), out.end());
	out.erase(std::unique(out.begin(), out.end()), out.end());
	return out;
}

std::vector<std::string> Vfs::SubDirs(const std::string& dir, const std::string& pattern, const std::string& modes, bool recursive) const {
	std::string key = Normalize(dir);
	if (!key.empty() && key.back() != '/') key.push_back('/');
	std::string prefix = dir;
	if (prefix.empty() || (prefix.back() != '/' && prefix.back() != '\\')) prefix.push_back('/');

	std::vector<std::string> out;
	for (char mode : modes) {
		for (const Section& s : sections_) {
			if (s.mode != mode) continue;
			for (auto it = s.files.lower_bound(key); it != s.files.end() && it->first.compare(0, key.size(), key) == 0; ++it) {
				const std::string rest = it->first.substr(key.size());
				std::string::size_type from = 0, slash;
				while ((slash = rest.find('/', from)) != std::string::npos) {
					const std::string sub = rest.substr(0, slash);
					const std::string leaf = sub.substr(sub.rfind('/') == std::string::npos ? 0 : sub.rfind('/') + 1);
					if (GlobMatch(pattern.c_str(), leaf.c_str())) out.push_back(prefix + sub + "/");
					if (!recursive) break;
					from = slash + 1;
				}
			}
		}
	}
	std::sort(out.begin(), out.end());
	out.erase(std::unique(out.begin(), out.end()), out.end());
	return out;
}

}  // namespace barsim::lua
