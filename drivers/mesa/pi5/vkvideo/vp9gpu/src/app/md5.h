// MD5 (RFC 1321), for per-frame checksums.
// SPDX-License-Identifier: BSD-2-Clause
#pragma once

#include <cstddef>
#include <cstdint>
#include <string>

class Md5 {
 public:
  Md5() { Reset(); }
  void Reset();
  void Update(const void *data, size_t len);
  std::string HexDigest();  // finalizes

 private:
  void Block(const uint8_t *p);
  uint32_t a_, b_, c_, d_;
  uint64_t bytes_;
  uint8_t buf_[64];
  size_t used_;
};
