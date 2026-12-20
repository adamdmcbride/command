// SPDX-License-Identifier: MIT
bool command_can_pack_compute(const v3d_compute_prog_data *compute,
                              bool cl_kernel, bool guarded_control) {
    // TSY synchronizes a supergroup. OpenCL permits independent barriers
    // in different workgroups, and a discarded patch skips its barriers.
    // A residency cap alone does not isolate these rendezvous.
    return compute->can_use_supergroups &&
           !(compute->base.has_control_barrier && (cl_kernel || guarded_control));
}
