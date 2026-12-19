kernel void wgf(global const int *in, global long *out) {
  size_t g = get_global_id(0); int v = in[g]; global long *o = out + g * 4;
  o[0] = work_group_reduce_add(v); o[1] = work_group_scan_inclusive_add(v);
  o[2] = work_group_broadcast(v, get_local_size(0) / 2); o[3] = work_group_any(v == 77);
}
