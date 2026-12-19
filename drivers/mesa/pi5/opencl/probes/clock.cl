// cl_khr_kernel_clock on the GPU: every invocation reads the device, work-group and sub-group
// clocks in order; arg0[i] is 0 when the four reads increase, 1 otherwise.
#pragma OPENCL EXTENSION cl_khr_kernel_clock : enable
kernel void clocks(global uint *out)
{
    size_t i = get_global_id(0);
    ulong a = clock_read_device();
    ulong b = clock_read_work_group();
    ulong c = clock_read_sub_group();
    uint2 d = clock_read_hilo_device();
    ulong dd = ((ulong)d.y << 32) | d.x;
    out[i] = (a < b && b < c && c < dd) ? 0 : 1;
}
