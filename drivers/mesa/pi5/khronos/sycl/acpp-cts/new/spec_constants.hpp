/*
 * Command OS Khronos lane (SYCL-CTS harness patch for AdaptiveCpp): SYCL 2020 specialization constants
 * (specialization_id, kernel_handler, handler::set/get_specialization_constant) on the SSCP JIT.
 * Device reads call __acpp_spec_const_load(key, dst, size) on a buffer that already holds the default; the JIT
 * (LLVMToBackendTranslator::specializeSpecConstants) replaces the call with the value bytes, so the value is a
 * compile-time constant in the generated SPIR-V/PTX/host code and each value set gets its own cached binary.
 * Host-only (non-JIT) execution reads the values through the same config pointer.
 * BSD-2-Clause, like AdaptiveCpp.
 */
#ifndef ACPP_SYCL_SPEC_CONSTANTS_HPP
#define ACPP_SYCL_SPEC_CONSTANTS_HPP

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <memory>
#include <mutex>
#include <string>
#include <string_view>
#include <type_traits>
#include <unordered_map>
#include <utility>
#include <vector>

#include "hipSYCL/common/stable_running_hash.hpp"
#include "hipSYCL/glue/llvm-sscp/spec_constants_config.hpp"
#include "hipSYCL/sycl/libkernel/backend.hpp"

extern "C" void __acpp_spec_const_load(const char *key, void *dst, unsigned long size);

namespace hipsycl::sycl {

template <typename T> class specialization_id {
public:
  using value_type = T;

  template <class... Args>
  explicit constexpr specialization_id(Args &&...args) : _default{std::forward<Args>(args)...} {}

  specialization_id(const specialization_id &) = delete;
  specialization_id(specialization_id &&) = delete;
  specialization_id &operator=(const specialization_id &) = delete;
  specialization_id &operator=(specialization_id &&) = delete;

  // AdaptiveCpp detail: the default value, read by kernel_handler / handler.
  constexpr const T &__default_value() const noexcept { return _default; }

private:
  T _default;
};

namespace detail::spec {

template <std::size_t N> struct key_buf { char c[N]; };
template <std::size_t N1, std::size_t N2>
constexpr key_buf<N1 + N2> key_cat(const char (&a)[N1], const char (&b)[N2]) {
  key_buf<N1 + N2> r{};
  for (std::size_t i = 0; i + 1 < N1; ++i) r.c[i] = a[i];
  r.c[N1 - 1] = '@';
  for (std::size_t i = 0; i < N2; ++i) r.c[N1 + i] = b[i];
  return r;
}

// A key that is the same string in the host and the device part of the single SSCP pass: the id's qualified
// name (via __PRETTY_FUNCTION__) plus the translation unit, so internal-linkage ids that share a name in two
// TUs stay apart.
template <auto &SpecName> ACPP_UNIVERSAL_TARGET inline const char *key() noexcept {
  static constexpr auto k = key_cat(__PRETTY_FUNCTION__, __BASE_FILE__);
  return k.c;
}

using config = glue::sscp::spec_constant_config;
using property = glue::sscp::spec_constants_kernel_property_t;

// Values set on a handler or a kernel_bundle (host only).
class value_set {
public:
  template <auto &SpecName, class T> void set(const T &v) {
    static_assert(std::is_trivially_copyable_v<T>, "specialization constant types must be trivially copyable");
    std::vector<unsigned char> bytes(sizeof(T));
    std::memcpy(bytes.data(), &v, sizeof(T));
    _values[key<SpecName>()] = std::move(bytes);
  }
  template <auto &SpecName> bool contains() const { return _values.count(key<SpecName>()) != 0; }
  template <auto &SpecName> auto get() const {
    using T = typename std::remove_reference_t<decltype(SpecName)>::value_type;
    auto it = _values.find(key<SpecName>());
    if (it == _values.end()) return SpecName.__default_value();
    T v;
    std::memcpy(&v, it->second.data(), sizeof(T));
    return v;
  }
  bool empty() const { return _values.empty(); }
  void merge_from(const value_set &other) {
    for (const auto &e : other._values) _values[e.first] = e.second;
  }
  const std::unordered_map<std::string, std::vector<unsigned char>> &values() const { return _values; }

private:
  std::unordered_map<std::string, std::vector<unsigned char>> _values;
};

// Interned configs live for the program: a binary compiled for one may be reused by any later launch.
inline const config *intern(const value_set &vs) {
  config c;
  for (const auto &e : vs.values()) c.values.push_back(e);
  std::sort(c.values.begin(), c.values.end());
  common::stable_running_hash h;
  for (const auto &e : c.values) {
    h(e.first.data(), e.first.size());
    h(e.second.data(), e.second.size());
  }
  c.unique_hash = h.get_current_hash();
  static std::mutex m;
  static std::unordered_map<std::uint64_t, std::unique_ptr<config>> table;
  std::lock_guard<std::mutex> lock{m};
  auto &slot = table[c.unique_hash];
  if (!slot) slot = std::make_unique<config>(std::move(c));
  return slot.get();
}

} // namespace detail::spec

class kernel_handler {
public:
  template <auto &SpecName>
  ACPP_UNIVERSAL_TARGET typename std::remove_reference_t<decltype(SpecName)>::value_type
  get_specialization_constant() const {
    using T = typename std::remove_reference_t<decltype(SpecName)>::value_type;
    T value = SpecName.__default_value();
    __acpp_backend_switch(
        host_lookup<SpecName>(value),
        __acpp_spec_const_load(detail::spec::key<SpecName>(), &value, sizeof(T)),
        (void)0, (void)0);
    return value;
  }

  // AdaptiveCpp detail
  explicit kernel_handler(detail::spec::property p) noexcept : _p{p} {}

private:
  template <auto &SpecName, class T> void host_lookup(T &value) const {
    auto *cfg = glue::sscp::get_spec_constant_config(_p);
    if (!cfg) return;
    std::string_view k = detail::spec::key<SpecName>();
    for (const auto &e : cfg->values)
      if (e.first == k && e.second.size() == sizeof(T)) std::memcpy(&value, e.second.data(), sizeof(T));
  }

  detail::spec::property _p;
};

namespace detail::spec {

// Kernel functor wrapper: captures the annotated config pointer (a kernel parameter the adaptivity engine
// reads) and passes a kernel_handler to user kernels that take one as their last parameter.
template <class F> auto wrap(const F &f, const config *cfg) {
  property prop{reinterpret_cast<std::intptr_t>(cfg)};
  return [prop, f](auto &&...args) {
    if constexpr (std::is_invocable_v<const F &, decltype(args)..., kernel_handler>)
      f(std::forward<decltype(args)>(args)..., kernel_handler{prop});
    else
      f(std::forward<decltype(args)>(args)...);
  };
}

} // namespace detail::spec
} // namespace hipsycl::sycl

#endif
