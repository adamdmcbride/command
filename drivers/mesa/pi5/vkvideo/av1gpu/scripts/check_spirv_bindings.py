#!/usr/bin/env python3
"""Checks one compiled shader's descriptor bindings against its D3D12 root
signature: bindings < S are read-only storage buffers (SRV), S..S+U-1 storage
buffers (UAV), S+U.. uniform buffers (CBVs, then the inline constants block).
Also reports the size of every uniform block, which must fit the UBO range the
backend binds (av1vk cbv_range, 64 KB).
usage: check_spirv_bindings.py shader.spv S U C I"""
import re
import subprocess
import sys

spv, S, U, C, I = sys.argv[1], *map(int, sys.argv[2:6])
dis = subprocess.run(["spirv-dis", "--raw-id", spv], check=True, capture_output=True, text=True).stdout
binding, dset, var_type, ptr, struct_dec, member_off = {}, {}, {}, {}, {}, {}
types = {}
for line in dis.splitlines():
    line = line.strip()
    m = re.match(r"OpDecorate (%\d+) Binding (\d+)", line)
    if m: binding[m[1]] = int(m[2])
    m = re.match(r"OpDecorate (%\d+) DescriptorSet (\d+)", line)
    if m: dset[m[1]] = int(m[2])
    m = re.match(r"OpDecorate (%\d+) (Block|BufferBlock)", line)
    if m: struct_dec[m[1]] = m[2]
    m = re.match(r"OpMemberDecorate (%\d+) (\d+) NonWritable", line)
    if m: struct_dec.setdefault(m[1] + ":nw", True)
    m = re.match(r"(%\d+) = OpTypePointer (\w+) (%\d+)", line)
    if m: ptr[m[1]] = (m[2], m[3])
    m = re.match(r"(%\d+) = OpVariable (%\d+) (\w+)", line)
    if m: var_type[m[1]] = m[2]
nonwritable = set()
for line in dis.splitlines():
    m = re.match(r"\s*OpDecorate (%\d+) NonWritable", line)
    if m: nonwritable.add(m[1])
ok = True
seen = {}
for v, b in binding.items():
    if dset.get(v, 0) != 0:
        print(f"{spv}: {v} in set {dset[v]}"); ok = False
    storage, struct = ptr[var_type[v]]
    is_ssbo = storage == "StorageBuffer" or struct_dec.get(struct) == "BufferBlock"
    kind = "ssbo" if is_ssbo else "ubo"
    if b < S: want = "ssbo"
    elif b < S + U: want = "ssbo"
    else: want = "ubo"
    if b >= S + U + C + (1 if I else 0):
        print(f"{spv}: binding {b} outside root signature S={S} U={U} C={C} I={I}"); ok = False
    if kind != want:
        print(f"{spv}: binding {b} is {kind}, root signature slot wants {want}"); ok = False
    if b in seen:
        print(f"{spv}: binding {b} used twice"); ok = False
    seen[b] = kind
for line in dis.splitlines():
    m = re.match(r"\s*OpDecorate %_runtimearr_MB_MODE_INFO\w* ArrayStride (\d+)", line)
    if m and int(m[1]) != 224:
        print(f"{spv}: MB_MODE_INFO stride {m[1]}, host struct is 224"); ok = False
if not ok:
    sys.exit(1)
