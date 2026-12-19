/* rtbuild with a 3000-triangle BLAS: the LBVH build then needs several
 * Morton-sort workgroups, which wait on each other across the GPU. */
#define NT 1500
#include "rtbuild.c"
