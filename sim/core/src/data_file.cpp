// BAR native simulation core. Follows Recoil's rules (GPL v2 or later).
#include "barsim/data_file.h"

#include <cstring>
#include <fstream>
#include <sstream>

#include <zlib.h>

namespace barsim {

bool UnpackDataFile(std::string& bytes) {
	if (bytes.size() < kDataFileHeader || std::memcmp(bytes.data(), kDataFileMagic, 4) != 0) return true;
	uint64_t size = 0;
	for (int i = 0; i < 8; ++i) size |= uint64_t(uint8_t(bytes[4 + i])) << (8 * i);
	if (size > (uint64_t(1) << 32)) return false;
	std::string out(size_t(size), '\0');
	uLongf made = uLongf(size);
	const int rc = uncompress(reinterpret_cast<Bytef*>(out.data()), &made,
		reinterpret_cast<const Bytef*>(bytes.data() + kDataFileHeader), uLong(bytes.size() - kDataFileHeader));
	if (rc != Z_OK || made != size) return false;
	bytes.swap(out);
	return true;
}

bool ReadDataFile(const std::string& path, std::string& out) {
	std::ifstream in(path, std::ios::binary);
	if (!in) return false;
	std::ostringstream ss;
	ss << in.rdbuf();
	out = ss.str();
	return UnpackDataFile(out);
}

std::string PackDataFile(const std::string& bytes, int level) {
	uLongf bound = compressBound(uLong(bytes.size()));
	std::string out(kDataFileHeader + bound, '\0');
	std::memcpy(out.data(), kDataFileMagic, 4);
	for (int i = 0; i < 8; ++i) out[4 + i] = char((uint64_t(bytes.size()) >> (8 * i)) & 0xff);
	if (compress2(reinterpret_cast<Bytef*>(out.data() + kDataFileHeader), &bound,
			reinterpret_cast<const Bytef*>(bytes.data()), uLong(bytes.size()), level) != Z_OK) return std::string();
	out.resize(kDataFileHeader + bound);
	return out;
}

}  // namespace barsim
