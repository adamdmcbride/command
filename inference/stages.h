#pragma once
#include "orientation.h"
#include "pixal.h"
#include "bake.h"
#include <set>
namespace shape {
struct Stages {
    string root;
    bool pixal;
    int steps;
    uint64_t seed;

    A occupancy(const A &cond) const {
        auto decoder = root + "/ss_dec_conv3d_16l8_fp16.safetensors";
        if (!pixal)
            return structure(root + "/ss_flow_img_dit_1_3B_64_bf16.safetensors", decoder, cond, seed, steps);
        vector<Coord> pts;
        for (int i = 0; i < 4096; ++i)
            pts.push_back({i / 256, i / 16 % 16, i % 16});
        auto tokens = split(cond, mx::Shape{5}, 1);
        auto proj = project_features(tokens[1], pts, 16, 512);
        auto w = pixal_weights(root + "/pixal3d_int8_convrot.safetensors", "structure_model");
        auto noise = shape::noise({1, 4096, 8}, seed);
        auto latent = StructureFlow{{w, ""}, angles3(pts), proj}.sample(tokens[0], noise, steps, 5.f, .7f);
        w.clear();
        w = mx::load_safetensors(decoder).first;
        for (auto &[name, a] : w)
            a = half(a);
        auto grid = mx::contiguous(Occupancy{{w, ""}}.decode(latent));
        eval(grid);
        return grid;
    }

    A geometry_or_texture(const vector<Coord> &coords, const A &pixels, A cond,
                          std::optional<A> geometry = {}, int side = 512) const {
        int count = int(coords.size());
        bool paint = geometry.has_value();
        auto phase = angles3(coords);
        std::optional<A> proj;
        Weights w;
        if (pixal) {
            auto tokens = split(cond, mx::Shape{5}, 1);
            cond = tokens[0];
            auto low = project_features(tokens[1], coords, side / 16, side);
            auto nw = mx::load_safetensors(root + "/dino_v3_L_naf_fp32.safetensors").first;
            for (auto &[k, a] : nw)
                if (k.starts_with("naf.") && !k.ends_with("periods"))
                    a = half(a);
            auto hi = Neighborhood{{nw, "naf.image_encoder."}}.sample(pixels, tokens[1], coords, side / 16,
                                                                      paint ? side : 512);
            proj = concatenate({low, hi}, -1);
            eval(*proj);
            nw.clear();
            w = pixal_weights(root + "/pixal3d_int8_convrot.safetensors", paint         ? "shape2txt"
                                                                          : side == 512 ? "img2shape_512"
                                                                                        : "img2shape");
        } else {
            auto name = root + "/slat_flow_" + (paint ? "imgshape2tex" : "img2shape") + "_dit_1_3B_" +
                        to_string(side) + "_bf16.safetensors";
            w = mx::load_safetensors(name).first;
        }
        auto noise = shape::noise({1, count, 32}, seed + (paint ? 2 : side == 512 ? 1 : 3));
        return StructureFlow{{w, ""}, phase, proj, geometry}.sample(cond, noise, steps, 3.f,
                                                                    paint ? 0.f : .5f);
    }

    A decode(const A &latent, Grid &grid, vector<vector<int>> &guide, bool paint, int side) const {
        auto path = root + (paint ? "/tex_dec" : "/shape_dec") + "_next_dc_f16c32_fp16.safetensors";
        auto w = mx::load_safetensors(path).first;
        for (auto &[name, a] : w)
            a = half(a);
        auto result = SparseVAE{{w, ""}}.decode(unscale(latent, paint), grid, guide, paint, side);
        if (!all(isfinite(result)).item<bool>())
            throw std::runtime_error("Non-finite sparse VAE output");
        return result;
    }

    Mesh finish(const vector<Coord> &coords, const A &pixels, const A &cond, const A &shape, int target,
                int side) const {
        vector<vector<int>> guide;
        Mesh mesh;
        {
            Grid grid(coords);
            auto out = decode(shape, grid, guide, false, side);
            grid.chunks.clear();
            mesh = dual_mesh(grid.points, out, pixal, side);
            std::cerr << "Shape: " << mesh.faces.size() / 3 << " triangles\n";
            mesh.reduce(target);
            orient(mesh);
        }
        mx::clear_cache();
        std::cerr << "Texture flow\n";
        auto tex = geometry_or_texture(coords, pixels, cond, shape, side);
        Grid grid(coords);
        auto color = decode(tex, grid, guide, true, side);
        grid.chunks.clear();
        mx::clear_cache();
        bake(mesh, grid.points, color, pixal, side);
        if (pixal)
            level_base(mesh);
        return mesh;
    }

    vector<Coord> refine(const vector<Coord> &coords, const A &shape) const {
        vector<vector<int>> guide;
        Grid grid(coords);
        decode(shape, grid, guide, false, 512);
        std::set<Coord> points;
        for (auto p : grid.points) {
            for (auto &v : p)
                v = pixal ? int(std::round((v + .5) * 63. / 512.)) : v / 8;
            points.insert(p);
        }
        std::cerr << "Refinement: " << points.size() << " tokens\n";
        // Bound quadratic self-attention and subsequent sparse decode.
        if (points.empty() || points.size() > 20000)
            throw std::runtime_error("1024 refinement exceeds native token budget. Use resolution 512");
        return {points.begin(), points.end()};
    }

    Mesh generate(const A &pixels, int target, std::optional<A> high) const {
        std::cerr << "DINOv3 and sparse structure\n";
        auto cond = dino3(root + "/dinov3.safetensors", pixels);
        auto coords = active(occupancy(cond));
        std::cerr << "Shape flow\n";
        auto shape = geometry_or_texture(coords, pixels, cond);
        if (!high)
            return finish(coords, pixels, cond, shape, target, 512);
        auto fine = refine(coords, shape);
        mx::clear_cache();
        auto image = dino3(root + "/dinov3.safetensors", *high);
        auto detail = geometry_or_texture(fine, *high, image, {}, 1024);
        return finish(fine, *high, image, detail, target, 1024);
    }
};
} // namespace shape
