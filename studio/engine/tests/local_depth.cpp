// Standalone model only. No Godot linkage, no production route or environment switch.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iterator>
#include <limits>
#include <sstream>
#include <string>
#include <vector>

#define CHECK(x) do { if (!(x)) { std::fprintf(stderr, "local depth:%d: %s\n", __LINE__, #x); std::exit(1); } } while (false)

static std::string literal(const std::string &source, const std::string &key) {
    const std::string mark = "const " + key + " := \"\"\"";
    auto start = source.find(mark);
    CHECK(start != std::string::npos && source.rfind(mark) == start);
    start += mark.size();
    const auto end = source.find("\"\"\"", start);
    CHECK(end != std::string::npos);
    return source.substr(start, end - start);
}

// Print the exact Forward+ reader so its digest is checked alongside the original file.
static std::string fog(const char *file) {
    std::ifstream stream(file, std::ios::binary);
    CHECK(stream);
    const std::string code{ std::istreambuf_iterator<char>(stream), {} };
    CHECK(code.find(R"gd(shader.code = (WORLD_SHADER % FOG_SAMPLE).replace("BLEND,", "blend_mix," if RenderingServer.get_current_rendering_method() == "gl_compatibility" else "blend_mul,"))gd") != std::string::npos);
    auto reader = literal(code, "WORLD_SHADER");
    reader.replace(reader.find("%s"), 2, literal(code, "FOG_SAMPLE"));
    reader.replace(reader.find("BLEND,"), 6, "blend_mul,");
    CHECK(reader.find("textureLod(depth_texture, SCREEN_UV, 0.0)") != std::string::npos);
    CHECK(reader.find("vec3(SCREEN_UV * 2.0 - 1.0, depth)") != std::string::npos);
    return reader;
}

// Project only this shader's two compatibility branches. The fork retains
// newlines when stripping comments and collapses each run of spaces/tabs.
static std::string forward(const std::string &reader) {
    std::istringstream source(reader);
    std::string line, result;
    int branch = 0, completed = 0;
    while (std::getline(source, line)) {
        const auto comment = line.find("//");
        if (comment != std::string::npos) line.resize(comment);
        if (line == "#if CURRENT_RENDERER == RENDERER_COMPATIBILITY") {
            CHECK(branch == 0);
            branch = 1;
        } else if (line == "#else") {
            CHECK(branch == 1);
            branch = 2;
        } else if (line == "#endif") {
            CHECK(branch == 2);
            ++completed;
            branch = 0;
        } else if (branch != 1) {
            CHECK(line.find('#') == std::string::npos);
            for (char c : line) {
                if (c == '\t') c = ' ';
                if (c != ' ' || result.empty() || result.back() != ' ') result += c;
            }
        }
        result += '\n';
    }
    CHECK(completed == 2 && branch == 0);
    return result;
}

enum Format { D32S8, D24S8, D32 };
enum Reader { None, Known, Unknown, WriteDepth, WriteStencil, Lightmap, MissingShader };

struct FogVariant {
    bool uber;
    int uv_revision = 2, subpass_loads = 3, depth_inputs = 1, rounded_uv = 1, residual_samples = 0;
    bool matches(bool expected_uber) const {
        return uber == expected_uber && uv_revision == 2 && subpass_loads == 3 &&
                depth_inputs == 1 && rounded_uv == 1 && residual_samples == 0;
    }
};

struct Trial {
    bool request = false;
    bool lean = true, automatic = true, geometry = true, graph_tile = true, framebuffer = true;
    bool vk12 = true, render_pass2 = true, input_limits = true, format_query = true;
    bool sampled = true, attachment = true, input = true;
    bool screen = false, normal = false, oit = false, feedback = false;
    bool reflection = false, region = false, vrs = false, opaque_reader = false;
    int w = 1280, h = 720, image_w = 1280, image_h = 720, max_w = 4096, max_h = 4096;
    int samples = 1, layers = 1, mips = 1;
    Format format = D32S8;
    FogVariant fog[2] = { { false }, { true } };
    std::vector<Reader> alpha{ Known };
};

// Known requires both validated shader variants, including ONE_LOCAL_Z_UV_REV 2
// and a matching reader identity. Any unverified input keeps the sampled path.
static bool use_local(const Trial &t) {
    if (!t.request || !t.lean || !t.automatic || !t.geometry || !t.graph_tile || !t.framebuffer) return false;
    if (!t.vk12 || !t.render_pass2 || !t.input_limits || !t.format_query) return false;
    if (!t.sampled || !t.attachment || !t.input || (t.format != D32S8 && t.format != D24S8)) return false;
    if (t.screen || t.normal || t.oit || t.feedback || t.reflection || t.region || t.vrs || t.opaque_reader) return false;
    if (t.w <= 0 || t.h <= 0 || t.w > 4096 || t.h > 4096 || t.w > t.max_w || t.h > t.max_h) return false;
    if (t.w != t.image_w || t.h != t.image_h || t.samples != 1 || t.layers != 1 || t.mips != 1) return false;
    if (!t.fog[0].matches(false) || !t.fog[1].matches(true)) return false;
    bool found = false;
    for (Reader r : t.alpha) {
        if (r != None && r != Known) return false;
        found |= r == Known;
    }
    return found;
}

static void transitions() {
    Trial t;
    CHECK(!use_local(t));
    t.request = true;
    CHECK(use_local(t));
    for (auto &variant : t.fog) {
        variant.uber = !variant.uber;
        CHECK(!use_local(t));
        variant.uber = !variant.uber;
        for (auto field : { &FogVariant::uv_revision, &FogVariant::subpass_loads,
                &FogVariant::depth_inputs, &FogVariant::rounded_uv, &FogVariant::residual_samples }) {
            const int saved = variant.*field;
            variant.*field = saved ? saved - 1 : 1;
            CHECK(!use_local(t));
            variant.*field = saved;
            CHECK(use_local(t));
        }
    }
    for (auto bit : { &Trial::request, &Trial::lean, &Trial::automatic, &Trial::geometry,
            &Trial::graph_tile, &Trial::framebuffer, &Trial::vk12, &Trial::render_pass2,
            &Trial::input_limits, &Trial::format_query, &Trial::sampled, &Trial::attachment,
            &Trial::input, &Trial::screen, &Trial::normal, &Trial::oit, &Trial::feedback,
            &Trial::reflection, &Trial::region, &Trial::vrs, &Trial::opaque_reader }) {
        Trial bad = t;
        bad.*bit = !(bad.*bit);
        CHECK(!use_local(bad) && use_local(t));
    }
    for (auto field : { &Trial::image_w, &Trial::image_h, &Trial::samples, &Trial::layers,
            &Trial::mips, &Trial::max_w, &Trial::max_h }) {
        Trial bad = t;
        bad.*field = 2;
        CHECK(!use_local(bad));
    }
    for (int invalid : { 0, -1, 4097 }) {
        Trial bad = t;
        bad.w = bad.image_w = invalid;
        bad.max_w = 8192;
        CHECK(!use_local(bad));
    }
    t.format = D32;
    CHECK(!use_local(t));
    t.format = D24S8;
    t.w = t.image_w = 1920;
    t.h = t.image_h = 1080;
    t.alpha.clear();
    CHECK(!use_local(t));
    t.alpha = { None };
    CHECK(!use_local(t));
    t.alpha = { Known, None, Known };
    for (Reader r : { Unknown, WriteDepth, WriteStencil, Lightmap, MissingShader }) {
        t.alpha.push_back(r);
        CHECK(!use_local(t));
        t.alpha.pop_back();
        CHECK(use_local(t));
    }
}

// The GLSL change clamps the normalized coordinate before reconstructing NDC.
// Simulate that intermediate rounding. A fused expression is a negative control.
static void coordinates(int extent) {
    const float reciprocal = 1.0f / extent;
    int fused_differences = 0;
    for (int i = 0; i < extent; ++i) {
        const float center = i + 0.5f;
        const volatile float sampled = center * reciprocal;
        const float expected = sampled * 2.0f - 1.0f;
        const float local = std::clamp(center * reciprocal, 0.0f, 1.0f);
        CHECK(int(local * extent) == i && local * 2.0f - 1.0f == expected);
        fused_differences += std::fma(2.0f * center, reciprocal, -1.0f) != expected;
    }
    CHECK(fused_differences > 0);
    std::fprintf(stderr, "extent %d, fused differences %d\n", extent, fused_differences);
}

int main(int argc, char **argv) {
    static_assert(std::numeric_limits<float>::is_iec559 && sizeof(float) == 4);
    CHECK(argc == 2 || (argc == 3 && std::string(argv[2]) == "--forward"));
    auto reader = fog(argv[1]);
    if (argc == 3) reader = forward(reader);
    transitions();
    for (int extent : { 1280, 720, 1920, 1080 }) coordinates(extent);
    CHECK(std::fwrite(reader.data(), 1, reader.size(), stdout) == reader.size());
    CHECK(std::fflush(stdout) == 0);
}
