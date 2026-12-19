// half -> double conversion at run time (CTS Basic explicit_s2v half -> double2).
// clk -o -cl-std=CL3.0 -g 2 -l 2 -w 4: expected 00000000 3f2ab000 00000000 3f3ab000
#pragma OPENCL EXTENSION cl_khr_fp16 : enable
#pragma OPENCL EXTENSION cl_khr_fp64 : enable
kernel void k(global double *out) {
  ushort bits = (ushort)(0x0aac + get_global_id(0) * 0x400);
  double2 d = (double2)(as_half(bits));
  out[get_global_id(0)] = d.y;
}
