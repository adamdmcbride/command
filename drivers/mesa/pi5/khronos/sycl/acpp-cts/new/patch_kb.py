# Applies the kernel_bundle hooks to AdaptiveCpp (run from the AdaptiveCpp source root).
import sys
def edit(p, pairs):
    s = open(p).read()
    for old, new in pairs:
        if new in s: continue
        assert old in s, (p, old[:70])
        s = s.replace(old, new, 1)
    open(p, "w").write(s)
H = "include/hipSYCL/sycl/handler.hpp"
edit(H, [
 ('#include "spec_constants.hpp"\n', '#include "spec_constants.hpp"\n#include "kernel_bundle.hpp"\n'),
 ("""    _spec_values.template set<SpecName>(value);
  }""",
  """    if (_kb)
      throw exception{make_error_code(errc::invalid),
                      "set_specialization_constant after use_kernel_bundle"};
    _spec_values.template set<SpecName>(value);
    _spec_set = true;
  }
  template <bundle_state State> void use_kernel_bundle(const kernel_bundle<State> &b) {
    static_assert(State == bundle_state::executable, "use_kernel_bundle takes an executable bundle");
    if (_spec_set)
      throw exception{make_error_code(errc::invalid),
                      "use_kernel_bundle after set_specialization_constant"};
    if (b.get_context() != _ctx)
      throw exception{make_error_code(errc::invalid), "use_kernel_bundle: bundle has another context"};
    _kb = b.__data();
    _spec_values = detail::spec::value_set{};
    _spec_values.merge_from(_kb->spec_values);
  }"""),
 ("""  typename std::remove_reference_t<decltype(SpecName)>::value_type get_specialization_constant() {
    return _spec_values.template get<SpecName>();""",
  """  typename std::remove_reference_t<decltype(SpecName)>::value_type get_specialization_constant() {
    if (_kb)
      throw exception{make_error_code(errc::invalid),
                      "get_specialization_constant after use_kernel_bundle"};
    return _spec_values.template get<SpecName>();"""),
 ("  detail::spec::value_set _spec_values;\n",
  "  detail::spec::value_set _spec_values;\n  bool _spec_set = false;\n  std::shared_ptr<detail::kb::bundle_data> _kb;\n"),
])
# register kernels and check bundle membership at both submit_kernel overloads
s = open(H).read()
reg = """    using __kb_name_t = std::conditional_t<std::is_same_v<KernelName, __acpp_unnamed_kernel>,
                                           KernelFuncType, KernelName>;
    {
      kernel_id __kid{detail::kb::registrar<__kb_name_t>::index};
      if (_kb && !_kb->ids.empty() && !detail::kb::contains_id(_kb->ids, __kid))
        throw exception{make_error_code(errc::kernel_not_supported),
                        "kernel is not in the bundle passed to use_kernel_bundle"};
    }
"""
n = s.count("    auto f = detail::spec::wrap(user_f, detail::spec::intern(_spec_values));\n")
assert n == 2, n
if "__kb_name_t" not in s:
    s = s.replace("    auto f = detail::spec::wrap(user_f, detail::spec::intern(_spec_values));\n",
                  reg + "    auto f = detail::spec::wrap(user_f, detail::spec::intern(_spec_values));\n")
open(H, "w").write(s)
edit("include/hipSYCL/sycl/sycl.hpp", [('#include "kernel.hpp"\n', '#include "kernel.hpp"\n#include "kernel_bundle.hpp"\n')])
