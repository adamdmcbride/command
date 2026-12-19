// C11 "global atomic_int declared in program" shape (CTS c11_atomics): clk -o -cl-std=CL3.0 -g 64 -l 64 -w 3
// expected: 64 1 64  (the last thread to finish copies the program-scope atomic to out)
global volatile atomic_uint finishedThreads = ATOMIC_VAR_INIT(0);
global volatile atomic_int destMemory[2] = { 0, 0 };
kernel void k(global int *out) {
  atomic_fetch_add_explicit(&destMemory[0], 1, memory_order_relaxed, memory_scope_work_group);
  uint n = atomic_fetch_add_explicit(&finishedThreads, 1u, memory_order_acq_rel, memory_scope_device);
  if (n == get_global_size(0) - 1) {
    out[0] = atomic_load_explicit(&destMemory[0], memory_order_relaxed, memory_scope_work_group);
    out[1] = 1;
    out[2] = n + 1;
  }
}
