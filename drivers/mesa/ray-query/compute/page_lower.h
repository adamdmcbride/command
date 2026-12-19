// SPDX-License-Identifier: MIT
// Included from lower.cpp to share its SPIR-V type interner and parser.
#include "page_layout.h"

W pageDescriptors(const U *words, size_t count) {
    auto code = parse(words, count);
    Link l{words[3], {}, {}, {}};
    Map ptr, storage, arrays, set, binding, types, constants, scalar, vector;
    std::map<U, W> imageTypes;
    std::set<U> caps, blocks, push0, pushPtr, pushIndex;
    for (auto &v : code) {
        U o = op(v);
        if (o == SpvOpCapability)
            caps.insert(v[1]);
        if (o == SpvOpDecorate) {
            if (v[2] == SpvDecorationBlock)
                blocks.insert(v[1]);

            if (v[2] == SpvDecorationDescriptorSet)
                set[v[1]] = v[3];
            if (v[2] == SpvDecorationBinding)
                binding[v[1]] = v[3];
        }
        if (o == SpvOpMemberDecorate && v.size() == 5 && v[2] == 0 && v[3] == SpvDecorationOffset &&
            v[4] == 0)
            push0.insert(v[1]);
        if (uniqueType(o) || o == SpvOpTypeImage || o == SpvOpTypeSampledImage)
            l.types[key(v)] = v[1];
        if (o == SpvOpTypePointer) {
            ptr[v[1]] = v[3];
            storage[v[1]] = v[2];
        }
        if (o == SpvOpTypeRuntimeArray)
            arrays[v[1]] = v[2];
        if (o == SpvOpTypeSampledImage)
            scalar[v[1]] = v[2];
        if (o == SpvOpTypeVector)
            vector[v[1]] = v[2];
        if (o == SpvOpTypeImage)
            imageTypes[v[1]] = v;
        if (o == SpvOpConstant && v.size() == 4)
            constants[v[2]] = v[3];
        if (o == SpvOpFunction)
            break;
        if (o == SpvOpVariable)
            types[v[2]] = v[1];
    }
    if (!caps.count(SpvCapabilityRuntimeDescriptorArray) && !caps.count(SpvCapabilityShaderNonUniform))
        return {};
    check(words[1] >= 0x10500, "page lowering requires SPIR-V 1.5");
    U u = l.u32(), uv = l.type(ins(SpvOpTypeVector, {0, u, 2})), zero = l.index(0);
    U flag = l.type(ins(SpvOpTypeBool, {0}));
    U table = 0;
    Code annotations, globals, body, header, decls;
    Map buffers, images, targets, tableFor, red, renamed, layered, loaded;
    std::map<U, std::pair<U, U>> tex;
    auto fresh = [&]() { return l.fresh(); };
    auto add = [&](U o, std::initializer_list<U> args) { body.push_back(ins(o, args)); };
    auto variable = [&](U id, U t, U source, U bind) {
        globals.push_back(ins(
            SpvOpVariable, {l.pointer(t, SpvStorageClassStorageBuffer), id, SpvStorageClassStorageBuffer}));
        if (source != id) {
            annotations.push_back(ins(SpvOpDecorate, {id, SpvDecorationDescriptorSet, set.at(source)}));
            annotations.push_back(ins(SpvOpDecorate, {id, SpvDecorationBinding, bind}));
        }
    };
    auto lookup = [&](U id, U index) {
        U chain = fresh(), r = fresh();
        add(SpvOpAccessChain, {l.pointer(uv, SpvStorageClassStorageBuffer), chain, id, zero, index});
        add(SpvOpLoad, {uv, r, chain});
        return r;
    };
    auto makeTable = [&](U id, U src, U bind) {
        if (!table) {
            U a = fresh();
            table = fresh();
            l.extra.push_back(ins(SpvOpTypeRuntimeArray, {a, uv}));
            l.extra.push_back(ins(SpvOpTypeStruct, {table, a}));
            annotations.push_back(ins(SpvOpDecorate, {a, SpvDecorationArrayStride, 8}));
            annotations.push_back(ins(SpvOpDecorate, {table, SpvDecorationBlock}));
            annotations.push_back(ins(SpvOpMemberDecorate, {table, 0, SpvDecorationOffset, 0}));
        }
        variable(id, table, src, bind);
    };
    for (auto [id, ty] : types) {
        if (!arrays.count(ptr[ty]))
            continue;
        U element = arrays.at(ptr[ty]);
        if (storage[ty] == SpvStorageClassStorageBuffer && blocks.count(element)) {
            buffers[id] = element;
            makeTable(id, id, binding.at(id));
            caps.insert(SpvCapabilityPhysicalStorageBufferAddresses);
        } else if (storage[ty] == SpvStorageClassUniformConstant && scalar.count(element)) {
            auto img = imageTypes.at(scalar.at(element));
            check(img[3] == SpvDim2D && img[4] == 0 && img[5] == 0 && img[6] == 0 && img[7] == 1,
                  "unsupported sampled array");
            img[5] = 1;
            U view = l.type(img), sampled = l.type(ins(SpvOpTypeSampledImage, {0, view}));
            U a = fresh();
            l.extra.push_back(ins(SpvOpTypeArray, {a, sampled, l.index(page_layout::slots)}));
            globals.push_back(ins(SpvOpVariable, {l.pointer(a, SpvStorageClassUniformConstant), id,
                                                  SpvStorageClassUniformConstant}));
            images[id] = sampled;
            layered[id] = view;
            U lut = tableFor[id] = fresh();
            makeTable(lut, id, binding.at(id) + page_layout::indexBase);
        } else if (storage[ty] == SpvStorageClassUniformConstant && imageTypes.count(element) &&
                   imageTypes.at(element)[7] == 2) {
            U a = fresh();
            l.extra.push_back(ins(SpvOpTypeArray, {a, element, l.index(1)}));
            globals.push_back(ins(SpvOpVariable, {l.pointer(a, SpvStorageClassUniformConstant), id,
                                                  SpvStorageClassUniformConstant}));
            targets[id] = element;
        } else
            throw std::runtime_error("unsupported runtime descriptor class");
    }
    std::set<U> physical;
    bool inBody = false, inDecl = false;
    U label = 0;
    for (auto v : code) {
        U o = op(v);
        if (o == SpvOpFunction)
            inBody = true;
        if (!inBody) {
            if (o == SpvOpCapability)
                continue;
            if (o == SpvOpMemoryModel && !buffers.empty())
                v[1] = SpvAddressingModelPhysicalStorageBuffer64;
            if (o == SpvOpDecorate && v[2] == SpvDecorationNonUniform)
                continue;
            if (o == SpvOpVariable && (buffers.count(v[2]) || images.count(v[2]) || targets.count(v[2])))
                continue;
            if (o >= SpvOpTypeVoid && o <= SpvOpTypeForwardPointer)
                inDecl = true;
            (inDecl ? decls : header).push_back(v);
            continue;
        }
        if (o == SpvOpLabel)
            label = v[1];
        if (o == SpvOpAccessChain || o == SpvOpInBoundsAccessChain) {
            U base = v[3];
            if (v.size() == 5 && types.count(base) &&
                storage[types.at(base)] == SpvStorageClassPushConstant && push0.count(ptr[types.at(base)]) &&
                constants.count(v[4]) && constants.at(v[4]) == 0)
                pushPtr.insert(v[2]);
            if (buffers.count(base)) {
                check(v.size() > 5, "missing buffer element path");
                U addr = lookup(base, v[4]), b = fresh();
                add(SpvOpBitcast,
                    {l.pointer(buffers.at(base), SpvStorageClassPhysicalStorageBuffer), b, addr});
                v[1] = l.pointer(ptr.at(v[1]), SpvStorageClassPhysicalStorageBuffer);
                v[3] = b;
                v.erase(v.begin() + 4);
                v[0] -= 65536;
                physical.insert(v[2]);
            } else if (targets.count(base)) {
                check(v.size() == 5, "unexpected storage image path");
                // A single push-selected image per dispatch. The layer
                // selects the corresponding descriptor before dispatch.
                check(pushIndex.count(v[4]), "storage array requires a first-word push index");
                v[4] = zero;
            } else if (images.count(base)) {
                check(v.size() == 5, "unexpected sampler path");
                tex[v[2]] = {base, v[4]};
                continue;
            }
        }
        if (o == SpvOpLoad && v[1] == u && pushPtr.count(v[3]))
            pushIndex.insert(v[2]);
        if (o == SpvOpLoad && scalar.count(v[1]) && binding.count(v[3]) && types.count(v[3])) {
            auto &img = imageTypes.at(scalar.at(v[1]));
            if (img[3] == SpvDim2D && img[4] == 0 && img[5] == 1 && img[6] == 0 && img[7] == 1)
                loaded[v[2]] = v[3];
        }
        if (o == SpvOpLoad && tex.count(v[3])) {
            tex[v[2]] = tex.at(v[3]);
            continue;
        }
        if (o == SpvOpImage && tex.count(v[3])) {
            tex[v[2]] = tex.at(v[3]);
            continue;
        }
        if (o == SpvOpLoad || o == SpvOpStore) {
            U slot = o == SpvOpLoad ? 3 : 1;
            if (physical.count(v[slot])) {
                check(v.size() == (slot == 3 ? 4 : 3), "memory operand on physical access");
                v.push_back(SpvMemoryAccessAlignedMask);
                v.push_back(4);
                v[0] += 2 * 65536;
            }
        }
        if ((o == SpvOpImageSampleExplicitLod || o == SpvOpImageQuerySizeLod) && tex.count(v[3])) {
            U result = v[2];
            auto [base, index] = tex.at(v[3]);
            U meta = lookup(tableFor.at(base), index), bank = fresh(), layer = fresh();
            add(SpvOpCompositeExtract, {u, bank, meta, 0});
            add(SpvOpCompositeExtract, {u, layer, meta, 1});
            U fl = l.type(ins(SpvOpTypeFloat, {0, 32}));
            bool size = o == SpvOpImageQuerySizeLod;
            U type = size ? l.type(ins(SpvOpTypeVector, {0, vector.at(v[1]), 3})) : v[1];
            if (!size) {
                U f = fresh(), xyz = fresh();
                add(SpvOpConvertUToF, {fl, f, layer});
                add(SpvOpCompositeConstruct, {l.type(ins(SpvOpTypeVector, {0, fl, 3})), xyz, v[4], f});
                v[4] = xyz;
            }
            // Only lanes sharing the first live page may execute the
            // texture operation. Hardware sees a uniform sampler index.
            caps.insert(SpvCapabilityGroupNonUniformBallot);
            caps.insert(SpvCapabilitySampledImageArrayDynamicIndexing);
            U loop = fresh(), next = fresh(), done = fresh(), active = fresh(), same = fresh(),
              perform = fresh();
            add(SpvOpBranch, {loop});
            add(SpvOpLabel, {loop});
            add(SpvOpGroupNonUniformBroadcastFirst, {u, active, l.index(SpvScopeSubgroup), bank});
            add(SpvOpIEqual, {flag, same, active, bank});
            add(SpvOpLoopMerge, {done, next, 0});
            add(SpvOpBranchConditional, {same, perform, next});
            add(SpvOpLabel, {perform});
            U p = fresh(), s = fresh();
            add(SpvOpAccessChain,
                {l.pointer(images.at(base), SpvStorageClassUniformConstant), p, base, active});
            add(SpvOpLoad, {images.at(base), s, p});
            v[3] = s;
            if (size) {
                U im = fresh();
                add(SpvOpImage, {layered.at(base), im, s});
                v[3] = im;
                U orig = v[1];
                v[1] = type;
                v[2] = fresh();
                body.push_back(v);
                add(SpvOpVectorShuffle, {orig, result, v[2], v[2], 0, 1});
            } else
                body.push_back(v);
            add(SpvOpBranch, {done});
            add(SpvOpLabel, {next});
            add(SpvOpBranch, {loop});
            add(SpvOpLabel, {done});
            renamed[label] = done;
            continue;
        }
        // Mip-zero linear reduction on single-channel, arrayed float textures.
        // Gather uses the same sampler addressing and border color.
        if (o == SpvOpImageSampleExplicitLod && loaded.count(v[3]) && v.size() == 7 &&
            v[5] == SpvImageOperandsLodMask && constants.count(v[6]) && constants.at(v[6]) == 0 &&
            vector.at(v[1]) == l.type(ins(SpvOpTypeFloat, {0, 32}))) {
            U base = loaded.at(v[3]), desc = set.at(base), k = binding.at(base), fl = vector.at(v[1]);
            if (!red.count(desc)) {
                U id = red[desc] = fresh();
                makeTable(id, base, page_layout::reductions);
                tableFor[base] = id;
            }
            U data = lookup(red.at(desc), l.index(k)), mode = fresh(), isMin = fresh(), reduce = fresh();
            add(SpvOpCompositeExtract, {u, mode, data, 0});
            add(SpvOpIEqual, {flag, isMin, mode, l.index(1)});
            add(SpvOpINotEqual, {flag, reduce, mode, zero});
            U id = v[2], samples = fresh();
            v[2] = fresh();
            body.push_back(v);
            add(SpvOpImageGather, {v[1], samples, v[3], v[4], zero});
            U value = 0;
            for (U i = 0; i < 4; i++) {
                U x = fresh();
                add(SpvOpCompositeExtract, {fl, x, samples, i});
                if (!i) {
                    value = x;
                    continue;
                }
                U less = fresh(), take = fresh(), next = fresh();
                add(SpvOpFOrdLessThan, {flag, less, x, value});
                add(SpvOpLogicalEqual, {flag, take, less, isMin});
                add(SpvOpSelect, {fl, next, take, x, value});
                value = next;
            }
            U raw = fresh(), chosen = fresh();
            add(SpvOpCompositeExtract, {fl, raw, v[2], 0});
            add(SpvOpSelect, {fl, chosen, reduce, value, raw});
            add(SpvOpCompositeInsert, {v[1], id, chosen, v[2], 0});
            continue;
        }
        body.push_back(v);
    }
    for (auto &v : body)
        if (op(v) == SpvOpPhi)
            for (size_t i = 4; i < v.size(); i += 2)
                if (renamed.count(v[i]))
                    v[i] = renamed.at(v[i]);
    caps.erase(SpvCapabilityShaderNonUniform);
    caps.erase(SpvCapabilitySampledImageArrayNonUniformIndexing);
    caps.erase(SpvCapabilityStorageBufferArrayNonUniformIndexing);
    caps.erase(SpvCapabilityRuntimeDescriptorArray);
    W out(words, words + 5);
    out[3] = l.next;
    for (U c : caps) {
        out.push_back(2 * 65536 + SpvOpCapability);
        out.push_back(c);
    }
    for (auto &v : header)
        if (op(v) == SpvOpEntryPoint) {
            for (auto [var, lut] : tableFor) {
                if (std::find(v.begin() + 3, v.end(), var) != v.end()) {
                    v.push_back(lut);
                    v[0] += 65536;
                }
            }
        }
    for (auto group : {&header, &annotations, &decls, &l.extra, &globals, &body})
        for (auto &v : *group)
            out.insert(out.end(), v.begin(), v.end());
    return out;
}
