/*
 * Copyright © 2014-2017 Broadcom
 *
 * Permission is hereby granted, free of charge, to any person obtaining a
 * copy of this software and associated documentation files (the "Software"),
 * to deal in the Software without restriction, including without limitation
 * the rights to use, copy, modify, merge, publish, distribute, sublicense,
 * and/or sell copies of the Software, and to permit persons to whom the
 * Software is furnished to do so, subject to the following conditions:
 *
 * The above copyright notice and this permission notice (including the next
 * paragraph) shall be included in all copies or substantial portions of the
 * Software.
 *
 * THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
 * IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
 * FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT.  IN NO EVENT SHALL
 * THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
 * LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING
 * FROM, OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS
 * IN THE SOFTWARE.
 */
        /* A discarded patch skips the control shader, including its
         * barriers. TSY synchronizes a whole supergroup, so don't pack
         * live and discarded workgroups into the same rendezvous.
         */
        const bool guarded_barrier = v3d->patches.guarded_control == info &&
                                     compute->base.has_control_barrier;
        uint32_t wgs_per_sg =
                v3d_csd_choose_workgroups_per_supergroup(
                        &v3d->screen->devinfo,
                        compute->can_use_supergroups && !guarded_barrier,
                        compute->base.has_control_barrier,
                        compute->base.threads,
                        num_wgs, wg_size);

        uint32_t batches_per_sg = DIV_ROUND_UP(wgs_per_sg * wg_size, 16);
        uint32_t whole_sgs = num_wgs / wgs_per_sg;
        uint32_t rem_wgs = num_wgs - whole_sgs * wgs_per_sg;
        uint32_t num_batches = batches_per_sg * whole_sgs +
                               DIV_ROUND_UP(rem_wgs * wg_size, 16);

        submit.cfg[3] |= (wgs_per_sg & 0xf) << V3D_CSD_CFG3_WGS_PER_SG_SHIFT;
        submit.cfg[3] |=
                (batches_per_sg - 1) << V3D_CSD_CFG3_BATCHES_PER_SG_M1_SHIFT;
        submit.cfg[3] |= (wg_size & 0xff) << V3D_CSD_CFG3_WG_SIZE_SHIFT;


        /* Number of batches the dispatch will invoke.
         * V3D 7.1.6 and later don't subtract 1 from the number of batches
         */
        if (v3d->screen->devinfo.ver < 71 ||
            (v3d->screen->devinfo.ver == 71 && v3d->screen->devinfo.rev < 6)) {
                submit.cfg[4] = num_batches - 1;
        } else {
                submit.cfg[4] = num_batches;
        }
