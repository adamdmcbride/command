// BAR native simulation, Lua host. Follows Recoil's rules (GPL v2 or later).
//
// Read-only stand-in for Recoil's VFS as synced Lua sees it (LuaVFS,
// CFileHandler, CVFSHandler): the game archive ("M"), the map archive ("m")
// and the base content ("b"), each an unpacked directory with an index of
// every path the archive holds (sim/oracle/export_lua_vfs.py). Names are
// matched in lower case, as CVFSHandler stores them.
#pragma once

#include <map>
#include <set>
#include <string>
#include <vector>

namespace barsim::lua {

class Vfs {
public:
	// `dir` holds game/, map/ and base/ (any may be missing).
	bool Open(const std::string& dir, std::string& error);
	bool IsOpen() const { return !sections_.empty(); }

	// LuaVFS::GetModes for a synced state: raw and menu access are forbidden,
	// the default is every archive.
	static std::string SyncedModes(const char* given);

	// CFileHandler::LoadStringData / FileExists
	bool Load(const std::string& path, const std::string& modes, std::string& data) const;
	bool Exists(const std::string& path, const std::string& modes) const;
	// CFileHandler::DirList / SubDirs: `dir` as given plus the lower-case name
	std::vector<std::string> DirList(const std::string& dir, const std::string& pattern, const std::string& modes, bool recursive) const;
	std::vector<std::string> SubDirs(const std::string& dir, const std::string& pattern, const std::string& modes, bool recursive) const;

	// Keeps DirList of one directory to the files whose base name (without
	// extension) is listed: how a host loads a chosen set of gadgets through
	// BAR's unchanged gadget handler.
	void SetDirFilter(const std::string& dir, const std::set<std::string>& baseNames);
	// The opposite: files of one directory DirList leaves out.
	void SetDirExclude(const std::string& dir, const std::set<std::string>& baseNames);

	// A file in the game archive ("M") that is not in the unpacked one, or another
	// content for one that is (tests, tools: a gadget of their own). Call after Open.
	void AddFile(const std::string& path, const std::string& data);

	static std::string Normalize(const std::string& path);
	static bool GlobMatch(const char* pattern, const char* text);

private:
	struct Section {
		char mode = 0;
		std::string root;
		std::map<std::string, long> files;      // lower-case path -> size
		std::map<std::string, std::string> added;   // AddFile: lower-case path -> contents
	};
	std::vector<Section> sections_;
	std::map<std::string, std::set<std::string>> dirFilters_;
	std::map<std::string, std::set<std::string>> dirExcludes_;
};

}  // namespace barsim::lua
