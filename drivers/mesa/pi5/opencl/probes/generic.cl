// OpenCL generic address space probe for clk (-o -cl-std=CL3.0 -g 256 -l 32 -w 5).
// Expected arg0: 0 0x1234 256 128 128  (0 = no wrong checks, 256 items, 128 global / 128 local atomics)
int bump(int *p, int v) { *p += v; return *p; }
int kind(int *p) { return (to_global(p) ? 1 : 0) | (to_local(p) ? 2 : 0) | (to_private(p) ? 4 : 0); }
int sum4(const int *p) { return p[0] + p[1] + p[2] + p[3]; }

kernel void gen(global int *out) {
  local int l[64];
  local atomic_int la;
  int priv[8];
  int i = get_local_id(0), g = get_global_id(0);
  for (int k = 0; k < 8; k++) priv[k] = g * 8 + k;
  l[i] = g;
  if (i == 0) atomic_init(&la, 0);
  barrier(CLK_LOCAL_MEM_FENCE | CLK_GLOBAL_MEM_FENCE);
  int bad = 0;
  bad += bump(&out[1024 + g], g) != g;                       // global through generic
  int base = g - (i & 3);
  bad += sum4(&l[i & ~3]) != 4 * base + 6;                   // local through generic
  int idx = (g & 1) ? (g & 7) : ((g + 1) & 7);
  int *pp = (g & 1) ? &priv[g & 7] : &priv[(g + 1) & 7];     // private, run-time index
  bad += bump(pp, 1000) != g * 8 + idx + 1000;
  bad += priv[idx] != g * 8 + idx + 1000;
  bad += kind(&out[0]) != 1;
  bad += kind(&l[i]) != 2;
  bad += kind(&priv[3]) != 4;
  int *q = (g & 2) ? (int *)&l[i] : (int *)&out[1024 + g];  // local or global at run time
  bad += kind(q) != ((g & 2) ? 2 : 1);
  bad += *q != g;
  bad += get_fence(q) != ((g & 2) ? CLK_LOCAL_MEM_FENCE : CLK_GLOBAL_MEM_FENCE);
  volatile atomic_int *ap = (g & 4) ? &la : (volatile atomic_int *)&out[3];
  atomic_fetch_add(ap, 1);                                   // generic atomics
  barrier(CLK_LOCAL_MEM_FENCE | CLK_GLOBAL_MEM_FENCE);
  if (i == 0) atomic_add(&out[4], atomic_load(&la));
  atomic_add(&out[0], bad);
  if (g == 0) out[1] = 0x1234;
  atomic_inc(&out[2]);
}
