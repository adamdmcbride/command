// cl_khr_work_group_uniform_arithmetic: clk -o -cl-std=CL3.0 -g 128 -l 64 -w 10
// Each group of 64: x = lid+1 (1..64) for and/or/xor/logical, and y = 1 + (lid==3) for mul.
// Group 1 writes out[0..9]; expected: 2 3 1 63 64 0 1 0 2 0
//   reduce_mul(y)=2, scan_incl_mul(y) at lid 5 = 2, ... see host comment per slot
kernel void k(global int *out) {
  int lid = get_local_id(0);
  int x = lid + 1;
  int y = 1 + (lid == 3);
  int r0 = work_group_reduce_mul(y);                 // 2
  int r1 = work_group_reduce_or(x) & 3;              // 127 & 3 = 3
  int r2 = work_group_reduce_and(x | 1);             // 1
  int r3 = work_group_scan_inclusive_or(x);          // at lid 62: 1..63 or = 63
  int r4 = work_group_reduce_xor(x) ^ 0;             // xor 1..64 = 64
  int r5 = work_group_reduce_logical_and(x < 64);    // 0
  int r6 = work_group_reduce_logical_or(x == 64);    // 1
  int r7 = work_group_scan_exclusive_logical_xor(x == 1); // at lid 0: identity 0
  float f = work_group_reduce_mul(lid == 7 ? 2.0f : 1.0f);  // 2
  long l = work_group_scan_exclusive_mul((long)y);   // at lid 0: 1? (exclusive identity 1) -> report lid 0 value - 1 = 0
  if (get_group_id(0) == 1) {
    if (lid == 62) out[3] = r3;
    if (lid == 0) { out[0] = r0; out[1] = r1; out[2] = r2; out[4] = r4; out[5] = r5; out[6] = r6; out[7] = r7; out[8] = (int)f; out[9] = (int)(l - 1); }
  }
}
