__kernel void k(__global uint *o) {
  char4 c = (char4)(-5, 3, 100, -128);
  uchar4 u = convert_uchar4_sat_rte(c);
  ushort4 us = (ushort4)(300, 7, 65535, 1);
  uchar4 v = convert_uchar4_rte(us);
  short4 s = (short4)(-300, 7, 255, 256);
  uchar4 w = convert_uchar4_sat_rtz(s);
  o[0] = as_uint(u); o[1] = as_uint(v); o[2] = as_uint(w); o[3] = 0;
}
