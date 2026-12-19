// Blocks created in a loop capture the loop variable by value (CTS block_typedef_loop).
// clk -o -cl-std=CL2.0 -g 8 -l 8 -w 4: expected 0 5 6 0
kernel void k(global int *res) {
  int sum = -1;
  for (int i = 0; i < 3; i++) {
    typedef int (^block_t)(void);
    const block_t kernelBlock = ^() { return i + 1; };
    sum += kernelBlock();
  }
  int s2 = 0;
  for (int i = 0; i < 3; i++) {
    int (^b2)(int) = ^(int x) { return x + i; };
    s2 += b2(1);
  }
  size_t tid = get_global_id(0);
  if (tid == 0) { res[0] = sum - 5; res[1] = sum; res[2] = s2; res[3] = 0; }
}
