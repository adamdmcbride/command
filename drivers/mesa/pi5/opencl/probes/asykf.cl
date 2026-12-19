__attribute__((reqd_work_group_size(9,1,1)))
kernel void ba(const global int *src, global int *dst, local int *loc, int per) {
  size_t l = get_local_id(0), n = get_local_size(0), g = get_group_id(0);
  for (int i = l; i < per; i += n) loc[i] = src[g * per + i];
  barrier(CLK_LOCAL_MEM_FENCE);
  for (int i = l; i < per; i += n) dst[g * per + i] = loc[per - 1 - i];
}
