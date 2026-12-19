// Command OS offline VideoCore VII experiments. Link the archived Mesa objects.
#include <array>
#include <bit>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <string_view>
#include "util/blend.h"
#include "common/v3d_debug.h"
#include "common/v3d_device_info.h"
#include "common/v3d_limits.h"
#include "compiler/nir/nir.h"
#include "util/half_float.h"
extern "C" {
#include "compiler/v3d_compiler.h"
}
#define V3D_VERSION 71
#include "common/v3d_performance_counters.h"

#define CHECK(x)                                                                                   \
    do {                                                                                           \
        if (!(x)) {                                                                                \
            std::fprintf(stderr, "FAIL line %d: %s\n", __LINE__, #x);                              \
            std::exit(1);                                                                          \
        }                                                                                          \
    } while (0)

enum class Build { stock, guard, signed_extract };

// Keep the input word separate from the 0..31 runtime shift uniforms.
static constexpr unsigned word_slot = 40;

struct Block {
    v3d_device_info dev{};
    nir_shader shader{};
    qblock block{};
    struct v3d_compile *c = rzalloc(nullptr, struct v3d_compile);

    Block(unsigned ver, mesa_shader_stage stage) {
        dev.ver = ver;
        dev.has_accumulators = ver == 42;
        c->devinfo = &dev;
        shader.info.stage = stage;
        c->s = &shader;
        list_inithead(&c->blocks);
        list_inithead(&block.instructions);
        vir_set_emit_block(c, &block);
    }
    ~Block() {
        c->cursor.link = nullptr;
        vir_for_each_inst_safe(inst, (&block)) { vir_remove_instruction(c, inst); }
        ralloc_free(c);
    }
    unsigned size() {
        unsigned n = 0;
        vir_for_each_inst(inst, (&block)) { ++n; }
        return n;
    }
};

static auto unpack(qinst *inst, int i) {
    auto &alu = inst->qpu.alu;
    if (vir_is_add(inst))
        return (i ? alu.add.b : alu.add.a).unpack;
    return (i ? alu.mul.b : alu.mul.a).unpack;
}

// Interpret just the producer slice used by this fixture. Other instructions
// must fail the check instead of being silently treated as a shift.
static uint32_t value(struct v3d_compile *c, qreg src, uint32_t x, unsigned runtime,
                      int depth = 0) {
    CHECK(depth <= 2);
    if (src.file == QFILE_SMALL_IMM)
        return src.index;
    CHECK(src.file == QFILE_TEMP && c->defs[src.index]);
    auto *def = c->defs[src.index];
    if (def->qpu.sig.ldunif) {
        auto u = def->uniform;
        CHECK(u >= 0 && unsigned(u) < c->num_uniforms);
        const auto data = c->uniform_data[u];
        switch (c->uniform_contents[u]) {
        case QUNIFORM_CONSTANT:
            return data;
        case QUNIFORM_UNIFORM:
            CHECK(data == word_slot || data < 32);
            return data == word_slot ? x : runtime;
        case QUNIFORM_INLINE_UBO_0:
            return runtime;
        default:
            CHECK(false);
        }
    }
    auto op = def->qpu.alu.add.op;
    CHECK(op == V3D_QPU_A_SHR || op == V3D_QPU_A_ASR);
    auto word = value(c, def->src[0], x, runtime, depth + 1);
    auto shift = value(c, def->src[1], x, runtime, depth + 1);
    CHECK(shift < 32);
    return op == V3D_QPU_A_ASR ? uint32_t(std::bit_cast<int32_t>(word) >> shift) : word >> shift;
}

// Check actual VIR after the complete fixed-point optimizer, including DCE.
// Return the number of surviving VIR instructions in the block.
static unsigned exercise(Build build, unsigned ver, mesa_shader_stage stage, bool arithmetic,
                         quniform_contents kind, unsigned data, int form, unsigned &wrong,
                         unsigned &folds) {
    Block b(ver, stage);
    auto c = b.c;
    auto x = vir_uniform(c, QUNIFORM_UNIFORM, word_slot);
    auto amt = vir_uniform(c, kind, data);
    auto shift = arithmetic ? vir_ASR(c, x, amt) : vir_SHR(c, x, amt);
    const int i = form % 2;
    auto dst = vir_reg(QFILE_REG, 8);
    auto a = i ? x : shift, other = i ? shift : x;
    auto out = form == 4  ? vir_FMOV_dest(c, dst, shift)
               : form < 2 ? vir_FADD_dest(c, dst, a, other)
                          : vir_FMUL_dest(c, dst, a, other);
    vir_set_unpack(out, i, V3D_QPU_UNPACK_L);
    vir_optimize(c);
    auto n = b.size();
    vir_optimize(c);
    CHECK(n == b.size());
    const bool high = unpack(out, i) == V3D_QPU_UNPACK_H;
    const bool literal = kind == QUNIFORM_CONSTANT;
    const bool expected = data == 16 && (literal || build == Build::stock) &&
                          (!arithmetic || (build == Build::signed_extract && ver == 71));
    CHECK(high == expected);
    CHECK(high || unpack(out, i) == V3D_QPU_UNPACK_L);
    CHECK(out->src[i].file == QFILE_TEMP);
    CHECK(out->src[i].index == (high ? x : shift).index);
    CHECK((c->defs[shift.index] == nullptr) == high);
    if (form != 4) {
        CHECK(out->src[1 - i].index == x.index);
        CHECK(unpack(out, 1 - i) == V3D_QPU_UNPACK_NONE);
    }
    if (!high) {
        auto *s = c->defs[shift.index];
        CHECK(s->qpu.alu.add.op == (arithmetic ? V3D_QPU_A_ASR : V3D_QPU_A_SHR));
        CHECK(s->src[0].file == QFILE_TEMP && s->src[0].index == x.index);
        if (s->src[1].file == QFILE_SMALL_IMM) {
            CHECK(literal && s->src[1].index == data);
        } else {
            CHECK(s->src[1].file == QFILE_TEMP && s->src[1].index == amt.index);
        }
    } else {
        ++folds;
        CHECK(n == 2);
    }
    // Compare the selected half before any floating-point operation.
    const uint32_t word = arithmetic ? 0xc0003c00 : 0x40003c00;
    for (unsigned k = literal ? data : 0; k < (literal ? data + 1 : 32); ++k) {
        const auto reference =
            uint16_t(arithmetic ? uint32_t(std::bit_cast<int32_t>(word) >> k) : word >> k);
        const auto actual = uint16_t(value(c, out->src[i], word, k) >> (high ? 16 : 0));
        if (reference != actual) {
            if (!wrong)
                std::printf("first mismatch v%u form=%d kind=%d data=%u runtime=%u x=%08x "
                            "expected=%g got=%g\n",
                            ver, form, int(kind), data, k, word, _mesa_half_to_float(reference),
                            _mesa_half_to_float(actual));
            ++wrong;
        }
    }
    return n;
}

static void edge_cases(Build build) {
    // Guard-only malformed/ambiguous inputs go through just the affected pass.
    for (int test = 0; test < 8; ++test) {
        Block b(71, MESA_SHADER_COMPUTE);
        auto c = b.c;
        auto x = vir_uniform(c, QUNIFORM_UNIFORM, 0);
        auto amt = vir_uniform_ui(c, 16);
        auto v = vir_SHR(c, x, amt);
        auto *s = c->defs[v.index];
        auto *out = vir_FMOV_dest(c, vir_reg(QFILE_REG, 8), v);
        vir_set_unpack(out, 0, V3D_QPU_UNPACK_L);
        switch (test) {
        case 0:
            c->defs[amt.index] = nullptr;
            break;
        case 1:
            c->defs[x.index] = nullptr;
            break;
        case 2:
            s->src[0] = vir_reg(QFILE_REG, 2);
            break;
        case 3:
            s->src[0] = vir_reg(QFILE_SMALL_IMM, 1);
            s->qpu.sig.small_imm_a = true;
            break;
        case 4:
            s->qpu.flags.ac = V3D_QPU_COND_IFA;
            break;
        case 5:
            s->qpu.alu.add.a.unpack = V3D_QPU_UNPACK_L;
            break;
        case 6:
            s->qpu.alu.add.output_pack = V3D_QPU_PACK_H;
            break;
        case 7:
            s->qpu.alu.add.b.unpack = V3D_QPU_UNPACK_H;
            break;
        }
        CHECK(!vir_opt_alu(c));
        CHECK(out->src[0].index == v.index && unpack(out, 0) == V3D_QPU_UNPACK_L);
    }
    Block b(71, MESA_SHADER_COMPUTE);
    auto c = b.c;
    auto x = vir_uniform(c, QUNIFORM_UNIFORM, word_slot);
    auto v = vir_ASR(c, x, vir_uniform_ui(c, 16));
    auto *out = vir_FMOV_dest(c, vir_reg(QFILE_REG, 8), v);
    vir_set_unpack(out, 0, V3D_QPU_UNPACK_L);
    auto *live = vir_MOV_dest(c, vir_reg(QFILE_REG, 9), v);
    vir_optimize(c);
    CHECK(c->defs[v.index] && live->src[0].index == v.index);
    CHECK((unpack(out, 0) == V3D_QPU_UNPACK_H) == (build == Build::signed_extract));
    // Both sign bits, all half encodings (including NaNs), four low halves.
    for (uint32_t hi = 0; hi <= 65535; ++hi)
        for (uint32_t lo : {0u, 1u, 0x8000u, 0xffffu}) {
            const auto word = (hi << 16) | lo;
            const auto actual = value(c, out->src[0], word, 0);
            CHECK(uint16_t(actual >> (unpack(out, 0) == V3D_QPU_UNPACK_H ? 16 : 0)) == hi);
            CHECK(value(c, live->src[0], word, 0) == (hi & 0x8000u ? 0xffff0000u | hi : hi));
        }
    std::puts("guard cases=8 shared signed inputs=262144");
}

// Check the independent field layout as well as Mesa's pack/unpack agreement.
static void qpu_survey() {
    v3d_device_info dev{};
    dev.ver = 71;
    constexpr std::array ops = {V3D_QPU_A_VFADD, V3D_QPU_A_VFSUB, V3D_QPU_A_VFMIN, V3D_QPU_A_VFMAX,
                                V3D_QPU_A_VFCMP};
    constexpr unsigned base[] = {48, 112, 176, 240, 208};
    constexpr std::array modes = {V3D_QPU_UNPACK_NONE, V3D_QPU_UNPACK_REPLICATE_32F_16,
                                  V3D_QPU_UNPACK_REPLICATE_L_16, V3D_QPU_UNPACK_REPLICATE_H_16,
                                  V3D_QPU_UNPACK_SWAP_16};
    unsigned count = 0;
    for (unsigned j = 0; j < ops.size(); ++j)
        for (unsigned a = 0; a < modes.size(); ++a)
            for (unsigned m = 0; m < modes.size(); ++m)
                for (unsigned r = 0; r < 64; ++r) {
                    auto q = v3d_qpu_nop();
                    auto &add = q.alu.add;
                    auto &mul = q.alu.mul;
                    add.magic_write = mul.magic_write = false;
                    add.waddr = 6;
                    mul.waddr = 7;
                    add.op = ops[j];
                    mul.op = V3D_QPU_M_VFMUL;
                    add.a.unpack = modes[a];
                    mul.a.unpack = modes[m];
                    add.a.raddr = r;
                    add.b.raddr = (r + 1) % 64;
                    mul.a.raddr = (r + 2) % 64;
                    mul.b.raddr = (r + 3) % 64;
                    uint64_t word = 0, again = 0;
                    CHECK(v3d_qpu_instr_pack(&dev, &q, &word));
                    CHECK((word >> 58) == 4 + m && ((word >> 24) & 255) == base[j] + a);
                    v3d_qpu_instr d{};
                    CHECK(v3d_qpu_instr_unpack(&dev, word, &d));
                    CHECK(d.alu.add.op == add.op && d.alu.mul.op == mul.op);
                    CHECK(d.alu.add.a.unpack == modes[a] && d.alu.mul.a.unpack == modes[m]);
                    CHECK(d.alu.add.a.raddr == r && d.alu.add.b.raddr == add.b.raddr);
                    CHECK(d.alu.mul.a.raddr == mul.a.raddr && d.alu.mul.b.raddr == mul.b.raddr);
                    CHECK(v3d_qpu_instr_pack(&dev, &d, &again) && word == again);
                    ++count;
                }
    // These six encodings are explicitly left unresolved by this decoder.
    for (unsigned op : {117, 118, 119, 213, 214, 215}) {
        v3d_qpu_instr d{};
        CHECK(!v3d_qpu_instr_unpack(&dev, (4ull << 58) | (uint64_t(op) << 24), &d));
    }
    CHECK(count == 8000 && std::size(v3d_performance_counters) == 93);
    std::printf("v71 fp16 paired words=%u unresolved selectors=6 counter definitions=%zu\n", count,
                std::size(v3d_performance_counters));
}

int main(int argc, char **argv) {
    CHECK(argc == 2);
    const std::string_view name = argv[1];
    CHECK(name == "stock" || name == "guard" || name == "signed");
    const Build build = name == "stock"   ? Build::stock
                        : name == "guard" ? Build::guard
                                          : Build::signed_extract;
    unsigned wrong = 0, folds = 0, cases = 0, signed_size = 0;
    for (unsigned ver : {71, 42})
        for (auto stage : {MESA_SHADER_COMPUTE, MESA_SHADER_FRAGMENT, MESA_SHADER_VERTEX})
            for (bool arithmetic : {false, true})
                for (auto kind : {QUNIFORM_UNIFORM, QUNIFORM_INLINE_UBO_0, QUNIFORM_CONSTANT})
                    for (unsigned data = 0; data < 32; ++data)
                        for (int form : {4, 0, 1, 2, 3}) {
                            auto n = exercise(build, ver, stage, arithmetic, kind, data, form,
                                              wrong, folds);
                            if (ver == 71 && arithmetic && data == 16 && kind == QUNIFORM_CONSTANT)
                                signed_size += n;
                            ++cases;
                        }
    std::printf("%s VIR blocks=%u folds=%u mismatches=%u signed16 VIR total (15 blocks)=%u\n",
                argv[1], cases, folds, wrong, signed_size);
    CHECK(cases == 5760 && folds == (build == Build::stock   ? 90u
                                     : build == Build::guard ? 30u
                                                             : 45u));
    CHECK(wrong == (build == Build::stock ? 1860u : 0u));
    CHECK(signed_size == (build == Build::signed_extract ? 30u : 60u));
    if (build != Build::stock)
        edge_cases(build);
    if (build == Build::signed_extract)
        qpu_survey();
}
