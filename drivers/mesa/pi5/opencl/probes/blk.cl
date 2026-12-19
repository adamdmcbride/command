// Program-scope blocks (CTS device_execution execute_block): clk -o -cl-std=CL2.0 -k NAME -g 8 -l 8 -w 8
// every kernel writes 0 for each work-item when right
constant int globalVar = 7;
int (^__constant globalBlock)(int) = ^int(int num) { return globalVar * num * (1 + get_global_id(0)); };
kernel void block_global_scope(__global int *res) {
  size_t tid = get_global_id(0);
  res[tid] = -1;
  res[tid] = globalBlock(3) - 21 * (tid + 1);
}
int __constant globalVar1 = 7;
int __constant globalVar2 = 11;
int __constant globalVar3 = 13;
int (^__constant globalBlock2)(int) = ^int(int num) { return globalVar1 * num; };
kernel void block_access_program_data(__global int *res) {
  int (^kernelBlock)(int) = ^int(int num) { return globalVar2 * num; };
  size_t tid = get_global_id(0);
  res[tid] = tid + 1;
  res[tid] = globalBlock2(res[tid]);
  res[tid] = kernelBlock(res[tid]);
  res[tid] = ^(int num) { return globalVar3 * num; }(res[tid]) - (7 * 11 * 13) * (tid + 1);
}
typedef int (^block1_t)(float, int);
constant block1_t b1 = ^(float fi, int ii) { return (int)(ii + fi); };
typedef int (^block2_t)(float, int);
constant block2_t b2 = ^(float fi, int ii) { return (int)(ii + fi); };
typedef float (^block3_t)(int, int);
constant block3_t b3 = ^(int i1, int i2) { return (float)(i1 + i2); };
typedef int (^block4_t)(float, float);
kernel void block_typedef_mltpl_g(__global int *res) {
  size_t tid = get_global_id(0);
  res[tid] = -1;
  block4_t b4 = ^(float f1, float f2) { return (int)(f1 + f2); };
  res[tid] = b1(1.1, b2(1.1, 1)) - b4(b3(1, 1), 1.1);
}
