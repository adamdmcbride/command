// Minimal IVF container reader.
// SPDX-License-Identifier: BSD-2-Clause
#pragma once

#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>

class IvfReader {
 public:
  ~IvfReader();
  bool Open(const std::string &path);
  bool Next(std::vector<uint8_t> &frame);  // false at end of file
  int width() const { return width_; }
  int height() const { return height_; }
  uint32_t fourcc() const { return fourcc_; }
  uint32_t frame_count() const { return frames_; }

 private:
  FILE *f_ = nullptr;
  int width_ = 0, height_ = 0;
  uint32_t fourcc_ = 0, frames_ = 0;
};
