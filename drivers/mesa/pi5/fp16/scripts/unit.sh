# Sourced by fp16.sh after tests.sh (it may fill the build tmpfs).
# --- Mesa unit tests that touch this change: the QPU pack/unpack table and the NIR tests
if test "${UNIT:-1}" = 1; then
 (cd "$z"; meson configure mc-build-pf 2>/dev/null | grep -E "^ *build-tests " | head -1) > "$log/unit.opts" || :
 echo "UNIT build-tests was: $(cat "$log/unit.opts" | tr -s " ")" >&3
 if (cd "$z" && meson configure -Dbuild-tests=true mc-build-pf > "$log/unit.cfg" 2>&1 && nice -n15 ninja -C mc-build-pf -j6 > "$log/unit.build" 2>&1); then
  (cd "$z" && timeout 1200 meson test -C mc-build-pf --no-rebuild --print-errorlogs --suite broadcom --suite compiler --suite nir > "$log/unit.test" 2>&1) || :
  grep -E "^(Ok|Expected Fail|Fail|Unexpected Pass|Skipped|Timeout):" "$log/unit.test" | tr -s " " | tr "\n" " " | sed "s/^/UNIT /" >&3; echo >&3
  grep -E " (FAIL|TIMEOUT) " "$log/unit.test" | head -20 >&3 || :
 else echo "UNIT build failed: $(grep -E "error|ERROR" "$log/unit.cfg" "$log/unit.build" | head -5 | cut -c1-300 | tr "\n" " ")" >&3; fi
fi
