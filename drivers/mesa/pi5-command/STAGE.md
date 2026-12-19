# Command Pi V3DV private validation

**Live use remains on hold.** This tool has no transport or boot operation. It never selects a system driver. Work on trusted, quiescent local inputs only. Use an isolated ARM64 Linux builder with the target glibc for a loader trial. The Mac can inspect ELF files and test filesystem exchanges. Keep raw libraries and receipts outside Git.

Build with Rust 1.89 or later, Cargo, and the locked dependencies. ELF inspection uses /usr/bin/readelf on Linux or Homebrew LLVM at /opt/homebrew/opt/llvm/bin/llvm-readelf on Apple Silicon. The build operation also needs the existing Mesa, Meson, Ninja and Perfetto inputs. Keep upstream build tools separate from first-party logic.

```sh
export CARGO_TARGET_DIR=/absolute/private/build/command-v3dv
cargo build --release --locked --offline
tool="$CARGO_TARGET_DIR/release/command-v3dv"
"$tool" expat "$DRIVER"
"$tool" generated "$INPUT" "$REFERENCE" "$ELF_SHA256" "$JSON_SHA256"
"$tool" check "$INPUT" "$REFERENCE" "$ELF_SHA256" "$JSON_SHA256"
```

The last two commands are alternatives for different manifests. Use independently reviewed digests. The generated manifest is the exact 1.3.370 build document with SHA-256 e27a2212a1d5b3749c91fa64e953ae37179dd59064ef7ee59148bc7dd9bf017d. Check and trial require a separately generated, reviewed 1.4.370 document in the same byte format. Never relabel a driver. API qualification is separate.

- INPUT is an isolated prefix containing exactly `lib/libvulkan_broadcom.so` and `share/vulkan/icd.d/broadcom_icd.aarch64.json` in real directories. The absolute ICD path is interpreted relative to the intended /opt/command-os/mesa-command mount. The full Meson install also includes GL, GBM and tools and is deliberately refused. No extra files, directories, links or private Expat. Review those components separately.
- REFERENCE mirrors the 26 source paths in [providers.tsv](providers.tsv) and their direct basename symlinks under usr/lib. The table comes from the historical standalone v3 reference, report SHA-256 266408e1dd4ece7b77973892c7f11087cebc3c084d6375b4b8e989f98c715b02. The regular mesa27 display-info file supplies only the private .2 copy. Expat must resolve to libexpat.so.1.11.2. A changed cohort needs a new review. Never fill gaps from the build host.
- Static checks bind the AArch64 driver, its 12 reviewed XML imports, ICD entry, dynamic tables, SONAMEs, dependency set and strong symbol names including versions. This is an offline screen. It cannot model every relocation, interposition, late load, CPU tuning or Vulkan capability.

## Transaction

```sh
"$tool" trial "$INPUT" "$REFERENCE" "$ELF_SHA256" "$JSON_SHA256" "$SANDBOX"
```

SANDBOX must be a real private directory outside /opt (mode 0700) containing only an existing mesa-command directory. It represents a test installation. Do not use an installed root. Require exclusive ownership throughout. The advisory lock only coordinates cooperating writers. Run unprivileged, with reviewed ELF files and a trusted loader executable. Loader tracing can execute native code.

The tool checks inputs before copying and transfers three named files into a fresh exchange directory. It rechecks source, candidate and provider identity, requests eager loader diagnostics with a clean environment, and checks every mapped provider. It exchanges sibling directories atomically and repeats validation under the final path. Any returned postcheck failure exchanges them back. A successful run retains the previous directory at exchange. A refusal with an exchange directory preserves both trees for inspection. A second trial cannot overwrite either. On process death or a reported rollback failure, hold both directories and reconcile identities before proceeding. This is a namespace transaction. It does not guarantee power-loss recovery, switch running clients, or validate the host game environment.

## Regression

```sh
cargo test --release --offline --locked
STABLE_ICD="$STABLE" COMMAND_ICD="$A76" PROVIDER_ROOT="$REFERENCE" \
  cargo test --release --offline --locked -- --include-ignored --nocapture --test-threads=1
```

The extended suite needs the archived stable c1c8656e and Command 7c988390 drivers. The synthetic positive uses stable bytes with a test manifest and an injected probe. It cannot authorize that pairing. Require real native loader evidence for both paths and a fresh Command build before considering adoption. The unrelated stable driver is never a replacement.

For a separate argument and staging test, compile [build-tool.cpp](tests/build-tool.cpp)
as C++17 in a private temporary directory. Give it both names `meson` and
`ninja` there. Put that directory first on PATH **only for the test process**.
Pass absolute paths in `EVENTS` (a new log), `BUILT` (first ICD) and
`INSTALLED` (second ICD). Run `command-v3dv build` with an empty source
directory, fresh build and stage paths and a job count of 2.

The stable/stable pair must pass and record setup, build and install.
Command/stable must stop before install. Stable/Command must refuse the
staged copy. These stand-ins copy archived bytes without compiling Mesa.
Use the [diskless loader check](tests/loader/README.md) separately to
exercise resolution against the historical system libraries.

The Rust reader adapts the local 02f xml.rs study (SHA-256 b90825b0b1b474d73f207ed9bb8028a5472bd4bc82db4bd7cfa9c43e1cbd6d36). [RustCrypto SHA-2](https://github.com/RustCrypto/hashes) and [libc](https://github.com/rust-lang/libc) use MIT or Apache-2.0. GNU binutils and LLVM remain external tools.
