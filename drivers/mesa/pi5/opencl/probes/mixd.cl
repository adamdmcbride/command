#pragma OPENCL EXTENSION cl_khr_fp64 : enable
__kernel void k(__global uint *o) {
  double a = 1.0 + get_global_id(0), b = 3.0, t = 0.25;
  double r = mix(a, b, t);
  float f = (float)r;
  o[0] = as_uint(f); o[1] = 0; o[2] = 0; o[3] = 0;
}
