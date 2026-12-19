#pragma OPENCL EXTENSION cl_khr_extended_async_copies : enable
#pragma OPENCL EXTENSION cl_khr_async_work_group_copy_fence : enable
kernel void k(global const float *src, global float *dst, local float *l)
{
    event_t e = async_work_group_copy_2D2D(l, 0, src, get_group_id(0) * 40, sizeof(float), 8, 4, 10, 8, 0);
    async_work_group_copy_fence(CLK_LOCAL_MEM_FENCE);
    e = async_work_group_copy_3D3D(dst, get_group_id(0) * 64, l, 0, sizeof(float), 8, 2, 2, 8, 16, 8, 16, e);
    wait_group_events(1, &e);
}
