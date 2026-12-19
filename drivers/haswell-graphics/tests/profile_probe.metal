// SPDX-License-Identifier: BSD-2-Clause
#include <metal_stdlib>
using namespace metal;

// No device pointers or integer inputs. Even this stage reaches the
// upstream address-model check before pipeline lowering.
vertex float4 probe(uint index [[vertex_id]]) {
    return float4(index == 1 ? 3.f : -1.f, index == 2 ? 3.f : -1.f, 0.f, 1.f);
}
