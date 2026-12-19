// 64-bit atomics probe for clk. Run with -g 65536 -l 64. Expected first words
// (little-endian 32-bit pairs) are given per kernel.
#pragma OPENCL EXTENSION cl_khr_int64_base_atomics : enable
#pragma OPENCL EXTENSION cl_khr_int64_extended_atomics : enable

// p[0] = 65536 = 0x10000, p[1] = 65536 * 0x100000001 = 0x00010000_00010000
kernel void add(global long *p) { atom_add(&p[0], 1L); atom_add(&p[1], 0x100000001L); }

// p[0] = -30000 << 28 = 0xfffff8ad_00000000, p[1] = 35535 << 28 = 0x000008ac_f0000000
kernel void minmax(global long *p) {
  long v = ((long)get_global_id(0) - 30000) << 28;
  atom_min(&p[0], v); atom_max(&p[1], v);
}

// p[0] = 65536 << 32 = 0x00010000_00000000
kernel void cas(global long *p) {
  long cur = atom_cmpxchg(&p[0], 0L, 0L);
  for (;;) {
    long r = atom_cmpxchg(&p[0], cur, cur + 0x100000000L);
    if (r == cur) break;
    cur = r;
  }
}

// p[0] = 0x00010000_00010000 (same as add p[1], via local memory)
kernel void local_add(global long *p) {
  local long l;
  if (get_local_id(0) == 0) l = 0;
  barrier(CLK_LOCAL_MEM_FENCE);
  atom_add(&l, 0x100000001L);
  barrier(CLK_LOCAL_MEM_FENCE);
  if (get_local_id(0) == 0) atom_add(&p[0], l);
}

// p[0] = 0xffffffff_ffffffff, p[1] = 0 (xor of each bit 1024 times), p[2] = umax 0xffff0000_00000000
kernel void bits(global ulong *p) {
  uint g = get_global_id(0);
  atom_or(&p[0], 1UL << (g & 63));
  atom_xor(&p[1], 1UL << (g & 63));
  atom_max(&p[2], (ulong)(g & 0xffff) << 48);
}

// p[0] = 0x00010000_00010000
kernel void c11(global atomic_long *p) {
  atomic_fetch_add_explicit(&p[0], 0x100000001L, memory_order_relaxed, memory_scope_device);
}
