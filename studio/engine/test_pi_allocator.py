"""Compile the fork's first-fit routine and slot writes with a host-only buffer."""
import os
from pathlib import Path
import re
import subprocess
import tempfile

import pi_overlay


def extract(files):
    path = "servers/rendering/renderer_rd/storage_rd/material_storage."
    source = files[path + "cpp"].decode()
    header = files[path + "h"].decode()

    def one(pattern, text):
        result, = re.findall(pattern, text, re.M | re.S)
        return result

    def method(name):
        return one(r"^[^\n]*?MaterialStorage::" + name + r"\([^\n]*?\) \{.*?^\}", source)

    # Keep the allocator and both release paths from the real implementation.
    # Substitute a host map for the RID table and keep its real callers.
    declaration = one(r"struct ValueUsage \{[^}]*\};", header)
    cursor = one(r"uint32_t occupied_prefix = 0;", header) if "occupied_prefix" in header else ""
    alloc = method("_global_shader_uniform_allocate").replace("MaterialStorage::", "")
    glob = method("global_shader_parameter_add")
    store = one(r"global_shader_uniforms\.buffer_usage\[gv.buffer_index\].elements = gv.buffer_elements;", glob)
    instance = method("global_shader_parameters_instance_allocate")
    store_instance = one(r"global_shader_uniforms\.buffer_usage\[pos\].elements = ShaderLanguage::MAX_INSTANCE_UNIFORM_INDICES;", instance)
    release = one(r"if \(gv.buffer_index >= 0\) \{[^}]*\}", method("global_shader_parameter_remove"))
    methods = "\n".join(method("global_shader_parameters_instance_" + op).replace("MaterialStorage::", "")
                        for op in ("allocate", "free"))
    return f"""
#include <algorithm>
#include <cstdint>
#include <random>
#include <vector>
#include <unordered_map>
#define ERR_FAIL_COND_V(c, v) do {{ if (c) return v; }} while (0)
#define ERR_FAIL_COND_V_MSG(c, v, msg) ERR_FAIL_COND_V(c, v)
#define ERR_FAIL_COND(c) do {{ if (c) return; }} while (0)
using RID = unsigned;
struct Positions : std::unordered_map<RID, int32_t> {{
    bool has(RID id) const {{ return count(id) != 0; }}
}};
#define MIN std::min
namespace ShaderLanguage {{ constexpr unsigned MAX_INSTANCE_UNIFORM_INDICES = 16; }}
struct {{
    {declaration}
    {cursor}
    uint32_t buffer_size = 4096;
    std::vector<ValueUsage> buffer_usage = std::vector<ValueUsage>(buffer_size);
    Positions instance_buffer_pos;
    uint64_t instance_version = 0;
    bool must_update_buffer_materials = false;
}} global_shader_uniforms;
struct Global {{ int buffer_index; uint32_t buffer_elements; }};
{alloc}
{methods}
void occupy(int pos, uint32_t width) {{
    Global gv{{pos, width}};
    if (width == 16) {{ {store_instance} }} else {{ {store} }}
}}
void free_global(int index) {{ Global gv{{index, 0}}; {release} }}
void free_instance(int pos) {{
    global_shader_uniforms.instance_buffer_pos[1] = pos;
    global_shader_parameters_instance_free(1);
}}
""" + CHECK


CHECK = r"""
int test_retry() {
    auto &u = global_shader_uniforms;
    auto reserve = global_shader_parameters_instance_allocate;
    auto release = global_shader_parameters_instance_free;
    u.buffer_size = 16;
    if (reserve(1) != 0 || u.instance_version != 1) return 9;
    if (reserve(1) != -1 || u.instance_version != 1) return 10;
    // A failed reservation has no location. The caller will never free it.
    for (int i = 0; i < 2; ++i) {
        if (reserve(2) != -1 || u.instance_buffer_pos.has(2) || u.instance_version != 1) return 11;
    }
    release(1);
    if (u.instance_version != 2 || reserve(2) != 0 || u.instance_version != 3) return 12;
    release(2);
    if (!u.instance_buffer_pos.empty() || u.instance_version != 4 || u.buffer_usage[0].elements) return 13;
    return 0;
}

int main(int argc, char **) {
    if (argc > 1) return test_retry();
    std::vector<unsigned> slots(global_shader_uniforms.buffer_size, 0);
    auto add = [&](unsigned width) {
        int want = -1;
        unsigned run = 0;
        for (unsigned i = 0; i < slots.size(); ++i) {
            run = slots[i] ? 0 : run + 1;
            if (run == width) {
                want = int(i + 1 - width);
                break;
            }
        }
        int pos = _global_shader_uniform_allocate(width);
        if (pos != want) return -2;
        if (pos >= 0) {
            occupy(pos, width);
            std::fill_n(slots.begin() + pos, width, width);
        }
        return pos;
    };
    auto drop = [&](int pos) {
        unsigned width = slots.at(pos);
        if (width == 16) free_instance(pos);
        else free_global(pos);
        std::fill_n(slots.begin() + pos, width, 0);
    };
    if (add(4) != 0 || add(16) != 4 || add(1) != 20) return 1;
    drop(0);
    if (add(4) != 0 || add(1) != 21) return 2;
    drop(4);
    if (add(16) != 4) return 3;
    drop(0); drop(4); drop(20); drop(21);
    for (int i = 0; i < 4096; i += 16) if (add(16) != i) return 4;
    if (add(16) != -1 || add(1) != -1) return 5;
    free_instance(-1);
    free_global(-1);
    drop(4080);
    if (add(16) != 4080) return 6;
    for (int i = 0; i < 4096; i += 16) drop(i);

    std::mt19937 random(613);
    std::vector<int> live;
    const unsigned widths[] = {1, 2, 3, 4, 16};
    for (int i = 0; i < 20000; ++i) {
        if (live.empty() || random() % 5 < 3) {
            int pos = add(widths[random() % 5]);
            if (pos == -2) return 7;
            if (pos >= 0) live.push_back(pos);
        } else {
            auto j = random() % live.size();
            drop(live[j]);
            live[j] = live.back();
            live.pop_back();
        }
    }
    for (int pos : live) drop(pos);
    return add(16) == 0 ? 0 : 8;
}
"""


def run(source, expected=0, retry=False):
    with tempfile.TemporaryDirectory() as tmp:
        exe = Path(tmp) / "first-fit"
        subprocess.run([os.environ.get("CXX", "c++"), "-std=c++17", "-O2", "-x", "c++",
                        "-", "-o", exe], input=source, text=True, check=True)
        args = [exe, "retry"] if retry else [exe]
        result = subprocess.run(args, timeout=15)
        if result.returncode != expected:
            raise RuntimeError(f"first-fit test returned {result.returncode}, expected {expected}")


if __name__ == "__main__":
    states = pi_overlay.variants()
    run(extract(states["base"]))
    candidate = extract(states["pi"])
    run(candidate)
    run(candidate, retry=True)
    # Model the previous error path, which recorded -1 before checking for exhaustion.
    guard = "ERR_FAIL_COND_V_MSG(pos < 0,"
    if candidate.count(guard) != 1:
        raise RuntimeError("unexpected allocation failure guard")
    stale = "global_shader_uniforms.instance_buffer_pos[p_instance] = pos; "
    run(candidate.replace(guard, stale + guard), 11, retry=True)
    for name, code in (("gv.buffer_index", 2), ("pos", 3)):
        rewind = f"global_shader_uniforms.occupied_prefix = MIN(global_shader_uniforms.occupied_prefix, uint32_t({name}));"
        if candidate.count(rewind) != 1:
            raise RuntimeError("unexpected cursor update")
        run(candidate.replace(rewind, ""), code)
    print("Pi slot reuse and retry passed. Stale instance IDs and both missing rewinds detected.")
