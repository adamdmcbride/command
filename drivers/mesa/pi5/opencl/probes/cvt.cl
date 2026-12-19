// double -> float rtz and double -> half (vstore_half, round to nearest) at run time.
// clk -o -cl-std=CL3.0 -g 1 -l 1 -w 4
// expected: 3eaaaaaa (convert_float_rtz(1/3)) 00000000 (rtz of 1e-300) 3555 (vstore_half(1/3)) 3c01 (1+2^-10+2^-30 -> rte 0x3c01)
#pragma OPENCL EXTENSION cl_khr_fp64 : enable
kernel void k(global uint *out, global double *in) {
  double third = 1.0 / (3.0 + (double)get_global_id(0));
  double tiny = 1e-300 * (1.0 + (double)get_global_id(0));
  out[0] = as_uint(convert_float_rtz(third));
  out[1] = as_uint(convert_float_rtz(tiny));
  __private half h[2];
  vstore_half(third, 0, (__private half *)h);
  vstore_half(1.0 + 0x1p-10 + 0x1p-30 + (double)get_global_id(0), 1, (__private half *)h);
  out[2] = as_ushort(h[0]);
  out[3] = as_ushort(h[1]);
}
