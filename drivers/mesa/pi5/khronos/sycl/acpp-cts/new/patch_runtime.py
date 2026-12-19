# Applies the spec-constant runtime/JIT hooks to AdaptiveCpp (run from the AdaptiveCpp source root).
import sys
def edit(p, pairs):
    s = open(p).read()
    for old, new in pairs:
        if new in s: continue
        assert old in s, (p, old[:60])
        s = s.replace(old, new, 1)
    open(p, "w").write(s)

# 1. kernel_configuration: carry the interned config, hash it
edit("include/hipSYCL/runtime/kernel_configuration.hpp", [
 ('#include "hipSYCL/glue/llvm-sscp/fcall_specialization.hpp"\n',
  '#include "hipSYCL/glue/llvm-sscp/fcall_specialization.hpp"\n#include "hipSYCL/glue/llvm-sscp/spec_constants_config.hpp"\n'),
 ("  void set_function_call_specialization_config(\n",
  "  void set_spec_constant_config(const glue::sscp::spec_constant_config *c) { _spec_constants = c; }\n"
  "  const glue::sscp::spec_constant_config *spec_constant_config() const { return _spec_constants; }\n\n"
  "  void set_function_call_specialization_config(\n"),
 ("    for(const auto& entry : _known_alignments) {\n      uint64_t numeric_option_id = static_cast<uint64_t>(entry.first) | (1ull << 37);",
  "    if(_spec_constants) {\n      uint64_t numeric_option_id = 1ull << 38;\n      uint64_t config_id = _spec_constants->unique_hash;\n"
  "      add_entry_to_hash(result, &numeric_option_id, sizeof(numeric_option_id),\n                        &config_id, sizeof(config_id));\n    }\n\n"
  "    for(const auto& entry : _known_alignments) {\n      uint64_t numeric_option_id = static_cast<uint64_t>(entry.first) | (1ull << 37);"),
 ("  std::vector<std::pair<int, int>> _known_alignments;\n",
  "  std::vector<std::pair<int, int>> _known_alignments;\n  const glue::sscp::spec_constant_config *_spec_constants = nullptr;\n"),
])
# 2. hcf kernel info: new annotation
edit("include/hipSYCL/runtime/kernel_cache.hpp", [
 ("    fcall_specialized_config,\n    noalias\n", "    fcall_specialized_config,\n    noalias,\n    spec_constants\n"),
])
edit("src/runtime/kernel_cache.cpp", [
 ('          } else if(entry.first == "restrict") {',
  '          } else if(entry.first == "spec_constants") {\n            _known_annotations.back().push_back(annotation_type::spec_constants);\n'
  '          } else if(entry.first == "restrict") {'),
])
# 3. adaptivity engine: read the pointer at every adaptivity level
edit("src/runtime/adaptivity_engine.cpp", [
 ("        config.set_function_call_specialization_config(i, value);\n      }\n",
  "        config.set_function_call_specialization_config(i, value);\n      }\n"
  "      if (annotation == hcf_kernel_info::annotation_type::spec_constants &&\n"
  "          arg_size == sizeof(glue::sscp::spec_constants_kernel_property_t)) {\n"
  "        glue::sscp::spec_constants_kernel_property_t value;\n"
  "        std::memcpy(&value, _arg_mapper.get_mapped_args()[i], arg_size);\n"
  "        config.set_spec_constant_config(glue::sscp::get_spec_constant_config(value));\n      }\n"),
])
# 4. jit: always register the applicator (drops calls when no values, keeps defaults)
edit("include/hipSYCL/glue/llvm-sscp/jit.hpp", [
 ("  for(const auto& entry : config.function_call_specialization_config()) {\n",
  "  {\n    std::vector<std::pair<std::string, std::vector<unsigned char>>> spec_values;\n"
  "    if(auto* sc = config.spec_constant_config())\n      spec_values = sc->values;\n"
  "    translator->specializeSpecConstants(spec_values);\n  }\n"
  "  for(const auto& entry : config.function_call_specialization_config()) {\n"),
])
# 5. translator API + applicator
edit("include/hipSYCL/compiler/llvm-to-backend/LLVMToBackend.hpp", [
 ("  void specializeFunctionCalls(const std::string &FuncName,\n",
  "  // SYCL 2020 specialization constants: replace __acpp_spec_const_load(key, dst, size) calls.\n"
  "  void specializeSpecConstants(\n      const std::vector<std::pair<std::string, std::vector<unsigned char>>> &Values);\n"
  "  void specializeFunctionCalls(const std::string &FuncName,\n"),
])
edit("src/compiler/llvm-to-backend/LLVMToBackend.cpp", [
 ("#include <llvm/Transforms/IPO/AlwaysInliner.h>\n",
  "#include <llvm/Transforms/IPO/AlwaysInliner.h>\n#include <llvm/Analysis/ValueTracking.h>\n#include <llvm/IR/IRBuilder.h>\n"),
 ("void LLVMToBackendTranslator::specializeFunctionCalls(\n",
  open("../../sycl/acpp-cts/spec_applicator.cpp.inc").read() + "\nvoid LLVMToBackendTranslator::specializeFunctionCalls(\n"),
])
