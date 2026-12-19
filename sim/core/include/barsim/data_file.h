// BAR native simulation core. Follows Recoil's rules (GPL v2 or later).
#pragma once
// Data files (SIZE-5 E): the one reader of the game's data folder for the core, the Lua host,
// the AI link, the tools and (through BarSimNative.read_data_file) the Godot scripts. The
// packaged game stores large text files packed: kDataFileMagic, the unpacked size (8 bytes,
// little-endian) and a zlib stream. Any other file is read as it is, so a checkout's loose
// files and a package's packed ones give the same bytes.
#include <cstdint>
#include <string>

namespace barsim {

inline constexpr char kDataFileMagic[4] = {'\x89', 'C', 'Z', '\x01'};
inline constexpr size_t kDataFileHeader = 12;

// The file's bytes, unpacked if packed. False when it cannot be read or a packed file is damaged.
bool ReadDataFile(const std::string& path, std::string& out);
// Unpacks `bytes` in place when they are a packed file; true when they were not or unpacked well.
bool UnpackDataFile(std::string& bytes);
// Packs `bytes` (for tests and tools; the packager writes the same format in Python).
std::string PackDataFile(const std::string& bytes, int level = 9);

}  // namespace barsim
