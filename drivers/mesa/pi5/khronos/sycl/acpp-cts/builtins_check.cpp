// Host check of sycl/acpp-cts/cts_extra_builtins.hpp against plain reference arithmetic (C++).
#include <sycl/sycl.hpp>
#include <cmath>
#include <cstdint>
#include <cstdio>

static int fails = 0;
#define CHECK(expr, want)                                                                        \
  do {                                                                                           \
    auto got_ = (expr);                                                                          \
    if (!(got_ == (want))) { ++fails; std::printf("FAIL %s: got %lld want %lld\n", #expr,       \
                                                  (long long)got_, (long long)(want)); }        \
  } while (0)

int main() {
  CHECK(sycl::abs_diff((int8_t)-100, (int8_t)100), (int8_t)(uint8_t)200);
  CHECK(sycl::add_sat((int8_t)100, (int8_t)100), (int8_t)127);
  CHECK(sycl::add_sat((int8_t)-100, (int8_t)-100), (int8_t)-128);
  CHECK(sycl::add_sat((uint8_t)200, (uint8_t)100), (uint8_t)255);
  CHECK(sycl::sub_sat((uint8_t)10, (uint8_t)20), (uint8_t)0);
  CHECK(sycl::sub_sat((int16_t)-30000, (int16_t)10000), (int16_t)-32768);
  CHECK(sycl::hadd((uint8_t)255, (uint8_t)255), (uint8_t)255);
  CHECK(sycl::rhadd((uint8_t)254, (uint8_t)255), (uint8_t)255);
  CHECK(sycl::mul_hi((int32_t)-2, (int32_t)3), (int32_t)-1);
  CHECK(sycl::mul_hi((uint64_t)0xffffffffffffffffull, (uint64_t)2), (uint64_t)1);
  CHECK(sycl::mul_hi((int64_t)-1, (int64_t)-1), (int64_t)0);
  CHECK(sycl::mul_hi((int64_t)INT64_MIN, (int64_t)2), (int64_t)-1);
  CHECK(sycl::mul_hi((int64_t)0x4000000000000000ll, (int64_t)4), (int64_t)1);
  CHECK(sycl::mad_hi((uint16_t)0xffff, (uint16_t)0xffff, (uint16_t)1), (uint16_t)0xffff);
  CHECK(sycl::mad_sat((int8_t)100, (int8_t)2, (int8_t)0), (int8_t)127);
  CHECK(sycl::mad_sat((int64_t)INT64_MAX, (int64_t)-2, (int64_t)0), (int64_t)INT64_MIN);
  CHECK(sycl::mad_sat((uint64_t)UINT64_MAX, (uint64_t)1, (uint64_t)1), (uint64_t)UINT64_MAX);
  CHECK(sycl::rotate((uint8_t)0x81, (uint8_t)1), (uint8_t)0x03);
  CHECK(sycl::rotate((int32_t)1, (int32_t)33), (int32_t)2);
  CHECK(sycl::mad24((int32_t)1000, (int32_t)1000, (int32_t)5), (int32_t)1000005);
  CHECK(sycl::upsample((uint8_t)0x12, (uint8_t)0x34), (uint16_t)0x1234);
  CHECK(sycl::upsample((int32_t)-1, (uint32_t)0), (int64_t)0xffffffff00000000ll);
  CHECK(sycl::bitselect(0xf0, 0x0f, 0x3c), 0xcc);
  CHECK(sycl::any((int16_t)-1), true);
  CHECK(sycl::all(sycl::marray<int, 3>{-1, -2, 3}), false);
  CHECK(sycl::select(1, 2, true), 2);
  auto m = sycl::mul_hi(sycl::marray<int64_t, 2>{-1, 1ll << 62}, sycl::marray<int64_t, 2>{-1, 8});
  CHECK(m[0], 0); CHECK(m[1], 2);
  auto v = sycl::upsample(sycl::vec<uint8_t, 2>{1, 2}, sycl::vec<uint8_t, 2>{3, 4});
  static_assert(std::is_same_v<decltype(v), sycl::vec<uint16_t, 2>>);
  CHECK(v.y(), 0x0204);
  float bf = sycl::bitselect(1.0f, -1.0f, -0.0f);  // takes only the sign bit from b
  CHECK(bf == -1.0f, true);
  CHECK(std::isnan(sycl::nan(0u)), true);
  static_assert(std::is_same_v<decltype(sycl::nan(sycl::marray<uint64_t, 3>{})), sycl::marray<double, 3>>);
  std::printf("builtins_check fails=%d\n", fails);
  return fails != 0;
}
