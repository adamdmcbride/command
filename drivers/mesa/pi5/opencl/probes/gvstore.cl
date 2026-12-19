// Generic Address Space builtin_functions vstore, local variant (CTS subcases 267..306)
// clk -g 64 -l 64 -w 1: 1 = pass, else 0x100 | first bad index | generic value << 16

__constant int to_copy_from_k_int3[] = { 0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16, 17, 18, 19, 20, 21, 22, 23, 24, 25, 26, 27, 28, 29, 30, 31, 32, 33, 34, 35, 36, 37, 38, 39, 40, 41, 42, 43, 44, 45, 46, 47, 48, 49, 50, 51, 52, 53, 54, 55, 56, 57, 58, 59, 60, 61, 62, 63, 64, 65, 66, 67, 68, 69, 70, 71, 72, 73, 74, 75, 76, 77, 78, 79, 80, 81, 82, 83, 84, 85, 86, 87, 88, 89, 90, 91, 92, 93, 94, 95, 96, 97, 98, 99 };
__kernel void k_int3(__global uint *results) {
    uint tid = get_global_id(0);
    __local int data_generic[100];
    for (int i = 0; i < sizeof(to_copy_from_k_int3) / sizeof(to_copy_from_k_int3[0]); i++)
        data_generic[i] = to_copy_from_k_int3[i];
    __local int data_reference[100];
    for (int i = 0; i < sizeof(to_copy_from_k_int3) / sizeof(to_copy_from_k_int3[0]); i++)
        data_reference[i] = to_copy_from_k_int3[i];
    int3 input = (int3)(1);
    int * ptr = data_generic;
    vstore3(input, 2, ptr);
    vstore3(input, 2, data_reference);
    work_group_barrier(CLK_LOCAL_MEM_FENCE);
    bool result = true;
    uint bad = 0;
    for (int i = 0; i < sizeof(data_generic) / sizeof(data_generic[0]); i++)
        if (data_generic[i] != data_reference[i]) { result = false; bad = i; }
    results[tid] = result ? 1 : (0x100 | bad | ((uint)data_generic[bad] << 16));
}

__constant uint to_copy_from_k_uint3[] = { 0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16, 17, 18, 19, 20, 21, 22, 23, 24, 25, 26, 27, 28, 29, 30, 31, 32, 33, 34, 35, 36, 37, 38, 39, 40, 41, 42, 43, 44, 45, 46, 47, 48, 49, 50, 51, 52, 53, 54, 55, 56, 57, 58, 59, 60, 61, 62, 63, 64, 65, 66, 67, 68, 69, 70, 71, 72, 73, 74, 75, 76, 77, 78, 79, 80, 81, 82, 83, 84, 85, 86, 87, 88, 89, 90, 91, 92, 93, 94, 95, 96, 97, 98, 99 };
__kernel void k_uint3(__global uint *results) {
    uint tid = get_global_id(0);
    __local uint data_generic[100];
    for (int i = 0; i < sizeof(to_copy_from_k_uint3) / sizeof(to_copy_from_k_uint3[0]); i++)
        data_generic[i] = to_copy_from_k_uint3[i];
    __local uint data_reference[100];
    for (int i = 0; i < sizeof(to_copy_from_k_uint3) / sizeof(to_copy_from_k_uint3[0]); i++)
        data_reference[i] = to_copy_from_k_uint3[i];
    uint3 input = (uint3)(1);
    uint * ptr = data_generic;
    vstore3(input, 2, ptr);
    vstore3(input, 2, data_reference);
    work_group_barrier(CLK_LOCAL_MEM_FENCE);
    bool result = true;
    uint bad = 0;
    for (int i = 0; i < sizeof(data_generic) / sizeof(data_generic[0]); i++)
        if (data_generic[i] != data_reference[i]) { result = false; bad = i; }
    results[tid] = result ? 1 : (0x100 | bad | ((uint)data_generic[bad] << 16));
}

__constant uint to_copy_from_k_uint2[] = { 0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16, 17, 18, 19, 20, 21, 22, 23, 24, 25, 26, 27, 28, 29, 30, 31, 32, 33, 34, 35, 36, 37, 38, 39, 40, 41, 42, 43, 44, 45, 46, 47, 48, 49, 50, 51, 52, 53, 54, 55, 56, 57, 58, 59, 60, 61, 62, 63, 64, 65, 66, 67, 68, 69, 70, 71, 72, 73, 74, 75, 76, 77, 78, 79, 80, 81, 82, 83, 84, 85, 86, 87, 88, 89, 90, 91, 92, 93, 94, 95, 96, 97, 98, 99 };
__kernel void k_uint2(__global uint *results) {
    uint tid = get_global_id(0);
    __local uint data_generic[100];
    for (int i = 0; i < sizeof(to_copy_from_k_uint2) / sizeof(to_copy_from_k_uint2[0]); i++)
        data_generic[i] = to_copy_from_k_uint2[i];
    __local uint data_reference[100];
    for (int i = 0; i < sizeof(to_copy_from_k_uint2) / sizeof(to_copy_from_k_uint2[0]); i++)
        data_reference[i] = to_copy_from_k_uint2[i];
    uint2 input = (uint2)(1);
    uint * ptr = data_generic;
    vstore2(input, 2, ptr);
    vstore2(input, 2, data_reference);
    work_group_barrier(CLK_LOCAL_MEM_FENCE);
    bool result = true;
    uint bad = 0;
    for (int i = 0; i < sizeof(data_generic) / sizeof(data_generic[0]); i++)
        if (data_generic[i] != data_reference[i]) { result = false; bad = i; }
    results[tid] = result ? 1 : (0x100 | bad | ((uint)data_generic[bad] << 16));
}

__constant long to_copy_from_k_long2[] = { 0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16, 17, 18, 19, 20, 21, 22, 23, 24, 25, 26, 27, 28, 29, 30, 31, 32, 33, 34, 35, 36, 37, 38, 39, 40, 41, 42, 43, 44, 45, 46, 47, 48, 49, 50, 51, 52, 53, 54, 55, 56, 57, 58, 59, 60, 61, 62, 63, 64, 65, 66, 67, 68, 69, 70, 71, 72, 73, 74, 75, 76, 77, 78, 79, 80, 81, 82, 83, 84, 85, 86, 87, 88, 89, 90, 91, 92, 93, 94, 95, 96, 97, 98, 99 };
__kernel void k_long2(__global uint *results) {
    uint tid = get_global_id(0);
    __local long data_generic[100];
    for (int i = 0; i < sizeof(to_copy_from_k_long2) / sizeof(to_copy_from_k_long2[0]); i++)
        data_generic[i] = to_copy_from_k_long2[i];
    __local long data_reference[100];
    for (int i = 0; i < sizeof(to_copy_from_k_long2) / sizeof(to_copy_from_k_long2[0]); i++)
        data_reference[i] = to_copy_from_k_long2[i];
    long2 input = (long2)(1);
    long * ptr = data_generic;
    vstore2(input, 2, ptr);
    vstore2(input, 2, data_reference);
    work_group_barrier(CLK_LOCAL_MEM_FENCE);
    bool result = true;
    uint bad = 0;
    for (int i = 0; i < sizeof(data_generic) / sizeof(data_generic[0]); i++)
        if (data_generic[i] != data_reference[i]) { result = false; bad = i; }
    results[tid] = result ? 1 : (0x100 | bad | ((uint)data_generic[bad] << 16));
}

__constant ulong to_copy_from_k_ulong2[] = { 0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16, 17, 18, 19, 20, 21, 22, 23, 24, 25, 26, 27, 28, 29, 30, 31, 32, 33, 34, 35, 36, 37, 38, 39, 40, 41, 42, 43, 44, 45, 46, 47, 48, 49, 50, 51, 52, 53, 54, 55, 56, 57, 58, 59, 60, 61, 62, 63, 64, 65, 66, 67, 68, 69, 70, 71, 72, 73, 74, 75, 76, 77, 78, 79, 80, 81, 82, 83, 84, 85, 86, 87, 88, 89, 90, 91, 92, 93, 94, 95, 96, 97, 98, 99 };
__kernel void k_ulong2(__global uint *results) {
    uint tid = get_global_id(0);
    __local ulong data_generic[100];
    for (int i = 0; i < sizeof(to_copy_from_k_ulong2) / sizeof(to_copy_from_k_ulong2[0]); i++)
        data_generic[i] = to_copy_from_k_ulong2[i];
    __local ulong data_reference[100];
    for (int i = 0; i < sizeof(to_copy_from_k_ulong2) / sizeof(to_copy_from_k_ulong2[0]); i++)
        data_reference[i] = to_copy_from_k_ulong2[i];
    ulong2 input = (ulong2)(1);
    ulong * ptr = data_generic;
    vstore2(input, 2, ptr);
    vstore2(input, 2, data_reference);
    work_group_barrier(CLK_LOCAL_MEM_FENCE);
    bool result = true;
    uint bad = 0;
    for (int i = 0; i < sizeof(data_generic) / sizeof(data_generic[0]); i++)
        if (data_generic[i] != data_reference[i]) { result = false; bad = i; }
    results[tid] = result ? 1 : (0x100 | bad | ((uint)data_generic[bad] << 16));
}
