#!/bin/bash
# M5 and Pi use Claude's shared lab layout. Keep one waiter for the two builds.
set -euo pipefail
lab=Developer/command-build/pi-driver/codex-v3dv
pin=command-build/pi_driver/codex-v3dv
failed=0
for draft in local-read resource-index; do
    (
        ssh m5 bash -s -- "$lab" "$draft" <<'REMOTE'
set -euo pipefail
cd "$1"
for ((i=0;i<480;i++)); do
    if [[ -f "$2-crt.sha256" ]]; then
        shasum -a256 -c "$2-crt.sha256" >&2
        tar -czf - "$2-crt.so" "$2-crt.sha256"
        exit
    fi
    if grep -E 'FAILED:|^error:|: ERROR:' drafts.log 2>/dev/null >&2; then exit 1; fi
    sleep 5
done
exit 2
REMOTE
    ) | ssh pi5 "cd $pin && tar -xzf -"
    set +e
    ssh pi5 "cd $pin && ulimit -c 0 && python3 check-draft-on-pi.py $draft"
    status=$?
    set -e
    echo "DRAFT_RESULT $draft $status"
    if ((status != 0)); then failed=1; fi
done
exit "$failed"
