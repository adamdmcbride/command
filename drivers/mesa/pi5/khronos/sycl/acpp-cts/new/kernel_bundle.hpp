/*
 * Command OS Khronos lane (SYCL-CTS harness patch for AdaptiveCpp): SYCL 2020 kernel bundles (4.11) as a host
 * facade over AdaptiveCpp's SSCP model. Kernel ids come from a registry filled at program start by every
 * kernel submission site (handler::submit_kernel instantiates a registrar per kernel name); every bundle holds
 * one device image with its kernels and devices; compile/link/build change the state and keep the
 * specialization constant values, which handler::use_kernel_bundle hands to the JIT (spec_constants.hpp) where
 * the binary is built per value set and cached. BSD-2-Clause, like AdaptiveCpp.
 */
#ifndef ACPP_SYCL_KERNEL_BUNDLE_HPP
#define ACPP_SYCL_KERNEL_BUNDLE_HPP

#include <algorithm>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <type_traits>
#include <vector>

#include "backend.hpp"
#include "context.hpp"
#include "device.hpp"
#include "exception.hpp"
#include "kernel.hpp"
#include "property.hpp"
#include "spec_constants.hpp"

namespace hipsycl::sycl {

enum class bundle_state { input, object, executable };

class kernel_id;
namespace detail::kb {

struct registry {
  std::mutex m;
  std::vector<std::string> names;  // index = id; append-only
  static registry &get() { static registry r; return r; }
  std::size_t add(const std::string &n) {
    std::lock_guard<std::mutex> l{m};
    for (std::size_t i = 0; i < names.size(); ++i) if (names[i] == n) return i;
    names.push_back(n);
    return names.size() - 1;
  }
  std::size_t size() { std::lock_guard<std::mutex> l{m}; return names.size(); }
  const char *name(std::size_t i) { std::lock_guard<std::mutex> l{m}; return names[i].c_str(); }
};

template <class Name> inline const char *type_key() { return __PRETTY_FUNCTION__; }

// One per named kernel: registered when the program starts (dynamic init of an odr-used inline variable).
template <class Name> struct registrar {
  static inline const std::size_t index = registry::get().add(type_key<Name>());
};

} // namespace detail::kb

class kernel_id {
public:
  kernel_id() = delete;
  const char *get_name() const noexcept { return detail::kb::registry::get().name(_index); }
  friend bool operator==(const kernel_id &a, const kernel_id &b) { return a._index == b._index; }
  friend bool operator!=(const kernel_id &a, const kernel_id &b) { return a._index != b._index; }
  // AdaptiveCpp detail
  explicit kernel_id(std::size_t i) : _index{i} {}
  std::size_t __index() const { return _index; }

private:
  std::size_t _index;
};

template <typename KernelName> kernel_id get_kernel_id() {
  return kernel_id{detail::kb::registrar<KernelName>::index};
}

inline std::vector<kernel_id> get_kernel_ids() {
  std::vector<kernel_id> r;
  auto n = detail::kb::registry::get().size();
  for (std::size_t i = 0; i < n; ++i) r.push_back(kernel_id{i});
  return r;
}

inline bool is_compatible(const std::vector<kernel_id> &, const device &) {
  // SSCP JIT-compiles every kernel for every device AdaptiveCpp runs on; attribute-based incompatibility
  // (device_has, reqd_work_group_size) is not tracked yet.
  return true;
}
template <typename KernelName> bool is_compatible(const device &dev) {
  return is_compatible({get_kernel_id<KernelName>()}, dev);
}

template <bundle_state State> class kernel_bundle;

namespace detail::kb {
struct bundle_data {
  context ctx;
  std::vector<device> devs;
  std::vector<kernel_id> ids;
  spec::value_set spec_values;
};
inline bool contains_id(const std::vector<kernel_id> &v, const kernel_id &k) {
  return std::find(v.begin(), v.end(), k) != v.end();
}
inline void check_devices(const context &ctx, const std::vector<device> &devs) {
  if (devs.empty())
    throw exception{make_error_code(errc::invalid), "kernel_bundle: empty device list"};
  auto cdevs = ctx.get_devices();
  for (const auto &d : devs)
    if (std::find(cdevs.begin(), cdevs.end(), d) == cdevs.end())
      throw exception{make_error_code(errc::invalid), "kernel_bundle: device not in context"};
}
template <bundle_state State>
kernel_bundle<State> make(std::shared_ptr<bundle_data> d);
template <bundle_state State>
const std::shared_ptr<bundle_data> &data_of(const kernel_bundle<State> &b);
} // namespace detail::kb

template <bundle_state State> class device_image {
public:
  device_image() = delete;
  bool has_kernel(const kernel_id &k) const noexcept { return detail::kb::contains_id(_d->ids, k); }
  bool has_kernel(const kernel_id &k, const device &dev) const noexcept {
    return has_kernel(k) && std::find(_d->devs.begin(), _d->devs.end(), dev) != _d->devs.end();
  }
  friend bool operator==(const device_image &a, const device_image &b) { return a._d == b._d; }
  friend bool operator!=(const device_image &a, const device_image &b) { return a._d != b._d; }
  // AdaptiveCpp detail
  explicit device_image(std::shared_ptr<detail::kb::bundle_data> d) : _d{std::move(d)} {}

private:
  std::shared_ptr<detail::kb::bundle_data> _d;
};

template <bundle_state State> class kernel_bundle {
public:
  using device_image_iterator = const device_image<State> *;

  kernel_bundle() = delete;

  bool empty() const noexcept { return _d->ids.empty(); }
  backend get_backend() const noexcept { return _d->devs.front().get_backend(); }
  context get_context() const noexcept { return _d->ctx; }
  std::vector<device> get_devices() const noexcept { return _d->devs; }

  bool has_kernel(const kernel_id &k) const noexcept { return detail::kb::contains_id(_d->ids, k); }
  bool has_kernel(const kernel_id &k, const device &dev) const noexcept {
    return has_kernel(k) && std::find(_d->devs.begin(), _d->devs.end(), dev) != _d->devs.end();
  }
  template <typename KernelName> bool has_kernel() const noexcept { return has_kernel(get_kernel_id<KernelName>()); }
  template <typename KernelName> bool has_kernel(const device &dev) const noexcept {
    return has_kernel(get_kernel_id<KernelName>(), dev);
  }
  std::vector<kernel_id> get_kernel_ids() const { return _d->ids; }

  bool contains_specialization_constants() const noexcept { return !_d->spec_values.empty(); }
  bool native_specialization_constant() const noexcept { return true; }  // folded by the JIT per value set
  template <auto &SpecName> bool has_specialization_constant() const noexcept { return true; }

  template <auto &SpecName, bundle_state S = State, std::enable_if_t<S == bundle_state::input, int> = 0>
  void set_specialization_constant(typename std::remove_reference_t<decltype(SpecName)>::value_type value) {
    _d->spec_values.template set<SpecName>(value);
  }
  template <auto &SpecName>
  typename std::remove_reference_t<decltype(SpecName)>::value_type get_specialization_constant() const {
    return _d->spec_values.template get<SpecName>();
  }

  device_image_iterator begin() const { return _images.data(); }
  device_image_iterator end() const { return _images.data() + _images.size(); }

  template <bundle_state S = State, std::enable_if_t<S == bundle_state::executable, int> = 0>
  kernel get_kernel(const kernel_id &k) const {
    if (!has_kernel(k))
      throw exception{make_error_code(errc::invalid), "kernel_bundle::get_kernel: kernel not in bundle"};
    return kernel{0, _d->ctx};
  }
  template <typename KernelName, bundle_state S = State, std::enable_if_t<S == bundle_state::executable, int> = 0>
  kernel get_kernel() const {
    return get_kernel(get_kernel_id<KernelName>());
  }

  friend bool operator==(const kernel_bundle &a, const kernel_bundle &b) { return a._d == b._d; }
  friend bool operator!=(const kernel_bundle &a, const kernel_bundle &b) { return a._d != b._d; }

  // AdaptiveCpp detail
  explicit kernel_bundle(std::shared_ptr<detail::kb::bundle_data> d) : _d{std::move(d)} {
    if (!_d->ids.empty()) _images.emplace_back(_d);
  }
  const std::shared_ptr<detail::kb::bundle_data> &__data() const { return _d; }

private:
  std::shared_ptr<detail::kb::bundle_data> _d;
  std::vector<device_image<State>> _images;
};

namespace detail::kb {
template <bundle_state State> kernel_bundle<State> make(std::shared_ptr<bundle_data> d) {
  return kernel_bundle<State>{std::move(d)};
}
template <bundle_state To, bundle_state From> kernel_bundle<To> convert(const kernel_bundle<From> &b,
                                                                         const std::vector<device> &devs) {
  check_devices(b.get_context(), devs);
  for (const auto &d : devs) {
    auto bd = b.get_devices();
    if (std::find(bd.begin(), bd.end(), d) == bd.end())
      throw exception{make_error_code(errc::invalid), "kernel_bundle: device not in the bundle"};
  }
  auto nd = std::make_shared<bundle_data>(*b.__data());
  nd->devs = devs;
  return make<To>(std::move(nd));
}
} // namespace detail::kb

template <bundle_state State>
kernel_bundle<State> get_kernel_bundle(const context &ctx, const std::vector<device> &devs) {
  detail::kb::check_devices(ctx, devs);
  auto d = std::make_shared<detail::kb::bundle_data>(detail::kb::bundle_data{ctx, devs, get_kernel_ids(), {}});
  return detail::kb::make<State>(std::move(d));
}
template <bundle_state State>
kernel_bundle<State> get_kernel_bundle(const context &ctx, const std::vector<device> &devs,
                                       const std::vector<kernel_id> &ids) {
  detail::kb::check_devices(ctx, devs);
  std::vector<kernel_id> uniq;
  for (const auto &k : ids) if (!detail::kb::contains_id(uniq, k)) uniq.push_back(k);
  auto d = std::make_shared<detail::kb::bundle_data>(detail::kb::bundle_data{ctx, devs, uniq, {}});
  return detail::kb::make<State>(std::move(d));
}
template <bundle_state State, typename Selector>
kernel_bundle<State> get_kernel_bundle(const context &ctx, const std::vector<device> &devs, Selector selector) {
  detail::kb::check_devices(ctx, devs);
  std::vector<kernel_id> ids;
  auto all = get_kernel_bundle<State>(ctx, devs);
  for (const auto &img : all)
    if (selector(img))
      for (const auto &k : all.get_kernel_ids()) if (img.has_kernel(k)) ids.push_back(k);
  return get_kernel_bundle<State>(ctx, devs, ids);
}
template <bundle_state State> kernel_bundle<State> get_kernel_bundle(const context &ctx) {
  return get_kernel_bundle<State>(ctx, ctx.get_devices());
}
template <bundle_state State>
kernel_bundle<State> get_kernel_bundle(const context &ctx, const std::vector<kernel_id> &ids) {
  return get_kernel_bundle<State>(ctx, ctx.get_devices(), ids);
}
template <bundle_state State, typename Selector,
          std::enable_if_t<std::is_invocable_r_v<bool, Selector, const device_image<State> &>, int> = 0>
kernel_bundle<State> get_kernel_bundle(const context &ctx, Selector selector) {
  return get_kernel_bundle<State>(ctx, ctx.get_devices(), selector);
}
template <typename KernelName, bundle_state State>
kernel_bundle<State> get_kernel_bundle(const context &ctx) {
  return get_kernel_bundle<State>(ctx, ctx.get_devices(), {get_kernel_id<KernelName>()});
}
template <typename KernelName, bundle_state State>
kernel_bundle<State> get_kernel_bundle(const context &ctx, const std::vector<device> &devs) {
  return get_kernel_bundle<State>(ctx, devs, {get_kernel_id<KernelName>()});
}

template <bundle_state State> bool has_kernel_bundle(const context &ctx, const std::vector<device> &devs) {
  detail::kb::check_devices(ctx, devs);
  return !get_kernel_ids().empty();
}
template <bundle_state State>
bool has_kernel_bundle(const context &ctx, const std::vector<device> &devs, const std::vector<kernel_id> &ids) {
  detail::kb::check_devices(ctx, devs);
  for (const auto &d : devs) if (!is_compatible(ids, d)) return false;
  return true;
}
template <bundle_state State> bool has_kernel_bundle(const context &ctx) {
  return has_kernel_bundle<State>(ctx, ctx.get_devices());
}
template <bundle_state State> bool has_kernel_bundle(const context &ctx, const std::vector<kernel_id> &ids) {
  return has_kernel_bundle<State>(ctx, ctx.get_devices(), ids);
}
template <typename KernelName, bundle_state State> bool has_kernel_bundle(const context &ctx) {
  return has_kernel_bundle<State>(ctx, {get_kernel_id<KernelName>()});
}
template <typename KernelName, bundle_state State>
bool has_kernel_bundle(const context &ctx, const std::vector<device> &devs) {
  return has_kernel_bundle<State>(ctx, devs, {get_kernel_id<KernelName>()});
}

template <bundle_state State> kernel_bundle<State> join(const std::vector<kernel_bundle<State>> &bundles) {
  if (bundles.empty())
    throw exception{make_error_code(errc::invalid), "join: no bundles"};
  auto d = std::make_shared<detail::kb::bundle_data>(*bundles.front().__data());
  for (const auto &b : bundles) {
    if (b.get_context() != d->ctx)
      throw exception{make_error_code(errc::invalid), "join: bundles have different contexts"};
    for (const auto &k : b.get_kernel_ids()) if (!detail::kb::contains_id(d->ids, k)) d->ids.push_back(k);
    for (const auto &dev : b.get_devices())
      if (std::find(d->devs.begin(), d->devs.end(), dev) == d->devs.end()) d->devs.push_back(dev);
    d->spec_values.merge_from(b.__data()->spec_values);
  }
  return detail::kb::make<State>(std::move(d));
}

inline kernel_bundle<bundle_state::object> compile(const kernel_bundle<bundle_state::input> &b,
                                                   const std::vector<device> &devs,
                                                   const property_list & = {}) {
  return detail::kb::convert<bundle_state::object>(b, devs);
}
inline kernel_bundle<bundle_state::object> compile(const kernel_bundle<bundle_state::input> &b,
                                                   const property_list &p = {}) {
  return compile(b, b.get_devices(), p);
}
inline kernel_bundle<bundle_state::executable> link(const std::vector<kernel_bundle<bundle_state::object>> &bs,
                                                    const std::vector<device> &devs,
                                                    const property_list & = {}) {
  auto j = join(bs);
  return detail::kb::convert<bundle_state::executable>(j, devs);
}
inline kernel_bundle<bundle_state::executable> link(const kernel_bundle<bundle_state::object> &b,
                                                    const property_list &p = {}) {
  return link(std::vector<kernel_bundle<bundle_state::object>>{b}, b.get_devices(), p);
}
inline kernel_bundle<bundle_state::executable> link(const std::vector<kernel_bundle<bundle_state::object>> &bs,
                                                    const property_list &p = {}) {
  std::vector<device> devs;
  for (const auto &b : bs)
    for (const auto &d : b.get_devices())
      if (std::find(devs.begin(), devs.end(), d) == devs.end()) devs.push_back(d);
  return link(bs, devs, p);
}
inline kernel_bundle<bundle_state::executable> link(const kernel_bundle<bundle_state::object> &b,
                                                    const std::vector<device> &devs,
                                                    const property_list &p = {}) {
  return link(std::vector<kernel_bundle<bundle_state::object>>{b}, devs, p);
}
inline kernel_bundle<bundle_state::executable> build(const kernel_bundle<bundle_state::input> &b,
                                                     const std::vector<device> &devs,
                                                     const property_list & = {}) {
  return detail::kb::convert<bundle_state::executable>(b, devs);
}
inline kernel_bundle<bundle_state::executable> build(const kernel_bundle<bundle_state::input> &b,
                                                     const property_list &p = {}) {
  return build(b, b.get_devices(), p);
}

} // namespace hipsycl::sycl

template <> struct std::hash<hipsycl::sycl::kernel_id> {
  std::size_t operator()(const hipsycl::sycl::kernel_id &k) const { return std::hash<std::size_t>{}(k.__index()); }
};
template <hipsycl::sycl::bundle_state S> struct std::hash<hipsycl::sycl::kernel_bundle<S>> {
  std::size_t operator()(const hipsycl::sycl::kernel_bundle<S> &b) const {
    return std::hash<const void *>{}(b.__data().get());
  }
};
template <hipsycl::sycl::bundle_state S> struct std::hash<hipsycl::sycl::device_image<S>> {
  std::size_t operator()(const hipsycl::sycl::device_image<S> &) const { return 0; }
};

#endif
