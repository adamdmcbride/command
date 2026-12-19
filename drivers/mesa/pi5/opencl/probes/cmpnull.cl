__kernel void testKernel(__global uint *results) {
    uint tid = get_global_id(0);
    int *ptr = NULL;
    __local int *lptr = NULL;
    results[tid] = (ptr == lptr);
}
