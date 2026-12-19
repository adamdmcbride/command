/*
 * Command OS Khronos lane: SYCL 2020 builtins that AdaptiveCpp a6ac4b3f leaves as "TODO" (integer
 * abs_diff/add_sat/hadd/rhadd/mad_hi/mad_sat/mul_hi/rotate/sub_sat/upsample/mad24) or lacks (relational
 * any/all/bitselect/select, nan) and the sycl::opencl::cl_* aliases. Portable C++ on the scalar, applied element-wise to vec/marray; no i128
 * (llvm-spirv does not take it). Test-harness patch for SYCL-CTS math_builtin_api; off the AdaptiveCpp
 * tree unless sycl/acpp-cts.patch is applied. BSD-2-Clause, like AdaptiveCpp.
 */
#ifndef ACPP_CTS_EXTRA_BUILTINS_HPP
#define ACPP_CTS_EXTRA_BUILTINS_HPP

#include <cstdint>
#include <cstring>
#include <limits>
#include <type_traits>

#include "builtin_utils.hpp"
#include "generic_builtins.hpp"
#include "hipSYCL/sycl/libkernel/backend.hpp"
#include "hipSYCL/sycl/libkernel/half.hpp"
#include "hipSYCL/sycl/libkernel/marray.hpp"
#include "hipSYCL/sycl/libkernel/vec.hpp"

namespace hipsycl::sycl {
namespace detail::cts {

template <class T> using U = std::make_unsigned_t<T>;

template <class T> HIPSYCL_BUILTIN T abs_diff(T x, T y) noexcept {
  return static_cast<T>(x > y ? static_cast<U<T>>(static_cast<U<T>>(x) - static_cast<U<T>>(y))
                              : static_cast<U<T>>(static_cast<U<T>>(y) - static_cast<U<T>>(x)));
}
template <class T> HIPSYCL_BUILTIN T add_sat(T x, T y) noexcept {
  T r;
  if (!__builtin_add_overflow(x, y, &r)) return r;
  if constexpr (std::is_unsigned_v<T>) return std::numeric_limits<T>::max();
  else return y > 0 ? std::numeric_limits<T>::max() : std::numeric_limits<T>::min();
}
template <class T> HIPSYCL_BUILTIN T sub_sat(T x, T y) noexcept {
  T r;
  if (!__builtin_sub_overflow(x, y, &r)) return r;
  if constexpr (std::is_unsigned_v<T>) return T(0);
  else return y < 0 ? std::numeric_limits<T>::max() : std::numeric_limits<T>::min();
}
template <class T> HIPSYCL_BUILTIN T hadd(T x, T y) noexcept {
  return static_cast<T>((x >> 1) + (y >> 1) + (x & y & 1));
}
template <class T> HIPSYCL_BUILTIN T rhadd(T x, T y) noexcept {
  return static_cast<T>((x >> 1) + (y >> 1) + ((x | y) & 1));
}
// High half of the full product. Narrow types widen; 64-bit uses 32-bit limbs.
template <class T> HIPSYCL_BUILTIN T mul_hi(T x, T y) noexcept {
  constexpr int B = sizeof(T) * 8;
  if constexpr (sizeof(T) < 8) {
    using W = std::conditional_t<std::is_signed_v<T>, int64_t, uint64_t>;
    return static_cast<T>((static_cast<W>(x) * static_cast<W>(y)) >> B);
  } else {
    uint64_t a = static_cast<uint64_t>(x), b = static_cast<uint64_t>(y);
    uint64_t a0 = a & 0xffffffffu, a1 = a >> 32, b0 = b & 0xffffffffu, b1 = b >> 32;
    uint64_t p00 = a0 * b0, p01 = a0 * b1, p10 = a1 * b0, p11 = a1 * b1;
    uint64_t mid = (p00 >> 32) + (p01 & 0xffffffffu) + (p10 & 0xffffffffu);
    uint64_t hi = p11 + (p01 >> 32) + (p10 >> 32) + (mid >> 32);
    if constexpr (std::is_signed_v<T>) {  // signed correction of the unsigned product
      if (x < 0) hi -= b;
      if (y < 0) hi -= a;
    }
    return static_cast<T>(hi);
  }
}
template <class T> HIPSYCL_BUILTIN T mad_hi(T x, T y, T z) noexcept {
  return static_cast<T>(mul_hi(x, y) + z);
}
template <class T> HIPSYCL_BUILTIN T mad_sat(T x, T y, T z) noexcept {
  if constexpr (sizeof(T) < 8) {
    using W = std::conditional_t<std::is_signed_v<T>, int64_t, uint64_t>;
    W r = static_cast<W>(x) * static_cast<W>(y) + static_cast<W>(z);
    if (r > static_cast<W>(std::numeric_limits<T>::max())) return std::numeric_limits<T>::max();
    if constexpr (std::is_signed_v<T>)
      if (r < static_cast<W>(std::numeric_limits<T>::min())) return std::numeric_limits<T>::min();
    return static_cast<T>(r);
  } else {
    T p;
    if (__builtin_mul_overflow(x, y, &p)) {
      if constexpr (std::is_unsigned_v<T>) return std::numeric_limits<T>::max();
      else return ((x < 0) != (y < 0)) ? std::numeric_limits<T>::min() : std::numeric_limits<T>::max();
    }
    return add_sat(p, z);
  }
}
template <class T> HIPSYCL_BUILTIN T rotate(T v, T i) noexcept {
  constexpr unsigned B = sizeof(T) * 8;
  unsigned n = static_cast<unsigned>(static_cast<U<T>>(i) % B);
  U<T> u = static_cast<U<T>>(v);
  return static_cast<T>(n == 0 ? u : static_cast<U<T>>((u << n) | (u >> (B - n))));
}
template <class T> HIPSYCL_BUILTIN T mad24(T x, T y, T z) noexcept {
  return static_cast<T>(x * y + z);
}

template <class T> struct wider;
template <> struct wider<char> { using type = int16_t; };
template <> struct wider<signed char> { using type = int16_t; };
template <> struct wider<unsigned char> { using type = uint16_t; };
template <> struct wider<short> { using type = int32_t; };
template <> struct wider<unsigned short> { using type = uint32_t; };
template <> struct wider<int> { using type = int64_t; };
template <> struct wider<unsigned int> { using type = uint64_t; };
template <class T> using wider_t = typename wider<T>::type;

template <class T> HIPSYCL_BUILTIN wider_t<T> upsample(T hi, U<T> lo) noexcept {
  return static_cast<wider_t<T>>((static_cast<U<wider_t<T>>>(static_cast<U<T>>(hi)) << (sizeof(T) * 8)) |
                                 static_cast<U<wider_t<T>>>(lo));
}

template <class T> HIPSYCL_BUILTIN T bitselect(T a, T b, T c) noexcept {
  if constexpr (std::is_integral_v<T>) {
    return static_cast<T>((a & ~c) | (b & c));
  } else {
    using I = std::conditional_t<sizeof(T) == 8, uint64_t,
                                 std::conditional_t<sizeof(T) == 4, uint32_t, uint16_t>>;
    I ia, ib, ic;
    std::memcpy(&ia, &a, sizeof(T)); std::memcpy(&ib, &b, sizeof(T)); std::memcpy(&ic, &c, sizeof(T));
    I r = static_cast<I>((ia & ~ic) | (ib & ic));
    T out; std::memcpy(&out, &r, sizeof(T));
    return out;
  }
}

template <class T> struct nan_of;
template <> struct nan_of<uint16_t> { using type = half; };
template <> struct nan_of<uint32_t> { using type = float; };
template <> struct nan_of<unsigned long> { using type = double; };
template <> struct nan_of<unsigned long long> { using type = double; };
template <class T> using nan_of_t = typename nan_of<T>::type;
template <class T> HIPSYCL_BUILTIN nan_of_t<T> nan(T) noexcept {
  return static_cast<nan_of_t<T>>(std::numeric_limits<float>::quiet_NaN());
}

template <class T> struct is_int : is_valid_generic_integer_scalar<T> {};
template <class T> struct is_sint : std::bool_constant<is_int<T>::value && std::is_signed_v<T>> {};
template <class T>
struct is_bitsel : std::bool_constant<is_int<T>::value || is_valid_generic_float_scalar<T>::value> {};

// element-wise helpers over scalar / vec / marray
template <class G> HIPSYCL_BUILTIN constexpr std::size_t n_of() {
  if constexpr (builtin_input_is_nonscalar_v<G>) return builtin_input_num_elems_v<G>; else return 1;
}
template <class R, class F, class... G> HIPSYCL_BUILTIN R map(F f, G... g) noexcept {
  R r;
  for (std::size_t i = 0; i < n_of<R>(); ++i) data_element(r, i) = f(data_element(g, i)...);
  return r;
}

template <class G, class NewT> struct rebind { using type = NewT; };
template <class T, std::size_t N, class NewT> struct rebind<marray<T, N>, NewT> { using type = marray<NewT, N>; };
template <class T, int N, class S, class NewT> struct rebind<vec<T, N, S>, NewT> { using type = vec<NewT, N>; };
template <class G, class NewT> using rebind_t = typename rebind<G, NewT>::type;

} // namespace detail::cts

#define ACPP_CTS_INT2(name)                                                                       \
  template <class G1, class G2,                                                                   \
            std::enable_if_t<detail::builtin_inputs_are_compatible_v<G1, G2> &&                   \
                                 detail::cts::is_int<detail::builtin_input_element_t<G1>>::value, \
                             bool> = true>                                                        \
  HIPSYCL_BUILTIN detail::builtin_input_return_t<G1> name(G1 x, G2 y) noexcept {                  \
    using E = detail::builtin_input_element_t<G1>;                                                \
    if constexpr (!detail::builtin_input_is_nonscalar_v<G1>) return detail::cts::name<E>(x, y);   \
    else return detail::cts::map<detail::builtin_input_return_t<G1>>(                             \
        [](E a, E b) { return detail::cts::name<E>(a, b); }, x, y);                               \
  }
#define ACPP_CTS_INT3(name)                                                                       \
  template <class G1, class G2, class G3,                                                         \
            std::enable_if_t<detail::builtin_inputs_are_compatible_v<G1, G2, G3> &&               \
                                 detail::cts::is_int<detail::builtin_input_element_t<G1>>::value, \
                             bool> = true>                                                        \
  HIPSYCL_BUILTIN detail::builtin_input_return_t<G1> name(G1 x, G2 y, G3 z) noexcept {            \
    using E = detail::builtin_input_element_t<G1>;                                                \
    if constexpr (!detail::builtin_input_is_nonscalar_v<G1>) return detail::cts::name<E>(x, y, z);\
    else return detail::cts::map<detail::builtin_input_return_t<G1>>(                             \
        [](E a, E b, E c) { return detail::cts::name<E>(a, b, c); }, x, y, z);                    \
  }

ACPP_CTS_INT2(abs_diff)
ACPP_CTS_INT2(add_sat)
ACPP_CTS_INT2(sub_sat)
ACPP_CTS_INT2(hadd)
ACPP_CTS_INT2(rhadd)
ACPP_CTS_INT2(mul_hi)
ACPP_CTS_INT2(rotate)
ACPP_CTS_INT3(mad_hi)
ACPP_CTS_INT3(mad_sat)

template <class G1, class G2, class G3,
          std::enable_if_t<detail::builtin_inputs_are_compatible_v<G1, G2, G3> &&
                               detail::is_valid_generic_integer_32<G1>::value, bool> = true>
HIPSYCL_BUILTIN detail::builtin_input_return_t<G1> mad24(G1 x, G2 y, G3 z) noexcept {
  using E = detail::builtin_input_element_t<G1>;
  if constexpr (!detail::builtin_input_is_nonscalar_v<G1>) return detail::cts::mad24<E>(x, y, z);
  else return detail::cts::map<detail::builtin_input_return_t<G1>>(
      [](E a, E b, E c) { return detail::cts::mad24<E>(a, b, c); }, x, y, z);
}

template <class G1, class G2,
          std::enable_if_t<detail::cts::is_int<detail::builtin_input_element_t<G1>>::value &&
                               (sizeof(detail::builtin_input_element_t<G1>) < 8), bool> = true>
HIPSYCL_BUILTIN auto upsample(G1 hi, G2 lo) noexcept {
  using E = detail::builtin_input_element_t<G1>;
  using W = detail::cts::wider_t<E>;
  using UE = std::make_unsigned_t<E>;
  if constexpr (!detail::builtin_input_is_nonscalar_v<G1>) return detail::cts::upsample<E>(hi, lo);
  else return detail::cts::map<detail::cts::rebind_t<detail::builtin_input_return_t<G1>, W>>(
      [](E a, UE b) { return detail::cts::upsample<E>(a, b); }, hi, lo);
}

template <class G, std::enable_if_t<detail::cts::is_bitsel<detail::builtin_input_element_t<G>>::value, bool> = true>
HIPSYCL_BUILTIN detail::builtin_input_return_t<G> bitselect(G a, G b, G c) noexcept {
  using E = detail::builtin_input_element_t<G>;
  if constexpr (!detail::builtin_input_is_nonscalar_v<G>) return detail::cts::bitselect<E>(a, b, c);
  else return detail::cts::map<detail::builtin_input_return_t<G>>(
      [](E x, E y, E z) { return detail::cts::bitselect<E>(x, y, z); }, a, b, c);
}

// select(a, b, c): c ? b : a (scalar bool, marray<bool>)
template <class T, std::enable_if_t<detail::cts::is_bitsel<T>::value, bool> = true>
HIPSYCL_BUILTIN T select(T a, T b, bool c) noexcept { return c ? b : a; }
template <class T, std::size_t N, std::enable_if_t<detail::cts::is_bitsel<T>::value, bool> = true>
HIPSYCL_BUILTIN marray<T, N> select(marray<T, N> a, marray<T, N> b, marray<bool, N> c) noexcept {
  marray<T, N> r;
  for (std::size_t i = 0; i < N; ++i) r[i] = c[i] ? b[i] : a[i];
  return r;
}

// any / all: scalar and marray of signed integers -> bool (most significant bit)
template <class T, std::enable_if_t<detail::cts::is_sint<T>::value, bool> = true>
HIPSYCL_BUILTIN bool any(T x) noexcept { return x < 0; }
template <class T, std::enable_if_t<detail::cts::is_sint<T>::value, bool> = true>
HIPSYCL_BUILTIN bool all(T x) noexcept { return x < 0; }
template <class T, std::size_t N, std::enable_if_t<detail::cts::is_sint<T>::value, bool> = true>
HIPSYCL_BUILTIN bool any(marray<T, N> x) noexcept {
  for (std::size_t i = 0; i < N; ++i) if (x[i] < 0) return true;
  return false;
}
template <class T, std::size_t N, std::enable_if_t<detail::cts::is_sint<T>::value, bool> = true>
HIPSYCL_BUILTIN bool all(marray<T, N> x) noexcept {
  for (std::size_t i = 0; i < N; ++i) if (!(x[i] < 0)) return false;
  return true;
}

// nan(unsigned code): half / float / double quiet NaN, scalar / vec / marray
template <class T, std::enable_if_t<std::is_unsigned_v<T> && (sizeof(T) >= 2) && !std::is_same_v<T, bool>, bool> = true>
HIPSYCL_BUILTIN detail::cts::nan_of_t<T> nan(T c) noexcept { return detail::cts::nan<T>(c); }
template <class T, int N, class S, std::enable_if_t<std::is_unsigned_v<T> && (sizeof(T) >= 2), bool> = true>
HIPSYCL_BUILTIN vec<detail::cts::nan_of_t<T>, N> nan(vec<T, N, S> c) noexcept {
  vec<detail::cts::nan_of_t<T>, N> r;
  for (int i = 0; i < N; ++i) detail::data_element(r, i) = detail::cts::nan<T>(T(0));
  (void)c;
  return r;
}
template <class T, std::size_t N, std::enable_if_t<std::is_unsigned_v<T> && (sizeof(T) >= 2), bool> = true>
HIPSYCL_BUILTIN marray<detail::cts::nan_of_t<T>, N> nan(marray<T, N> c) noexcept {
  marray<detail::cts::nan_of_t<T>, N> r;
  for (std::size_t i = 0; i < N; ++i) r[i] = detail::cts::nan<T>(c[i]);
  return r;
}

#undef ACPP_CTS_INT2
#undef ACPP_CTS_INT3

// SYCL 2020 4.14.2.1 (deprecated, still specified): sycl::opencl::cl_* scalar aliases.
namespace opencl {
using cl_bool = bool;
using cl_char = std::int8_t;
using cl_uchar = std::uint8_t;
using cl_short = std::int16_t;
using cl_ushort = std::uint16_t;
using cl_int = std::int32_t;
using cl_uint = std::uint32_t;
using cl_long = std::int64_t;
using cl_ulong = std::uint64_t;
using cl_half = half;
using cl_float = float;
using cl_double = double;
} // namespace opencl

} // namespace hipsycl::sycl

#endif
