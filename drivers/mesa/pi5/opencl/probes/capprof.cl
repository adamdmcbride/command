// capture_event_profiling_info after the event's command finished (CTS enqueue_block profiling).
// clk -o -cl-std=CL2.0 -g 4 -l 4 -w 4: expected 0 0 0 0
global ulong value[8] = {0};
void block_fn(size_t tid, global int *res) { res[tid] = -2; }
void check_res(size_t tid, const ulong *v, global int *res) {
  res[tid] = (v[tid*2] > 0 && v[tid*2+1] > 0) ? 0 : -4;
}
kernel void k(global int *res) {
  size_t tid = get_global_id(0);
  clk_event_t user_evt = create_user_event();
  res[tid] = -1;
  queue_t q = get_default_queue();
  ndrange_t nd = ndrange_1D(1);
  clk_event_t e1, e2;
  void (^kb)(void) = ^{ block_fn(tid, res); };
  if (enqueue_kernel(q, CLK_ENQUEUE_FLAGS_NO_WAIT, nd, 1, &user_evt, &e1, kb) != CLK_SUCCESS) { res[tid] = -1; return; }
  capture_event_profiling_info(e1, CLK_PROFILING_COMMAND_EXEC_TIME, &value[tid*2]);
  set_user_event_status(user_evt, CL_COMPLETE);
  void (^cb)(void) = ^{ check_res(tid, value, res); };
  if (enqueue_kernel(q, CLK_ENQUEUE_FLAGS_NO_WAIT, nd, 1, &e1, &e2, cb) != CLK_SUCCESS) { res[tid] = -3; return; }
  release_event(user_evt); release_event(e1); release_event(e2);
}
