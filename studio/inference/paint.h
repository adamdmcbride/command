// Hunyuan3D Paint v2.0 RGB. See LICENSE-Hy3D for the reference implementation.
#pragma once
#include "tensors.h"
namespace shape {
using mx::concatenate;
inline Weights paint_weights(const string &root, const string &name) {
    auto w = mx::load_safetensors(root + "/" + name + "/diffusion_pytorch_model.safetensors").first;
    Weights ready;
    for (auto &[k, v] : w) {
        string path = k;
        auto pos = path.find(".transformer_blocks.0.transformer.");
        if (pos != string::npos)
            path.erase(pos + 22, 12);
        ready.emplace(path, half(v.ndim() == 4 ? transpose(v, {0, 2, 3, 1}) : v));
    }
    return ready;
}
struct Paint : Net {
    A conv(A x, const string &p, int stride = 1, bool edge = false) const {
        auto &kernel = get(p + ".weight");
        int pad = edge ? 0 : kernel.shape(1) / 2;
        if (edge)
            x = mx::pad(x, {1, 2}, {0, 0}, {1, 1}, A(0.f, x.dtype()));
        return mx::conv2d(x, kernel, {stride, stride}, {pad, pad}) + get(p + ".bias");
    }
    A up(const A &x, const string &p) const {
        return conv(repeat(repeat(x, 2, 1), 2, 2), p + ".upsamplers.0.conv");
    }
    A group(const A &x, const string &p, float eps = 1e-6f) const {
        auto g = reshape(fp(x), {x.shape(0), -1, 32, x.shape(3) / 32});
        vector<int> axes{1, 3};
        auto d = g - mean(g, axes, true);
        auto h = d * rsqrt(mean(square(d), axes, true) + eps);
        return half(reshape(h, x.shape()) * fp(get(p + ".weight")) + fp(get(p + ".bias")));
    }
    A res(const A &x, const string &p, std::optional<A> t = {}) const {
        auto y = conv(silu(group(x, p + ".norm1")), p + ".conv1");
        if (t)
            y = y + reshape(linear(silu(*t), p + ".time_emb_proj"), {x.shape(0), 1, 1, -1});
        y = conv(silu(group(y, p + ".norm2")), p + ".conv2");
        return y + (w.contains(prefix + p + ".conv_shortcut.weight") ? conv(x, p + ".conv_shortcut") : x);
    }
    A att(const A &q, const A &kv, const string &p, int h) const {
        auto z = attend(heads(linear(q, p + ".to_q"), h), heads(linear(kv, p + ".to_k"), h),
                        heads(linear(kv, p + ".to_v"), h));
        return linear(z, p + (w.contains(prefix + p + ".to_out.weight") ? ".to_out" : ".to_out.0"));
    }
    A middle(A x, const string &p) const {
        x = res(x, p + ".resnets.0");
        auto b = p + ".attentions.0";
        auto q = reshape(group(x, b + ".group_norm"), {x.shape(0), -1, x.shape(-1)});
        x = x + reshape(att(q, q, b, 1), x.shape());
        return res(x, p + ".resnets.1");
    }
    A encode(const A &img) const {
        auto x = conv(half(2.f * img - 1.f), "encoder.conv_in");
        for (int i = 0; i < 4; ++i) {
            auto b = "encoder.down_blocks." + to_string(i);
            for (int j = 0; j < 2; ++j)
                x = res(x, b + ".resnets." + to_string(j));
            if (i != 3)
                x = conv(x, b + ".downsamplers.0.conv", 2, true);
            eval(x);
        }
        x = middle(x, "encoder.mid_block");
        auto out = conv(silu(group(x, "encoder.conv_norm_out")), "encoder.conv_out");
        auto z = fp(split(conv(out, "quant_conv"), 2, -1)[0]) * .18215f;
        eval(z);
        return z;
    }
    A decode(const A &latent) const {
        auto x = conv(conv(half(latent / .18215f), "post_quant_conv"), "decoder.conv_in");
        x = middle(x, "decoder.mid_block");
        for (int i = 0; i < 4; ++i) {
            auto b = "decoder.up_blocks." + to_string(i);
            for (int j = 0; j < 3; ++j)
                x = res(x, b + ".resnets." + to_string(j));
            if (i != 3)
                x = up(x, b);
            eval(x);
        }
        return mx::contiguous(
            clip((fp(conv(silu(group(x, "decoder.conv_norm_out")), "decoder.conv_out")) + 1.f) * .5f, A(0.f),
                 A(1.f)));
    }
    A transformer(const A &x, const string &p, const A &text, Weights &reference, bool positive) const {
        int n = x.shape(0), dim = x.shape(3), h = dim / 64;
        auto z = linear(reshape(group(x, p + ".norm"), {n, -1, dim}), p + ".proj_in");
        auto b = p + ".transformer_blocks.0";
        auto q = ln(z, b + ".norm1", 1e-5f);
        z = z + att(q, q, b + ".attn1", h);
        if (n == 1)
            reference.emplace(p, q);
        else {
            if (positive)
                z = z + att(q, broadcast_to(reference.at(p), q.shape()), b + ".attn_refview", h);
            auto mv = reshape(q, {1, -1, dim});
            z = z + reshape(att(mv, mv, b + ".attn_multiview", h), z.shape());
        }
        z = z + att(ln(z, b + ".norm2", 1e-5f), text, b + ".attn2", h);
        auto f = split(linear(ln(z, b + ".norm3", 1e-5f), b + ".ff.net.0.proj"), 2, -1);
        z = z + linear(f[0] * gelu(f[1]), b + ".ff.net.2");
        auto out = x + reshape(linear(z, p + ".proj_out"), x.shape());
        eval(out);
        return out;
    }
    A denoise(const A &sample, int step, const A &tokens, Weights &reference, bool positive) const {
        int n = sample.shape(0);
        auto text = broadcast_to(tokens, {n, 77, 1024});
        auto phase = exp(mx::arange(160, mx::float32) * (-std::log(10000.f) / 160.f)) * float(step);
        auto time = half(reshape(concatenate({cos(phase), sin(phase)}, 0), {1, 320}));
        time = linear(silu(linear(time, "time_embedding.linear_1")), "time_embedding.linear_2");
        if (n > 1)
            time = time + take(get("class_embedding.weight"), mx::arange(5, 5 + n), 0);
        auto x = conv(half(sample), "conv_in");
        vector<A> skip{x};
        for (int i = 0; i < 4; ++i) {
            auto b = "down_blocks." + to_string(i);
            for (int j = 0; j < 2; ++j) {
                x = res(x, b + ".resnets." + to_string(j), time);
                if (i < 3)
                    x = transformer(x, b + ".attentions." + to_string(j), text, reference, positive);
                skip.push_back(x);
            }
            if (i < 3) {
                x = conv(x, b + ".downsamplers.0.conv", 2);
                skip.push_back(x);
            }
        }
        x = res(x, "mid_block.resnets.0", time);
        x = transformer(x, "mid_block.attentions.0", text, reference, positive);
        x = res(x, "mid_block.resnets.1", time);
        for (int i = 0; i < 4; ++i) {
            auto b = "up_blocks." + to_string(i);
            for (int j = 0; j < 3; ++j) {
                x = res(concatenate({x, skip.back()}, 3), b + ".resnets." + to_string(j), time);
                skip.pop_back();
                if (i > 0)
                    x = transformer(x, b + ".attentions." + to_string(j), text, reference, positive);
            }
            if (i < 3)
                x = up(x, b);
        }
        return fp(conv(silu(group(x, "conv_norm_out", 1e-5f)), "conv_out"));
    }
};
} // namespace shape
