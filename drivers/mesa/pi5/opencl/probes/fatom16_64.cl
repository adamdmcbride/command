#pragma OPENCL EXTENSION cl_khr_fp16 : enable
#pragma OPENCL EXTENSION cl_khr_fp64 : enable
kernel void k(global atomic_half *gh, global atomic_double *gd, global half *oh, global double *od)
{
    local atomic_half lh;
    local atomic_double ld;
    if (get_local_id(0) == 0) {
        atomic_store_explicit(&lh, (half)0, memory_order_relaxed, memory_scope_work_group);
        atomic_store_explicit(&ld, 0.0, memory_order_relaxed, memory_scope_work_group);
    }
    work_group_barrier(CLK_LOCAL_MEM_FENCE);
    half a = atomic_fetch_add_explicit(gh, (half)1, memory_order_relaxed, memory_scope_device);
    half b = atomic_fetch_min_explicit(gh + 1, (half)get_global_id(0), memory_order_relaxed, memory_scope_device);
    half c = atomic_fetch_max_explicit(gh + 2, (half)get_global_id(0), memory_order_relaxed, memory_scope_device);
    double d = atomic_fetch_add_explicit(gd, 0.5, memory_order_relaxed, memory_scope_device);
    double e = atomic_fetch_min_explicit(gd + 1, (double)get_global_id(0), memory_order_relaxed, memory_scope_device);
    double f = atomic_fetch_max_explicit(gd + 2, (double)get_global_id(0), memory_order_relaxed, memory_scope_device);
    atomic_fetch_add_explicit(&lh, (half)1, memory_order_relaxed, memory_scope_work_group);
    atomic_fetch_add_explicit(&ld, 1.0, memory_order_relaxed, memory_scope_work_group);
    work_group_barrier(CLK_LOCAL_MEM_FENCE);
    size_t i = get_global_id(0);
    oh[i] = a + b + c + atomic_load_explicit(&lh, memory_order_relaxed, memory_scope_work_group);
    od[i] = d + e + f + atomic_load_explicit(&ld, memory_order_relaxed, memory_scope_work_group);
}
