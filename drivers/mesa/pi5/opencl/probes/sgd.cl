// Supergroup diagnosis: per work-item local id, group id, local address and per-group counter (want 9 at -l 9).
__kernel void k(__global uint *o) {
  __local int t[4];
  size_t g = get_global_id(0);
  if (get_local_id(0) == 0) t[0] = 0;
  barrier(CLK_LOCAL_MEM_FENCE);
  atomic_inc(&t[0]);
  barrier(CLK_LOCAL_MEM_FENCE);
  o[g * 4 + 0] = get_local_id(0);
  o[g * 4 + 1] = get_group_id(0);
  o[g * 4 + 2] = (uint)(size_t)&t[0];
  o[g * 4 + 3] = t[0];
}
