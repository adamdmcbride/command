#!/bin/bash
# Mesa register-allocator checks for patches 0057/0058, run in the Lima guest against a Mesa
# tree that has the series applied:   ra-tests.sh MESA_TREE [ROUNDS]
#   ra_stress: random graphs (add, reset, re-add, new nodes, spill choice, allocate) under
#              ASan/UBSan; every list is checked against the bit matrix and q_total after
#              every step.
#   ra_big:    node indices past 92,682 (n*(n-1)/2 > 2^32); fails with a 32-bit bit index.
# Prints one PASS/FAIL line per test; exit status is non-zero on any failure.
set -u
tree=${1:?mesa tree} rounds=${2:-3000}
here=$(cd "$(dirname "$0")/../tests" && pwd)
out=$(mktemp -d /tmp/ratests.XXXXXX); trap 'rm -rf "$out"' EXIT
cflags=(-std=gnu11 -DHAVE_PTHREAD -DHAVE_TIMESPEC_GET -DHAVE_STRUCT_TIMESPEC
        -DUTIL_ARCH_LITTLE_ENDIAN=1 -DUTIL_ARCH_BIG_ENDIAN=0 -D_GNU_SOURCE
        -I "$tree/src" -I "$tree/include" -I "$tree/src/util")
srcs=("$here/ra_stub.c" "$tree/src/util/register_allocate.c" "$tree/src/util/ralloc.c"
      "$tree/src/util/blob.c")
rc=0
gcc -O1 -g -fsanitize=address,undefined "${cflags[@]}" "$here/ra_stress.c" "${srcs[@]}" \
    -o "$out/ra_stress" -lpthread || exit 2
ASAN_OPTIONS=detect_leaks=0 "$out/ra_stress" "$rounds" | tail -1 | sed 's/^/ra_stress: /' |
    tee "$out/s"; grep -q PASS "$out/s" || rc=1
gcc -O2 "${cflags[@]}" "$here/ra_big.c" "${srcs[@]}" -o "$out/ra_big" -lpthread || exit 2
"$out/ra_big" | tail -1 | sed 's/^/ra_big: /' | tee "$out/b"; grep -q PASS "$out/b" || rc=1
exit $rc
