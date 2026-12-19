// CTS device_execution enqueue_1D_wg_size_single (level 1): the parent runs with gws=lws=64.
// clk -g 64 -l 64 -s 1: arg0 res, level 1, maxGlobalWorkSize 1, rnd zeroed -> ls 1.
void block_fn(int level, int maxGlobalWorkSize, __global int* rnd, __global int* res)
{
  size_t tidX = get_global_id(0);
  queue_t def_q = get_default_queue();
  if(--level < 0) return;
  void (^kernelBlock)(void) = ^{ block_fn(level, maxGlobalWorkSize, rnd, res); };
  uint wg = get_kernel_work_group_size(kernelBlock);
  const size_t gs = 64 * 64 * 64;
  size_t ls = rnd[tidX % maxGlobalWorkSize] % wg % gs;
  ls = ls? ls: 1;
  ndrange_t ndrange = ndrange_1D(gs, ls);
  if(tidX == 0)
  {
    atomic_inc(&res[tidX % maxGlobalWorkSize]);
    int enq_res = enqueue_kernel(def_q, CLK_ENQUEUE_FLAGS_WAIT_KERNEL, ndrange, kernelBlock);
    if(enq_res != CLK_SUCCESS) { res[tidX % maxGlobalWorkSize] = -1; return; }
  }
}
kernel void enqueue_1D_wg_size_single(__global int* res, int level, int maxGlobalWorkSize, __global int* rnd)
{
  block_fn(level, maxGlobalWorkSize, rnd, res);
}
