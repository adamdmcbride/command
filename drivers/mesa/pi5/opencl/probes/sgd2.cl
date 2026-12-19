// Supergroup diagnosis 2: each group fills a 117-int __local array in a strided loop, barrier, then
// each item checks its reversed reads. Per item: lid, gid, bad reads, first bad value (gid*1000+i).
__kernel void k(__global uint *o) {
  __local int loc[117];
  size_t l = get_local_id(0), n = get_local_size(0), g = get_group_id(0), gi = get_global_id(0);
  for (int i = l; i < 117; i += n) loc[i] = g * 1000 + i;
  barrier(CLK_LOCAL_MEM_FENCE);
  uint bad = 0, first = 0xffffffff;
  for (int i = l; i < 117; i += n) {
    int v = loc[116 - i];
    if (v != (int)(g * 1000 + 116 - i)) { if (!bad) first = v; bad++; }
  }
  o[gi * 4 + 0] = l; o[gi * 4 + 1] = g; o[gi * 4 + 2] = bad; o[gi * 4 + 3] = first;
}
