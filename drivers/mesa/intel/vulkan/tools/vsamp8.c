/* Control for bsamp: the same vertex/compute sampling with 8 samplers (sampler table, no
 * bindless handles).   vsamp8 ICD SPV_DIR */
#define N 8
#define VS "vsamp8.vert"
#define CS "vsamp8.comp"
#define NAME "vsamp8"
#include "bsamp.c"
