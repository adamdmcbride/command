// SPDX-License-Identifier: BSD-2-Clause
#include "haswell/shader.hpp"
#include <algorithm>
#include <cstddef>
#include <utility>
#include <vector>
#define SPV_ENABLE_UTILITY_CODE
#include <spirv/unified1/spirv.hpp>
#include <spirv-tools/libspirv.hpp>
#include <spirv-tools/optimizer.hpp>

namespace haswell {
namespace {
using Id = std::uint32_t;
using Inst = const Id *;
constexpr auto target = SPV_ENV_VULKAN_1_2;
spv::Op opcode(Inst p) { return p ? static_cast<spv::Op>(p[0] & 0xffff) : spv::OpNop; }
unsigned size(Inst p) { return p[0] >> 16; }

bool valid(const Words &w) {
    // The index below uses native-endian words and the module ID bound.
    return w.size() >= 5 && w.size() <= 262144 && w[0] == spv::MagicNumber &&
           w[3] > 0 && w[3] <= 65536 && spvtools::SpirvTools(target).Validate(w);
}

struct Index {
    std::vector<Inst> def;
    std::vector<bool> decorated;
    explicit Index(const Words &w) : def(w[3]), decorated(w[3]) {
        for (size_t i = 5; i < w.size(); i += size(&w[i])) {
            auto p = &w[i];
            bool id, typed;
            spv::HasResultAndType(opcode(p), &id, &typed);
            if (id) def[typed ? p[2] : p[1]] = p;
            if (opcode(p) == spv::OpDecorate || opcode(p) == spv::OpDecorateId)
                decorated[p[1]] = true;
        }
    }
    bool uint_type(Id id, unsigned bits) const {
        auto p = def[id];
        return opcode(p) == spv::OpTypeInt && p[2] == bits && p[3] == 0;
    }
    bool literal(Id id, Id type, Id &value) const {
        auto p = def[id];
        if (opcode(p) != spv::OpConstant || size(p) != 4 || p[1] != type) return false;
        value = p[3];
        return true;
    }
    // (as_u16(half) & 0x7fff) == 0x7c00 tests exactly +/- infinity.
    // Recover the predicate while the input is still a half, before widening.
    Id half_input(Inst eq) const {
        if (opcode(eq) != spv::OpIEqual || decorated[eq[2]]) return 0;
        for (int side : {3, 4}) {
            auto mask = def[eq[side]];
            Id value;
            if (opcode(mask) != spv::OpBitwiseAnd || !uint_type(mask[1], 16) ||
                !literal(eq[7-side], mask[1], value) || value != 0x7c00) continue;
            for (int input : {3, 4}) {
                auto cast = def[mask[input]];
                if (opcode(cast) != spv::OpBitcast || cast[1] != mask[1] ||
                    !literal(mask[7-input], mask[1], value) || value != 0x7fff) continue;
                auto from = def[cast[3]];
                if (!from) continue;
                auto type = def[from[1]];
                if (opcode(type) == spv::OpTypeFloat && type[2] == 16) return cast[3];
            }
        }
        return 0;
    }
};

// Only the structured back-edge of a proven induction variable can be
// removed from this graph. Any remaining cycle defeats the proof.
struct Block {
    Inst merge = nullptr;
    Inst end = nullptr;
    std::vector<Id> in, out;
    unsigned degree = 0;
};
bool edge(const Block &b, Id dst) {
    return b.out.size() == 1 && b.out.front() == dst;
}

unsigned trip_count(const Index &ix, const std::vector<Block> &blocks, Id header) {
    const auto &h = blocks[header];
    const Id exit = h.merge[1], cont = h.merge[2];
    const auto &c = blocks[cont];
    if (size(h.merge) != 4 || h.merge[3] != spv::LoopControlMaskNone ||
        h.in.size() != 2 || c.in.size() != 1 || !edge(c,header)) return 0;
    auto br = blocks[c.in[0]].end;
    if (opcode(br) != spv::OpBranchConditional || br[2] != exit || br[3] != cont) return 0;
    auto eq = ix.def[br[1]];
    if (opcode(eq) != spv::OpIEqual) return 0;
    auto inc = ix.def[eq[3]];
    if (opcode(inc) != spv::OpIAdd || !ix.uint_type(inc[1],32)) return 0;
    auto phi = ix.def[inc[3]];
    if (opcode(phi) != spv::OpPhi || size(phi) != 7 || phi[1] != inc[1]) return 0;
    if (ix.decorated[inc[2]] || ix.decorated[phi[2]] || ix.decorated[eq[2]]) return 0;
    // Phi must be defined in this loop's header, with exactly one initial
    // value and the increment fed back via the unconditional continue block.
    if (phi < ix.def[header] || phi >= h.merge) return 0;
    unsigned back = phi[4] == cont ? 3 : 5;
    unsigned init = 8 - back;
    if (phi[back+1] != cont || phi[back] != inc[2] || phi[init+1] == cont) return 0;
    Id initial, limit, delta;
    if (!ix.literal(phi[init],inc[1],initial) || !ix.literal(eq[4],inc[1],limit) ||
        !ix.literal(inc[4],inc[1],delta) || delta != 1) return 0;
    // SPIR-V unsigned addition wraps, so UINT_MAX, 0, 1 reaches 2 in 3
    // steps. A zero distance would take 2^32 steps, so it fails.
    const Id n = limit - initial;
    return n <= 8 ? n : 0;
}
}

Fold fold_half_infinity(Words &module) {
    if (!valid(module)) return Fold::invalid;
    Index ix(module);
    Words out(module.begin(), module.begin()+5);
    bool changed = false;
    for (size_t i=5; i<module.size(); i+=size(&module[i])) {
        auto p = &module[i];
        if (opcode(p) == spv::OpGroupDecorate || opcode(p) == spv::OpGroupMemberDecorate)
            return Fold::unchanged;
        if (Id id = ix.half_input(p)) {
            out.insert(out.end(),{(4u<<16)|spv::OpIsInf,p[1],p[2],id});
            changed = true;
        } else out.insert(out.end(),p,p+size(p));
    }
    if (!changed) return Fold::unchanged;
    spvtools::Optimizer opt(target);
    opt.RegisterPass(spvtools::CreateAggressiveDCEPass());
    opt.RegisterPass(spvtools::CreateTrimCapabilitiesPass());
    Words clean;
    if (!opt.Run(out.data(),out.size(),&clean) || !valid(clean)) return Fold::invalid;
    module.swap(clean);
    return Fold::changed;
}

LoopProof prove_counted_loops(const Words &module) {
    if (!valid(module)) return {};
    Index ix(module);
    std::vector<Block> blocks(module[3]);
    std::vector<Id> labels;
    Id label=0;
    unsigned entries=0, functions=0, loops=0;
    for (size_t i=5; i<module.size(); i+=size(&module[i])) {
        auto p=&module[i];
        auto connect=[&](Id next) {
            blocks[label].out.push_back(next);
            blocks[next].in.push_back(label);
        };
        switch (opcode(p)) {
        case spv::OpEntryPoint:
            if (++entries!=1 || p[1]!=spv::ExecutionModelFragment) return {};
            break;
        case spv::OpFunction: if (++functions!=1) return {}; break;
        case spv::OpLabel: label=p[1]; labels.push_back(label); break;
        case spv::OpLoopMerge:
            if (++loops>2) return {};
            blocks[label].merge=p;
            break;
        case spv::OpBranch: blocks[label].end=p; connect(p[1]); break;
        case spv::OpBranchConditional:
            blocks[label].end=p; connect(p[2]); connect(p[3]); break;
        case spv::OpSwitch: case spv::OpFunctionCall: case spv::OpGroupDecorate:
        case spv::OpGroupMemberDecorate: return {};
        default: break;
        }
    }
    if (!loops || entries!=1 || functions!=1) return {};
    unsigned bound=1;
    for (Id id:labels) {
        auto &b=blocks[id];
        if (!b.merge) continue;
        unsigned n=trip_count(ix,blocks,id);
        if (!n) return {};
        bound*=n;
        blocks[b.merge[2]].out.clear();
    }
    for (Id id:labels) for (Id next:blocks[id].out) ++blocks[next].degree;
    std::vector<Id> work;
    for (Id id:labels) if (!blocks[id].degree) work.push_back(id);
    for (size_t i=0;i<work.size();++i)
        for (Id next:blocks[work[i]].out) if (!--blocks[next].degree) work.push_back(next);
    if (work.size()!=labels.size()) return {};
    return {loops,bound};
}

ComputeSets compute_sets(const Words &w) {
    if (!valid(w)) return ComputeSets::full;
    std::vector<bool> zero(w[3]);
    bool compute=false,logical=false,resource=false;
    for (size_t i=5; i<w.size(); i+=size(&w[i])) {
        Inst p=&w[i];
        switch (opcode(p)) {
        case spv::OpMemoryModel:
            logical=p[1]==spv::AddressingModelLogical && p[2]==spv::MemoryModelGLSL450;
            break;
        case spv::OpEntryPoint:
            if (p[1]!=spv::ExecutionModelGLCompute) return ComputeSets::full;
            compute=true;
            break;
        case spv::OpDecorationGroup:
        case spv::OpDecorateId:
            return ComputeSets::full;
        case spv::OpDecorate:
            if (p[2]==spv::DecorationDescriptorSet) {
                if (size(p)!=4 || p[3] || p[1]>=zero.size()) return ComputeSets::full;
                zero[p[1]]=true;
            }
            break;
        case spv::OpVariable:
            switch (p[3]) {
            case spv::StorageClassUniformConstant:
            case spv::StorageClassUniform:
            case spv::StorageClassStorageBuffer:
                if (p[2]>=zero.size() || !zero[p[2]]) return ComputeSets::full;
                resource=true;
                break;
            case spv::StorageClassPushConstant:
            case spv::StorageClassInput:
            case spv::StorageClassWorkgroup:
            case spv::StorageClassPrivate:
            case spv::StorageClassFunction:
                break;
            default: return ComputeSets::full;
            }
            break;
        default: break;
        }
    }
    if (!logical || !compute) return ComputeSets::full;
    return resource ? ComputeSets::first : ComputeSets::none;
}

Fold fold_buffer_indices(Words &w, std::uint64_t max_range) {
    if (!valid(w)) return Fold::invalid;
    if (!max_range || max_range > 0x7fffffff) return Fold::unchanged;
    const Index ix(w);
    std::vector<Id> source(w[3]);
    bool logical = false, compute = false, capability = false;
    Id wide = 0;
    for (size_t i=5; i<w.size(); i+=size(&w[i])) {
        Inst p=&w[i];
        switch (opcode(p)) {
        case spv::OpMemoryModel:
            logical = p[1]==spv::AddressingModelLogical && p[2]==spv::MemoryModelGLSL450;
            break;
        case spv::OpEntryPoint:
            if (p[1]!=spv::ExecutionModelGLCompute) return Fold::unchanged;
            compute = true;
            break;
        case spv::OpCapability:
            if (p[1]==spv::CapabilityInt64) capability=true;
            break;
        case spv::OpTypeInt:
            if (p[2]==64) {
                if (p[3] || wide) return Fold::unchanged;
                wide=p[1];
            }
            break;
        case spv::OpUConvert:
            if (wide && p[1]==wide && !ix.decorated[p[2]]) {
                auto input=ix.def[p[3]];
                if (input && ix.uint_type(input[1],32)) source[p[2]]=p[3];
            }
            break;
        default: break;
        }
    }
    if (!logical || !compute || !wide || !capability) return Fold::unchanged;
    Words out(w.begin(),w.begin()+5);
    unsigned replacements=0;
    for (size_t i=5; i<w.size(); i+=size(&w[i])) {
        Inst p=&w[i];
        const auto op=opcode(p);
        if ((op==spv::OpCapability && p[1]==spv::CapabilityInt64) ||
            (op==spv::OpTypeInt && p[1]==wide) ||
            (op==spv::OpUConvert && source[p[2]])) continue;
        out.insert(out.end(),p,p+size(p));
        if (op!=spv::OpInBoundsAccessChain || size(p)!=6 || !source[p[5]]) continue;
        auto base=ix.def[p[3]];
        if (opcode(base)!=spv::OpVariable || base[3]!=spv::StorageClassStorageBuffer) continue;
        auto ptr=ix.def[base[1]];
        if (opcode(ptr)!=spv::OpTypePointer) continue;
        auto block=ix.def[ptr[3]];
        if (opcode(block)!=spv::OpTypeStruct || size(block)!=3 ||
            opcode(ix.def[block[2]])!=spv::OpTypeRuntimeArray) continue;
        // A valid element in a sub-2 GiB descriptor cannot set bit 31.
        // Restore the original uint32 index, never a device pointer.
        out.back()=source[p[5]];
        ++replacements;
    }
    // Any other use of a removed ID (including arithmetic) rejects the rewrite.
    if (!replacements || !valid(out)) return Fold::unchanged;
    w.swap(out);
    return Fold::changed;
}
}
