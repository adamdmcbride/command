#!/bin/bash
# Makes the folder of compiler wrappers that build for a Raspberry Pi 5 (Linux arm64, glibc 2.41, Cortex-A76) with Zig's clang, from any Mac:
#   pi-wrappers.sh FOLDER [PYTHON]     PYTHON has `pip install ziglang` (python3 -m ziglang), else the one on the PATH
# Leaves clang, clang++, ar, ranlib and pkg-config there. kit.sh (PI_CLANG=FOLDER) and ../build.sh pi use it. The Pi's own libraries are
# not needed: Godot loads X11, ALSA and the rest when it runs, and pkg-config says there are none to link.
set -euo pipefail
CPU=${3:-cortex_a76-ccpp}
[[ $CPU == cortex_a76-ccpp || $CPU == generic ]] || exit 2
DIR=${1:?the folder to make}; PY=${2:-python3}
"$PY" -m ziglang version >/dev/null || { echo "$PY has no ziglang: pip install ziglang" >&2; exit 1; }
PY=$(command -v "$PY")
mkdir -p "$DIR"
for TOOL in cc c++; do
  NAME=clang; [[ $TOOL == c++ ]] && NAME=clang++
  cat > "$DIR/$NAME" <<SH
#!/bin/bash
a=(); for x in "\$@"; do case "\$x" in -latomic|-l:libatomic.a|-fuse-ld=*|-static-libgcc|-static-libstdc++|--target=*) ;; *) a+=("\$x");; esac; done
exec "$PY" -m ziglang $TOOL -target aarch64-linux-gnu.2.41 -mcpu=$CPU -fno-sanitize=all "\${a[@]}"
SH
done
for TOOL in ar ranlib; do
  printf '#!/bin/bash\nexec "%s" -m ziglang %s "$@"\n' "$PY" "$TOOL" > "$DIR/$TOOL"
done
printf '#!/bin/bash\n[ "$1" = --version ] && echo 2.0 && exit 0; exit 1\n' > "$DIR/pkg-config"
chmod +x "$DIR"/*
