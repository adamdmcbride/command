// cl_ext_float_atomics probe for clk (-o -cl-std=CL3.0 -g 4096 -l 32 -w 4).
// Expected arg0: 45800000 c5000000 44ffe000 45800000  (sum 4096.0, min -2048.0, max 2047.0, local sums 4096.0)
#define G(p) ((volatile global atomic_float *)(p))
kernel void fa(global float *out) {
  local atomic_float l;
  int i = get_local_id(0), g = get_global_id(0);
  if (i == 0) atomic_init(&l, 0.0f);
  barrier(CLK_LOCAL_MEM_FENCE);
  atomic_fetch_add_explicit(G(&out[0]), 1.0f, memory_order_relaxed, memory_scope_device);
  atomic_fetch_min_explicit(G(&out[1]), (float)(g - 2048), memory_order_relaxed, memory_scope_device);
  atomic_fetch_max_explicit(G(&out[2]), (float)(g - 2048), memory_order_relaxed, memory_scope_device);
  atomic_fetch_add_explicit(&l, 1.0f, memory_order_relaxed, memory_scope_work_group);
  barrier(CLK_LOCAL_MEM_FENCE);
  if (i == 0) atomic_fetch_add_explicit(G(&out[3]), atomic_load_explicit(&l, memory_order_relaxed, memory_scope_work_group), memory_order_relaxed, memory_scope_device);
}
