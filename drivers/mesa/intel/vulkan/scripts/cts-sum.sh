#!/bin/bash
# cts-sum.sh VDIR NAME : status counts over all parts, crashed cases, failing cases
v=$HOME/claude-intel-vk/$1; n=$2
cat "$v"/cts-"$n".[0-9]*.qpa 2>/dev/null | awk '
  /^#beginTestCaseResult/ { c=$2 }
  /<Result StatusCode=/ { match($0, /StatusCode="[^"]*"/); s=substr($0, RSTART+12, RLENGTH-13); n[s]++; if (s!="Pass" && s!="NotSupported") bad[c]=s }
  END { for (s in n) printf "CTS %s %d\n", s, n[s]; for (c in bad) printf "BAD %s %s\n", bad[c], c }' | sort
sed 's/^/CRASH /' "$v/cts-$n.crashed" 2>/dev/null
