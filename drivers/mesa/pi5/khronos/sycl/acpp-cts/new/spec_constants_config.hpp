/*
 * Command OS Khronos lane (SYCL-CTS harness patch for AdaptiveCpp): SYCL 2020 specialization constants on the
 * SSCP JIT. The values travel to the JIT like fcall_specialized_config: a kernel parameter annotated
 * "spec_constants" holds a pointer to an interned spec_constant_config; the adaptivity engine adds it to the
 * kernel configuration (hash -> per-value cached binaries) and the JIT replaces every
 * __acpp_spec_const_load(key, dst, size) call with the value bytes (or drops it, keeping the default).
 * BSD-2-Clause, like AdaptiveCpp.
 */
#ifndef ACPP_GLUE_SSCP_SPEC_CONSTANTS_CONFIG_HPP
#define ACPP_GLUE_SSCP_SPEC_CONSTANTS_CONFIG_HPP

#include <cstddef>
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

namespace hipsycl::glue::sscp {

template <class T>
struct __acpp_sscp_emit_param_type_annotation_spec_constants {
  T value;
};

struct spec_constant_config {
  std::uint64_t unique_hash = 0;
  // key: the specialization_id's compile-time key string (identical in host and device code, SSCP is one pass)
  std::vector<std::pair<std::string, std::vector<unsigned char>>> values;
};

// Held as an integer, like hide_fcall_specialization_pointer, so adaptivity's pointer analyses skip it.
using spec_constants_kernel_property_t =
    __acpp_sscp_emit_param_type_annotation_spec_constants<std::intptr_t>;

inline const spec_constant_config *
get_spec_constant_config(spec_constants_kernel_property_t p) {
  return reinterpret_cast<const spec_constant_config *>(p.value);
}

} // namespace hipsycl::glue::sscp

#endif
