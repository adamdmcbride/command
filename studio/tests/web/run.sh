#!/bin/bash
# Whether the page's physics is the app's, bit for bit, in Chrome's engine (node) and Safari's (bun); and that the check can fail.
set -euo pipefail
cd "$(dirname "$0")/../.."
# a HOME of its own, thrown away after; only Rust's own tools are still the real one's
export CARGO_HOME=${CARGO_HOME:-$HOME/.cargo} RUSTUP_HOME=${RUSTUP_HOME:-$HOME/.rustup}
HOME=$(mktemp -d) && export HOME
trap 'rm -rf "$HOME"' EXIT
web/build.sh
nice cargo test -q --release --offline --test web >/dev/null
for BY in node bun; do
  command -v $BY >/dev/null || { echo "no $BY here: not checked in its engine"; continue; }
  nice $BY tests/web/same.mjs
  if WRONG=1 nice $BY tests/web/same.mjs >/dev/null; then echo "WEB_FAIL: one changed number went unnoticed"; exit 1; fi
done
nice $(command -v node || echo bun) tests/web/play.mjs
nice $(command -v node || echo bun) tests/web/far.mjs
echo WEB_PASS
