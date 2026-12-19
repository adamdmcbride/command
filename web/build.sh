#!/bin/bash
# Builds what a game's web page is made of into target/web: the engine as command.wasm, and stage.js with the parts of three.js it
# uses. The next cargo build puts them in ces. Needs Rust's wasm target, and bun.
set -euo pipefail
cd "$(dirname "$0")/.."
RUSTFLAGS="${WEB_RUSTFLAGS:-}" CARGO_PROFILE_RELEASE_STRIP=symbols CARGO_PROFILE_RELEASE_OPT_LEVEL=${WEB_OPT:-3} \
  nice cargo rustc -q --release --offline --lib --crate-type cdylib --target wasm32-unknown-unknown
mkdir -p target/web
put() { cmp -s "$1" "$2" || cp "$1" "$2"; } # one that is the same keeps its date, so ces is not built again
put target/wasm32-unknown-unknown/release/command.wasm target/web/command.wasm
nice bun build web/stage.js --outfile target/web/new.js --minify --target browser --external '*/command.js' --external '*/game.js' --external '*/powers.js' \
  --banner '/* Includes three.js, MIT licence, copyright 2010-2026 three.js authors */' >/dev/null
put target/web/new.js target/web/stage.js
rm target/web/new.js
