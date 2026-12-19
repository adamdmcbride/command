// Program-scope globals probe for clk (-g 64 -l 64). Kernels run in name order.
// a_inc:  arg0 = 69 2 0x40400000 64 0x40800000     (5 + 64 atomic increments, uninit += 2, arr[2] = 3.0f)
// b_read: arg0 = 69 2 (values persist across kernels of one program)
global int counter = 5;
global float arr[4] = { 1.0f, 2.0f, 3.0f, 4.0f };
global int uninit;
global int hits;
global float *global p_arr = &arr[3];   // pointer initializer: *p_arr = 4.0f = 0x40800000

kernel void a_inc(global int *out) {
  atomic_inc(&counter);
  if (get_global_id(0) == 0) uninit += 2;
  atomic_inc(&hits);
  barrier(CLK_GLOBAL_MEM_FENCE);
  if (get_global_id(0) == 0) { out[0] = counter; out[1] = uninit; out[2] = as_int(arr[2]); out[3] = hits; out[4] = as_int(*p_arr); }
}

kernel void b_read(global int *out) {
  if (get_global_id(0) == 0) { out[0] = counter; out[1] = uninit; }
}
