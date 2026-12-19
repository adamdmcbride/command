// SYCL 2020 specialization constants smoke (C++): default value, set value, two value sets in a row (two
// cached binaries), struct type, single_task and nd_range forms, handler::get_specialization_constant.
#include <sycl/sycl.hpp>
#include <cstdio>

struct pair_t { int a; float b; };

constexpr sycl::specialization_id<int> k_int{7};
constexpr sycl::specialization_id<float> k_float{1.5f};
constexpr sycl::specialization_id<pair_t> k_pair{3, 0.25f};

int main() {
  sycl::queue q;
  std::printf("device: %s\n", q.get_device().get_info<sycl::info::device::name>().c_str());
  int fails = 0;
  int *out = sycl::malloc_shared<int>(8, q);
  float *outf = sycl::malloc_shared<float>(8, q);
  if (!out || !outf) { out = sycl::malloc_device<int>(8, q); outf = sycl::malloc_device<float>(8, q); }
  int h[8]; float hf[8];
  auto check = [&](const char *what, int got, int want) {
    if (got != want) { ++fails; std::printf("FAIL %s: %d want %d\n", what, got, want); }
  };

  // default values
  q.submit([&](sycl::handler &cgh) {
    cgh.single_task([=](sycl::kernel_handler kh) {
      out[0] = kh.get_specialization_constant<k_int>();
      outf[0] = kh.get_specialization_constant<k_float>();
      pair_t p = kh.get_specialization_constant<k_pair>();
      out[1] = p.a; outf[1] = p.b;
    });
  }).wait();
  q.memcpy(h, out, sizeof(h)).wait(); q.memcpy(hf, outf, sizeof(hf)).wait();
  check("default int", h[0], 7); check("default float*100", int(hf[0] * 100), 150);
  check("default pair.a", h[1], 3); check("default pair.b*100", int(hf[1] * 100), 25);

  // two value sets, parallel_for with item + kernel_handler
  for (int v : {11, 42}) {
    q.submit([&](sycl::handler &cgh) {
      cgh.set_specialization_constant<k_int>(v);
      cgh.set_specialization_constant<k_pair>(pair_t{v + 1, 0.5f});
      check("handler get", cgh.get_specialization_constant<k_int>(), v);
      cgh.parallel_for(sycl::range<1>{4}, [=](sycl::item<1> it, sycl::kernel_handler kh) {
        out[it.get_linear_id()] = kh.get_specialization_constant<k_int>() + int(it.get_linear_id());
        if (it.get_linear_id() == 0) out[4] = kh.get_specialization_constant<k_pair>().a;
      });
    }).wait();
    q.memcpy(h, out, sizeof(h)).wait();
    check("set int [0]", h[0], v); check("set int [3]", h[3], v + 3); check("set pair.a", h[4], v + 1);
  }

  // nd_range form
  q.submit([&](sycl::handler &cgh) {
    cgh.set_specialization_constant<k_int>(-5);
    cgh.parallel_for(sycl::nd_range<1>{{4}, {2}}, [=](sycl::nd_item<1> it, sycl::kernel_handler kh) {
      out[it.get_global_linear_id()] = kh.get_specialization_constant<k_int>();
    });
  }).wait();
  q.memcpy(h, out, sizeof(h)).wait();
  check("nd_range", h[2], -5);

  std::printf("spec_check fails=%d\n", fails);
  return fails != 0;
}
