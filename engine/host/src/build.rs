//! Build a target, then verify the bytes that its launcher will select.
use crate::{cpu_import as cpu, plan, sha};
use serde_json::{json, Value};
use std::{
    env, fs, io,
    path::{Path, PathBuf},
    process::Command,
};

pub fn command(tool: impl AsRef<std::ffi::OsStr>, studio: &Path, out: &Path) -> Command {
    let mut cmd = Command::new(tool);
    cmd.current_dir(studio)
        .env("COMMAND_KITS", out)
        .env("CARGO_TARGET_DIR", studio.join("target"));
    for name in [
        "RUSTFLAGS",
        "CARGO_ENCODED_RUSTFLAGS",
        "CXXFLAGS",
        "CFLAGS",
        "STUDIO_OUT",
        "STUDIO_CPU_FLAGS",
        "COMMAND_ENGINE",
    ] {
        cmd.env_remove(name);
    }
    for (name, _) in env::vars_os() {
        if name.to_string_lossy().starts_with("CES_SHA_") {
            cmd.env_remove(name);
        }
    }
    cmd
}
fn run(cmd: &mut Command) -> io::Result<()> {
    let result = cmd.status()?;
    if !result.success() {
        return Err(io::Error::other(format!(
            "{:?} returned {result}",
            cmd.get_program()
        )));
    }
    Ok(())
}
fn copy(source: &Path, dest: &Path) -> io::Result<()> {
    if dest.try_exists()? || !source.symlink_metadata()?.is_file() {
        return Err(io::Error::other("invalid kit copy"));
    }
    if cfg!(target_os = "macos") {
        run(Command::new("/bin/cp").arg("-c").arg(source).arg(dest))
    } else {
        fs::copy(source, dest).map(|_| ())
    }
}
pub(super) fn dozen_pin(name: &str) -> io::Result<&'static str> {
    let prefix = format!("static constexpr const char *{name}_sha = \"");
    let mut pins = include_str!("../../windows_dozen.h")
        .lines()
        .filter_map(|line| line.strip_prefix(&prefix)?.strip_suffix("\";"));
    match (pins.next(), pins.next()) {
        (Some(pin), None)
            if pin.len() == 64
                && pin
                    .bytes()
                    .all(|b| b.is_ascii_hexdigit() && !b.is_ascii_uppercase()) =>
        {
            Ok(pin)
        }
        _ => Err(io::Error::other("missing or ambiguous Dozen digest")),
    }
}

#[test]
fn uses_both_native_pins() {
    assert_ne!(dozen_pin("manifest").unwrap(), dozen_pin("driver").unwrap());
    assert!(dozen_pin("unknown").is_err());
}

fn dozen(folder: &Path, programs: &[PathBuf], src: &Path) -> io::Result<Value> {
    let pins = [
        ("dzn_icd.json", dozen_pin("manifest")?),
        ("vulkan_dzn.dll", dozen_pin("driver")?),
    ];
    if folder.join("dzn").symlink_metadata().is_ok() {
        return Err(io::Error::other(
            "refusing to replace a staged graphics kit",
        ));
    }
    if programs.is_empty() || !src.symlink_metadata()?.is_dir() {
        return Err(io::Error::other("missing Dozen inputs"));
    }
    for exe in programs {
        let data = fs::read(exe)?;
        for value in ["CES_DOZEN_V1 refused:", pins[0].1, pins[1].1] {
            if !data.windows(value.len()).any(|s| s == value.as_bytes()) {
                return Err(io::Error::other("unverified Dozen bootstrap"));
            }
        }
    }
    let tmp = folder.join("dzn.new");
    fs::create_dir(&tmp)?;
    let mut result = json!({});
    for (name, pin) in pins {
        let dest = tmp.join(name);
        copy(&src.join(name), &dest)?;
        if sha(&dest)? != pin {
            return Err(io::Error::other(format!("wrong {name}")));
        }
        result[name] = json!(pin);
    }
    fs::rename(tmp, folder.join("dzn"))?;
    Ok(result)
}

pub struct Build<'a> {
    pub studio: &'a Path,
    pub out: &'a Path,
    pub kit: &'a Path,
}
impl Build<'_> {
    fn compile(
        &self,
        target: &str,
        role: &str,
        triple: &str,
        entry: &mut Value,
        leaf: &str,
    ) -> io::Result<PathBuf> {
        let kit = plan::kit(self.kit, target, role);
        entry["kit"] = json!(kit);
        entry["kit_sha256"] = json!(sha(&kit)?);
        let base = self.studio.join("target");
        fs::create_dir_all(&base)?;
        let work = base.join(format!("build-{target}-{role}-{}", std::process::id()));
        fs::create_dir(&work)?;
        let (cxx, rust) = cpu::flags(target, role).unwrap_or(("", ""));
        let mut cmd = command("bash", self.studio, self.out);
        let mut root = self.kit.as_os_str().to_owned();
        if target == "mac-intel" {
            root.push("-intel");
        }
        cmd.env("STUDIO_OUT", work.strip_prefix(self.studio).unwrap())
            .env("STUDIO_TRIPLE", triple)
            .env(
                "STUDIO_MAC_ARCH",
                if target == "mac-intel" {
                    "x86_64"
                } else {
                    "arm64"
                },
            )
            .env("STUDIO_CPU_FLAGS", cxx);
        if target == "pi" {
            let wrappers = work.join("wrappers");
            cmd.env("STUDIO_CPU_FLAGS", "").env("PI_CLANG", &wrappers);
            if role == "portable" {
                root.push("-portable")
            }
            run(command("bash", self.studio, self.out)
                .arg("engine/pi-wrappers.sh")
                .arg(&wrappers)
                .arg(env::var_os("PI_PYTHON").unwrap_or_else(|| "python3".into()))
                .arg(if role == "portable" {
                    "generic"
                } else {
                    "cortex_a76-ccpp"
                }))?;
        }
        cmd.env("KIT", root).env(
            format!(
                "CARGO_TARGET_{}_RUSTFLAGS",
                triple.replace('-', "_").to_uppercase()
            ),
            rust,
        );
        run(cmd
            .arg("build.sh")
            .arg(if target == "mac-intel" { "mac" } else { target }))?;
        if Some(sha(&kit)?.as_str()) != entry["kit_sha256"].as_str() {
            return Err(io::Error::other("engine kit changed"));
        }
        Ok(work.join(leaf))
    }
    fn discard_work(&self, target: &str, role: &str, program: &Path) -> io::Result<()> {
        let work = self
            .studio
            .join("target")
            .join(format!("build-{target}-{role}-{}", std::process::id()));
        if program.parent() != Some(&work) {
            return Err(io::Error::other("unexpected source output"));
        }
        fs::remove_dir_all(work)
    }

    pub fn target(&self, target: &str, triple: &str, row: &mut Value) -> io::Result<()> {
        let folder = self.out.join(target);
        let win = target == "windows";
        let ext = if win { ".exe" } else { "" };
        let leaf = format!("game{ext}");
        let exe = folder.join(&leaf);
        let mut launcher = command("rustc", self.studio, self.out);
        let mut markers = String::new();
        let mut programs = Vec::new();
        for &role in plan::roles(target) {
            let Some(entry) = row["variants"].get_mut(role) else {
                continue;
            };
            let Some(source) = entry["source"].as_str() else {
                continue;
            };
            let path = if source == "build" {
                let built = self.compile(target, role, triple, entry, &leaf)?;
                if cpu::profiles(target).is_empty() {
                    // build.sh apple calls put even with STUDIO_OUT set.
                    let digest = apple_copy(&built, &exe)?;
                    self.discard_work(target, role, &built)?;
                    row["sha256"] = json!(digest);
                    return Ok(());
                }
                built
            } else {
                PathBuf::from(source)
            };
            fs::create_dir_all(&folder)?;
            let dest = folder.join(format!("{leaf}.{role}{ext}"));
            copy(&path, &dest)?;
            let digest = sha(&dest)?;
            cpu::header(&mut fs::File::open(&dest)?, target)?;
            if entry.get("sha256").is_some_and(|hash| hash != &digest) {
                return Err(io::Error::other("staged digest changed"));
            }
            entry["sha256"] = json!(digest);
            launcher.env(format!("CES_SHA_{}", role.to_uppercase()), &digest);
            markers.push_str(&format!("{role}{ext} {digest}\n"));
            programs.push(dest);
            if source_is_build(entry) {
                self.discard_work(target, role, &path)?;
            }
        }
        if programs.is_empty() {
            return Err(io::Error::other("no launchable profile"));
        }
        if win {
            if let Some(src) = env::var_os("COMMAND_WINDOWS_DZN_DIR").filter(|v| !v.is_empty()) {
                row["dozen"] = dozen(&folder, &programs, Path::new(&src))?;
            }
        }
        launcher
            .args([
                "--edition=2021",
                "--target",
                triple,
                "-Copt-level=2",
                "engine/launch.rs",
                "-o",
            ])
            .arg(&exe);
        if let Some(linker) = plan::linker(target, triple)? {
            launcher.arg(format!("-Clinker={}", linker.display()));
        }
        run(&mut launcher)?;
        fs::write(folder.join(format!("{leaf}.profiles")), markers)?;
        if target.starts_with("mac") && source_is_build(&row["variants"]["portable"]) {
            run(Command::new("/bin/cp")
                .arg("-R")
                .arg(self.studio.join("addons"))
                .arg(folder.join("addons")))?;
        }
        row["sha256"] = json!(sha(&exe)?);
        row["launcher_source_sha256"] = json!(sha(&self.studio.join("engine/launch.rs"))?);
        Ok(())
    }
    pub fn execute(&self, rows: &mut Value) -> bool {
        let mut ok = true;
        for &(target, triple) in [("page", "")].iter().chain(plan::TARGETS) {
            if rows[target]["state"] != "planned" {
                continue;
            }
            let result = if target == "page" {
                run(command("bash", self.studio, self.out).arg("web/build.sh"))
            } else {
                self.target(target, triple, &mut rows[target])
            };
            match result {
                Ok(()) => {
                    rows[target]["state"] = json!(if target == "page" {
                        "templates built"
                    } else {
                        "built"
                    })
                }
                Err(e) => {
                    rows[target]["state"] = json!("failed");
                    rows[target]["error"] = json!(e.to_string());
                    ok = false;
                }
            }
        }
        ok
    }
}
fn source_is_build(entry: &Value) -> bool {
    entry["source"] == "build"
}

fn apple_copy(source: &Path, staged: &Path) -> io::Result<String> {
    for path in [source, staged] {
        let meta = path.symlink_metadata()?;
        if !meta.is_file() || meta.len() == 0 {
            return Err(io::Error::other("invalid Apple output"));
        }
    }
    let digest = sha(source)?;
    if sha(staged)? != digest {
        return Err(io::Error::other("Apple kit differs from the built program"));
    }
    Ok(digest)
}

#[test]
fn apple_kit_must_match_this_build() {
    let root = std::env::temp_dir().join(format!("studio-apple-{}", std::process::id()));
    fs::create_dir(&root).unwrap();
    let source = root.join("new");
    fs::write(&source, b"built").unwrap();
    for name in ["ios", "ios-simulator", "tvos", "tvos-simulator"] {
        assert!(cpu::profiles(name).is_empty());
        let dir = root.join(name);
        fs::create_dir(&dir).unwrap();
        let copy = dir.join("game");
        assert!(apple_copy(&source, &copy).is_err());
        fs::write(&copy, b"prior").unwrap();
        assert!(apple_copy(&source, &copy).is_err());
        fs::copy(&source, &copy).unwrap();
        assert_eq!(apple_copy(&source, &copy).unwrap(), sha(&source).unwrap());
    }
    fs::remove_dir_all(root).unwrap();
}
