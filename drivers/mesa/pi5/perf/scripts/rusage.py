#!/usr/bin/env python3
# rusage.py LOG CMD...: run CMD with stdout+stderr to LOG; print rc and the child's CPU time.
import resource, subprocess, sys
with open(sys.argv[1], "w") as log:
    rc = subprocess.call(sys.argv[2:], stdout=log, stderr=subprocess.STDOUT, stdin=subprocess.DEVNULL)
r = resource.getrusage(resource.RUSAGE_CHILDREN)
print(f"rc={rc} user_s={r.ru_utime:.2f} sys_s={r.ru_stime:.2f} maxrss_MB={r.ru_maxrss/1024:.0f}")
