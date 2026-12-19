// printf volume probe: 16384 items x 5 chars of %c; count the 'q' characters printed (want 81920).
kernel void pf(global int *out) {
  for (int i = 0; i < 5; i++) printf("%c", 'q');
  if (get_global_id(0) == 0) out[0] = 1;
}
