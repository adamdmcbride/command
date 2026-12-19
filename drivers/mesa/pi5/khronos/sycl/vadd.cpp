// SYCL 2020 smoke test for AdaptiveCpp on the Pi: vector add, a reduction and a local-memory kernel on the
// first GPU device; prints the device and PASS/FAIL per check.
#include <sycl/sycl.hpp>
#include <cstdio>
#include <vector>
int main() {
    sycl::queue q{sycl::gpu_selector_v};
    auto d = q.get_device();
    std::printf("device: %s | %s | %s\n", d.get_info<sycl::info::device::name>().c_str(),
                d.get_info<sycl::info::device::vendor>().c_str(), d.get_info<sycl::info::device::version>().c_str());
    const size_t n = 1 << 20; int fails = 0;
    std::vector<float> a(n), b(n), c(n);
    for (size_t i = 0; i < n; i++) { a[i] = float(i); b[i] = 2.0f * float(i); }
    {
        sycl::buffer<float> A(a.data(), n), B(b.data(), n), C(c.data(), n);
        q.submit([&](sycl::handler& h) {
            sycl::accessor x(A, h, sycl::read_only), y(B, h, sycl::read_only); sycl::accessor z(C, h, sycl::write_only);
            h.parallel_for(sycl::range<1>(n), [=](sycl::id<1> i) { z[i] = x[i] + y[i]; });
        });
    }
    size_t bad = 0; for (size_t i = 0; i < n; i++) bad += c[i] != 3.0f * float(i);
    std::printf("%s vadd (%zu bad) c[0..3]=%g %g %g %g\n", bad ? "FAIL" : "PASS", bad, c[0], c[1], c[2], c[3]); fails += bad != 0;
    int* dev = sycl::malloc_device<int>(n, q); int* sum = sycl::malloc_device<int>(1, q);
    q.fill(dev, 1, n).wait(); q.fill(sum, 0, 1).wait();
    q.parallel_for(sycl::range<1>(n), sycl::reduction(sum, sycl::plus<int>()), [=](sycl::id<1> i, auto& r) { r += dev[i]; }).wait();
    int hs = 0; q.memcpy(&hs, sum, sizeof(int)).wait();
    std::printf("%s reduction (%d, want %zu)\n", hs == int(n) ? "PASS" : "FAIL", hs, n); fails += hs != int(n);
    q.submit([&](sycl::handler& h) {
        sycl::local_accessor<int, 1> lm(256, h);
        h.parallel_for(sycl::nd_range<1>(n, 256), [=](sycl::nd_item<1> it) {
            lm[it.get_local_id(0)] = int(it.get_local_id(0));
            sycl::group_barrier(it.get_group());
            dev[it.get_global_id(0)] = lm[255 - it.get_local_id(0)];
        });
    }).wait();
    std::vector<int> hv(n); q.memcpy(hv.data(), dev, n * sizeof(int)).wait();
    bad = 0; for (size_t i = 0; i < n; i++) bad += hv[i] != int(255 - i % 256);
    std::printf("%s local-memory barrier (%zu bad)\n", bad ? "FAIL" : "PASS", bad); fails += bad != 0;
    sycl::free(dev, q); sycl::free(sum, q);
    return fails;
}
