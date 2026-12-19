// Khronos lane check for the kernel_bundle facade: ids, bundle states, build/compile/link/join,
// spec constants through a bundle, use_kernel_bundle and its error cases.
#include <sycl/sycl.hpp>
#include <cstdio>
static int fails = 0;
#define CHECK(c) do { if (!(c)) { std::printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c); ++fails; } } while (0)
class KA; class KB; class KUnused;
constexpr sycl::specialization_id<int> sid{7};
int main() {
  sycl::queue q;
  auto ctx = q.get_context(); auto dev = q.get_device();
  auto ida = sycl::get_kernel_id<KA>(), idb = sycl::get_kernel_id<KB>();
  CHECK(ida != idb); CHECK(ida == sycl::get_kernel_id<KA>());
  CHECK(sycl::get_kernel_ids().size() >= 2);
  auto in = sycl::get_kernel_bundle<sycl::bundle_state::input>(ctx, {dev}, {ida});
  CHECK(in.has_kernel(ida)); CHECK(!in.has_kernel(idb)); CHECK(!in.empty());
  CHECK(in.get_devices().size() == 1); CHECK(in.get_context() == ctx);
  CHECK(std::distance(in.begin(), in.end()) == 1);
  in.set_specialization_constant<sid>(42);
  CHECK(in.get_specialization_constant<sid>() == 42);
  CHECK(in.contains_specialization_constants());
  auto ex = sycl::build(in);
  CHECK(ex.get_specialization_constant<sid>() == 42);
  auto obj = sycl::compile(sycl::get_kernel_bundle<sycl::bundle_state::input>(ctx, {dev}, {idb}));
  auto ex2 = sycl::link(obj);
  CHECK(ex2.has_kernel<KB>());
  auto j = sycl::join(std::vector{ex, ex2});
  CHECK(j.has_kernel(ida) && j.has_kernel(idb));
  CHECK(sycl::has_kernel_bundle<sycl::bundle_state::executable>(ctx));
  CHECK(sycl::is_compatible<KA>(dev));
  int out = 0;
  {
    sycl::buffer<int> b{&out, 1};
    q.submit([&](sycl::handler &h) {
      h.use_kernel_bundle(ex);
      sycl::accessor a{b, h, sycl::write_only};
      h.single_task<KA>([=](sycl::kernel_handler kh) { a[0] = kh.get_specialization_constant<sid>(); });
    });
  }
  CHECK(out == 42);
  {
    sycl::buffer<int> b{&out, 1};
    q.submit([&](sycl::handler &h) {
      h.use_kernel_bundle(ex2);  // no spec values: default
      sycl::accessor a{b, h, sycl::write_only};
      h.single_task<KB>([=](sycl::kernel_handler kh) { a[0] = kh.get_specialization_constant<sid>(); });
    });
  }
  CHECK(out == 7);
  bool threw = false;
  try {
    q.submit([&](sycl::handler &h) { h.use_kernel_bundle(ex2); h.single_task<KUnused>([=] {}); });
  } catch (const sycl::exception &e) { threw = e.code() == sycl::errc::kernel_not_supported; }
  CHECK(threw);
  threw = false;
  try {
    q.submit([&](sycl::handler &h) { h.use_kernel_bundle(ex); h.set_specialization_constant<sid>(1); h.single_task<KA>([=] {}); });
  } catch (const sycl::exception &e) { threw = e.code() == sycl::errc::invalid; }
  CHECK(threw);
  q.wait();
  std::printf("kb_check fails=%d\n", fails);
  return fails != 0;
}
