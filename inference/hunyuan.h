// Image conditioning, flow and shape decoding. Numerical reference: Hy3DMLX
// (Zimeng Xiong, MIT, see LICENSE-Hy3D). Raw FP16 checkpoints only.
#pragma once
#include "tensors.h"

namespace shape {
using mx::concatenate;

inline A dino2(const Weights &w, const A &pixels) {
    Net n{w, "conditioner.main_image_encoder.model."};
    const string p = "embeddings.patch_embeddings.projection.";
    auto patches =
        mx::conv2d(pixels, transpose(n.get(p + "weight"), {0, 2, 3, 1}), {14, 14}) + n.get(p + "bias");
    auto x = concatenate({n.get("embeddings.cls_token"), reshape(patches, {1, 1369, 1536})}, 1) +
             n.get("embeddings.position_embeddings");
    for (int i = 0; i < 40; ++i) {
        auto b = "encoder.layer." + to_string(i) + ".";
        auto input = n.ln(x, b + "norm1");
        auto head = [&](string k) { return heads(n.linear(input, b + "attention.attention." + k), 24); };
        auto y = attend(head("query"), head("key"), head("value"));
        x = x + n.get(b + "layer_scale1.lambda1") * n.linear(y, b + "attention.output.dense");
        auto h = split(n.linear(n.ln(x, b + "norm2"), b + "mlp.weights_in"), 2, -1);
        x = x + n.get(b + "layer_scale2.lambda1") * n.linear(silu(h[0]) * h[1], b + "mlp.weights_out");
        if (i % 8 == 7)
            eval(x);
    }
    return n.ln(x, "layernorm");
}

struct Flow : Net {
    A embed(float t, const string &p) const {
        return linear(silu(linear(half(time_vector(t * 1000.f, 1000.f)), p + ".in_layer")), p + ".out_layer");
    }
    static A adapt(const A &x, const vector<A> &m, int i = 0) { return (1.f + m[i + 1]) * norm(x) + m[i]; }
    vector<A> qkv(const A &x, const string &p) const {
        auto q = split(x, 3, -1);
        for (auto &part : q)
            part = heads(part, 16);
        q[0] = mx::fast::rms_norm(q[0], get(p + ".query_norm.scale"), 1e-6f);
        q[1] = mx::fast::rms_norm(q[1], get(p + ".key_norm.scale"), 1e-6f);
        return q;
    }
    A advance(A x, const A &y, const vector<A> &m, const string &b) const {
        x = x + m[2] * linear(y, b + "attn.proj");
        return x + m[5] * linear(gelu(linear(adapt(x, m, 3), b + "mlp.0"), true), b + "mlp.2");
    }
    A velocity(A x, A context, float t, bool turbo, float guidance) const {
        auto u = embed(t, "time_in");
        if (turbo)
            u = u + embed(guidance, "guidance_in");
        u = silu(u);
        x = linear(x, "latent_in");
        context = linear(context, "cond_in");
        int count = context.shape(1);
        for (int i = 0; i < (turbo ? 16 : 8); ++i) {
            auto b = "double_blocks." + to_string(i) + ".";
            auto im = split(linear(u, b + "img_mod.lin"), 6, -1);
            auto tx = split(linear(u, b + "txt_mod.lin"), 6, -1);
            auto a = qkv(linear(adapt(x, im), b + "img_attn.qkv"), b + "img_attn.norm");
            auto c = qkv(linear(adapt(context, tx), b + "txt_attn.qkv"), b + "txt_attn.norm");
            for (int j = 0; j < 3; ++j)
                a[j] = concatenate({c[j], a[j]}, 2);
            auto y = split(attend(a[0], a[1], a[2]), mx::Shape{count}, 1);
            context = advance(context, y[0], tx, b + "txt_");
            x = advance(x, y[1], im, b + "img_");
            if (i % 4 == 3)
                eval(x, context);
        }
        x = concatenate({context, x}, 1);
        for (int i = 0; i < (turbo ? 32 : 16); ++i) {
            auto b = "single_blocks." + to_string(i) + ".";
            auto m = split(linear(u, b + "modulation.lin"), 3, -1);
            auto h = split(linear(adapt(x, m), b + "linear1"), mx::Shape{3 * x.shape(-1)}, -1);
            auto q = qkv(h[0], b + "norm");
            auto out = concatenate({attend(q[0], q[1], q[2]), gelu(h[1], true)}, 2);
            x = x + m[2] * linear(out, b + "linear2");
            if (i % 4 == 3)
                eval(x);
        }
        x = split(x, mx::Shape{count}, 1)[1];
        return linear(adapt(x, split(linear(u, "final_layer.adaLN_modulation.1"), 2, -1)),
                      "final_layer.linear");
    }
    A sample(A cond, bool turbo, int steps, uint64_t seed) const {
        auto x = shape::noise({1, turbo ? 3072 : 512, 64}, seed);
        if (!turbo)
            cond = concatenate({cond, zeros_like(cond)}, 0);
        auto sigma = [&](int i) {
            if (i == steps)
                return 1.f;
            if (!turbo)
                return float(i) / (steps - 1);
            return i == 0 ? 0.f : float(10 * (100 * i / steps) - 1) / 999.f;
        };
        for (int i = 0; i < steps; ++i) {
            float dt = sigma(i + 1) - sigma(i);
            if (dt == 0)
                continue;
            auto v = fp(velocity(half(turbo ? x : concatenate({x, x}, 0)), cond, sigma(i), turbo, 5.f));
            if (!turbo) {
                auto pair = split(v, 2, 0);
                v = pair[1] + 5.f * (pair[0] - pair[1]);
            }
            x = x + dt * v;
            eval(x);
            std::cerr << "Hunyuan flow " << i + 1 << "/" << (turbo ? steps : steps - 1) << "\n";
        }
        return half(x / (turbo ? 0.999094304f : 1.018813714f));
    }
};

struct ShapeVAE : Net {
    A mix(const A &x, const string &p) const { return linear(gelu(linear(x, p + ".c_fc")), p + ".c_proj"); }
    // Unlike the flow, VAE keys are adjacent to queries within each head.
    vector<A> unpack(const A &x, int parts) const { return split(heads(x, 16), parts, -1); }
    A attention(const A &q, const A &k, const A &v, const string &p) const {
        return linear(attend(ln(q, p + ".attention.q_norm"), ln(k, p + ".attention.k_norm"), v),
                      p + ".c_proj");
    }
    vector<A> decode(const A &latent) const {
        auto x = linear(latent, "post_kl");
        for (int i = 0; i < 16; ++i) {
            auto b = "transformer.resblocks." + to_string(i);
            auto q = unpack(linear(ln(x, b + ".ln_1"), b + ".attn.c_qkv"), 3);
            x = x + attention(q[0], q[1], q[2], b + ".attn");
            x = x + mix(ln(x, b + ".ln_2"), b + ".mlp");
        }
        const string p = "geo_decoder.cross_attn_decoder.";
        auto kv = unpack(linear(ln(x, p + "ln_2"), p + "attn.c_kv"), 2);
        eval(kv);
        return kv;
    }
    A field(const A &xyz, const vector<A> &kv) const {
        auto phase =
            reshape(expand_dims(xyz, -1) * A({1.f, 2.f, 4.f, 8.f, 16.f, 32.f, 64.f, 128.f}), {1, -1, 24});
        auto y = linear(half(concatenate({xyz, sin(phase), cos(phase)}, -1)), "geo_decoder.query_proj");
        const string b = "geo_decoder.cross_attn_decoder";
        auto q = heads(linear(ln(y, b + ".ln_1"), b + ".attn.c_q"), 16);
        y = y + attention(q, kv[0], kv[1], b + ".attn");
        y = y + mix(ln(y, b + ".ln_3"), b + ".mlp");
        return fp(linear(ln(y, "geo_decoder.ln_post", 1e-5f), "geo_decoder.output_proj"));
    }
};
} // namespace shape
