// Supergroup diagnosis 3 (all items, 4 output words): o[0] bad local reads, o[1] items whose
// local id / group id disagree with the global id, o[2] first bad global id + 1, o[3] its value.
__kernel void k(__global uint *o) {
  __local int loc[117];
  size_t l = get_local_id(0), n = get_local_size(0), g = get_group_id(0), gi = get_global_id(0);
  if (l != gi % n || g != gi / n) atomic_inc(&o[1]);
  for (int i = l; i < 117; i += n) loc[i] = g * 1000 + i;
  barrier(CLK_LOCAL_MEM_FENCE);
  for (int i = l; i < 117; i += n) {
    int v = loc[116 - i];
    if (v != (int)(g * 1000 + 116 - i)) {
      atomic_inc(&o[0]);
      if (atomic_cmpxchg(&o[2], 0u, (uint)gi + 1) == 0) o[3] = v;
    }
  }
}
