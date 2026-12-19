#!/bin/bash
# Runs vkoverhead tests one at a time, so one crash does not hide the rest.
# usage: vko.sh <first> <last> (or VKO_TESTS="19 21 48") ; prints "idx name rate|CRASH rc" per test
VO=$HOME/claude-intel-perf/tools/vkoverhead; cd "$VO" || exit 1
mapfile -t names < <(./b64/vkoverhead -list -nocolor 2>/dev/null | sed -E 's/^ *([0-9]+), (.*)$/\1 \2/')
for t in ${VKO_TESTS:-$(seq "$1" "$2")}; do
  n=$(printf '%s\n' "${names[@]}" | awk -v t=$t '$1==t{print $2}')
  out=$(timeout 30 ./b64/vkoverhead -test $t -duration ${VKO_DUR:-1} -nocolor -output-only 2>/dev/null); rc=$?
  r=$(printf '%s\n' "$out" | grep -E '^ *[0-9]+ *$' | tail -1 | tr -d ' ')
  if [ $rc = 0 ] && [ -n "$r" ]; then echo "$t $n $r"; else echo "$t $n CRASH $rc"; fi
done
