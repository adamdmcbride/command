# Applies the spec-constant hooks to AdaptiveCpp's handler.hpp (run from the AdaptiveCpp source root).
import sys
p = "include/hipSYCL/sycl/handler.hpp"; s = open(p).read()
if "spec_constants.hpp" in s: sys.exit(0)
s = s.replace('#include "detail/util.hpp"\n', '#include "detail/util.hpp"\n#include "spec_constants.hpp"\n', 1)
pub = """public:
  ~handler()
  {
  }

  // SYCL 2020 specialization constants (Command OS harness patch)
  template <auto &SpecName>
  void set_specialization_constant(
      typename std::remove_reference_t<decltype(SpecName)>::value_type value) {
    _spec_values.template set<SpecName>(value);
  }
  template <auto &SpecName>
  typename std::remove_reference_t<decltype(SpecName)>::value_type get_specialization_constant() {
    return _spec_values.template get<SpecName>();
  }
  // AdaptiveCpp detail: values from use_kernel_bundle()
  void __acpp_merge_spec_constants(const detail::spec::value_set &vs) { _spec_values.merge_from(vs); }
"""
old_pub = "public:\n  ~handler()\n  {\n  }\n"
assert old_pub in s; s = s.replace(old_pub, pub, 1)
# both submit_kernel overloads: wrap the user functor
old1 = """                     sycl::range<Dim> local_range, KernelFuncType f,
                     Reductions... reductions) {
    static_assert(sizeof...(reductions) > 0,"""
new1 = """                     sycl::range<Dim> local_range, KernelFuncType user_f,
                     Reductions... reductions) {
    auto f = detail::spec::wrap(user_f, detail::spec::intern(_spec_values));
    static_assert(sizeof...(reductions) > 0,"""
assert old1 in s; s = s.replace(old1, new1, 1)
old2 = """                     sycl::range<Dim> local_range, KernelFuncType f) {

    std::size_t local_mem_size = _local_mem_allocator.get_allocation_size();"""
new2 = """                     sycl::range<Dim> local_range, KernelFuncType user_f) {
    auto f = detail::spec::wrap(user_f, detail::spec::intern(_spec_values));

    std::size_t local_mem_size = _local_mem_allocator.get_allocation_size();"""
assert old2 in s; s = s.replace(old2, new2, 1)
old3 = "  rt::requirements_list _requirements;\n  const rt::execution_hints& _execution_hints;"
assert old3 in s
s = s.replace(old3, "  rt::requirements_list _requirements;\n  detail::spec::value_set _spec_values;\n  const rt::execution_hints& _execution_hints;", 1)
open(p, "w").write(s)
