// 1D non-uniform check for clk: -g 100 -l 32 -w 8. Item 99 (last group, local size 4) writes
// gid, local size, enqueued local size, group id, num groups, local id, linear ids.
kernel void nu1(global uint *out) {
  if (get_global_id(0) == 99) {
    out[0] = get_global_id(0); out[1] = get_local_size(0); out[2] = get_enqueued_local_size(0);
    out[3] = get_group_id(0); out[4] = get_num_groups(0); out[5] = get_local_id(0);
    out[6] = get_global_linear_id(); out[7] = get_local_linear_id();
  }
}
