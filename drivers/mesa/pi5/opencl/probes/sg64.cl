kernel void red(global ulong *o) { ulong v = get_global_id(0) + 0x100000000ul; o[get_global_id(0)] = sub_group_reduce_add(v); }
kernel void scan_inc(global long *o) { long v = get_global_id(0) - 5; o[get_global_id(0)] = sub_group_scan_inclusive_max(v); }
kernel void scan_exc(global ulong *o) { ulong v = get_global_id(0) * 0x10000001ul; o[get_global_id(0)] = sub_group_scan_exclusive_add(v); }
kernel void bcast(global ulong *o) { ulong v = get_global_id(0) * 0x100000001ul; o[get_global_id(0)] = sub_group_broadcast(v, 3); }
kernel void rmin(global long *o) { long v = 7 - (long)get_global_id(0); o[get_global_id(0)] = sub_group_reduce_min(v); }
#pragma OPENCL EXTENSION cl_khr_fp64 : enable
kernel void bcastd(global double *o) { double v = get_global_id(0) * 0.5; o[get_global_id(0)] = sub_group_broadcast(v, 5); }
kernel void first(global ulong *o) { ulong v = get_global_id(0) * 0x100000003ul; o[get_global_id(0)] = sub_group_broadcast_first(v); }
kernel void alleq(global int *o) { long v = get_global_id(0) < 16 ? 0x100000000l : 0; o[get_global_id(0)] = sub_group_non_uniform_all_equal(v); }
kernel void alleqd(global int *o) { double v = get_global_id(0) & 1 ? -0.0 : 0.0; o[get_global_id(0)] = sub_group_non_uniform_all_equal(v); }
kernel void shufl(global ulong *o) { ulong v = get_global_id(0) * 0x100000001ul; o[get_global_id(0)] = sub_group_shuffle_xor(v, 1u); }
kernel void bcastc(global uchar *o) { uchar v = get_global_id(0) * 3; o[get_global_id(0)] = sub_group_broadcast(v, 2); }
kernel void bcasts(global short *o) { short v = -get_global_id(0) * 3; o[get_global_id(0)] = sub_group_broadcast(v, 7); }
kernel void scanc(global char *o) { char v = get_global_id(0); o[get_global_id(0)] = sub_group_scan_inclusive_add(v); }
