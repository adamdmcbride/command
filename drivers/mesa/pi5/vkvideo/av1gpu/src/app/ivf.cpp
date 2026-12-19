// Minimal IVF container reader.
// SPDX-License-Identifier: BSD-2-Clause
#include "ivf.h"

namespace {
uint32_t Le32(const uint8_t *p) {
  return p[0] | (p[1] << 8) | (p[2] << 16) | (static_cast<uint32_t>(p[3]) << 24);
}
uint16_t Le16(const uint8_t *p) { return static_cast<uint16_t>(p[0] | (p[1] << 8)); }
}  // namespace

IvfReader::~IvfReader() {
  if (f_) fclose(f_);
}

bool IvfReader::Open(const std::string &path) {
  f_ = fopen(path.c_str(), "rb");
  if (!f_) return false;
  uint8_t h[32];
  if (fread(h, 1, 32, f_) != 32 || h[0] != 'D' || h[1] != 'K' || h[2] != 'I' || h[3] != 'F') return false;
  const uint16_t header_size = Le16(h + 6);
  fourcc_ = Le32(h + 8);
  width_ = Le16(h + 12);
  height_ = Le16(h + 14);
  frames_ = Le32(h + 24);
  if (header_size > 32) fseek(f_, header_size, SEEK_SET);
  return true;
}

bool IvfReader::Next(std::vector<uint8_t> &frame) {
  uint8_t h[12];
  if (!f_ || fread(h, 1, 12, f_) != 12) return false;
  const uint32_t size = Le32(h);
  if (size > 256u * 1024 * 1024) return false;
  frame.resize(size);
  return fread(frame.data(), 1, size, f_) == size;
}
