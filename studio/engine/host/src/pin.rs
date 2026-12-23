//! Construct the reviewed tree in a private index. Only a fully verified diff
//! may reach the working directory. Neither direction writes the user's index.
use crate::sha;
use sha2::{Digest, Sha256};
use std::{
    env, fs,
    io::{self, Write},
    path::{Path, PathBuf},
    process::{Command, Stdio},
};

const PIN: &str = "bf7a302aabfaa41db70fdedf4886caa06d63923c";
const RECIPES: &str = include_str!("../../pin-1219/SHA256SUMS");
const TREES: &str = include_str!("../../pin-1219/trees");

fn require(ok: bool, why: &str) -> io::Result<()> {
    if !ok {
        return Err(io::Error::other(why));
    }
    Ok(())
}
fn platform(name: &str) -> io::Result<(&str, &str)> {
    let key = match name {
        "ios" | "ios-simulator" | "tvos" | "tvos-simulator" => "apple",
        "mac" | "linux" | "windows" | "pi" => name,
        _ => return Err(io::Error::other("unknown platform")),
    };
    TREES
        .lines()
        .filter_map(|s| s.split_once(' '))
        .find(|(k, _)| *k == key)
        .ok_or_else(|| io::Error::other("missing platform tree"))
}
struct Index(PathBuf);
impl Drop for Index {
    fn drop(&mut self) {
        let _ = fs::remove_file(&self.0);
    }
}
impl Index {
    fn git(&self, args: &[&str], input: Option<&[u8]>) -> io::Result<Vec<u8>> {
        let mut cmd = Command::new("git");
        cmd.env("GIT_INDEX_FILE", &self.0)
            .env("GIT_NO_LAZY_FETCH", "1")
            .args(["-c", "core.autocrlf=false", "-c", "core.fsmonitor=false"])
            .args(args)
            .stdout(Stdio::piped());
        if input.is_some() {
            cmd.stdin(Stdio::piped());
        }
        let mut child = cmd.spawn()?;
        if let Some(data) = input {
            child.stdin.take().unwrap().write_all(data)?;
        }
        let result = child.wait_with_output()?;
        require(
            result.status.success(),
            &format!("git {args:?} failed. Keep the build directory for inspection."),
        )?;
        Ok(result.stdout)
    }
    fn verify(&self) -> io::Result<()> {
        self.git(&["update-index", "--really-refresh"], None)?;
        self.git(&["diff-files", "--quiet", "--no-ext-diff"], None)?;
        Ok(())
    }
}
fn sources(engine: &Path, name: &str, action: &str) -> io::Result<()> {
    let (key, tree) = platform(name)?;
    let path = env::current_dir()?.join(format!("bin/.kit-index-{}", std::process::id()));
    require(!path.try_exists()?, "stale temporary index")?;
    let index = Index(path);
    require(
        index.git(&["rev-parse", "HEAD"], None)? == format!("{PIN}\n").as_bytes(),
        "wrong Godot revision",
    )?;
    index.git(&["read-tree", PIN], None)?;
    if action == "apply" {
        index.verify()?;
    }
    let mut stages = vec!["common"];
    if key != "linux" {
        stages.push(key);
    }
    stages.push("lean-taa");
    match key {
        "mac" => stages.push("mac-launch"),
        "linux" => stages.push("iris"),
        "windows" => stages.push("windows-launch"),
        _ => {}
    }
    if matches!(key, "linux" | "pi") {
        stages.push("x11");
    }
    for stage in stages {
        let file = format!("{stage}.patch");
        let data = fs::read(engine.join("pin-1219").join(&file))?;
        let entry = format!("{:x}  {file}", Sha256::digest(&data));
        require(
            RECIPES.lines().any(|s| s == entry),
            &format!("unexpected patch {file}"),
        )?;
        index.git(
            &["apply", "--cached", "--whitespace=error", "-"],
            Some(&data),
        )?;
    }
    require(
        index.git(&["write-tree"], None)? == format!("{tree}\n").as_bytes(),
        "unexpected effective source tree",
    )?;
    if action != "apply" {
        index.verify()?;
    }
    if action == "verify" {
        return Ok(());
    }
    let delta = index.git(
        &[
            "diff",
            "--cached",
            "--no-ext-diff",
            "--no-textconv",
            "--no-renames",
            "--binary",
            "--src-prefix=a/",
            "--dst-prefix=b/",
            PIN,
        ],
        None,
    )?;
    let mut args = vec!["apply", "--index", "--whitespace=error"];
    if action == "restore" {
        args.push("--reverse");
    } else {
        index.git(&["read-tree", PIN], None)?;
        index.verify()?;
    }
    index.git(&args, Some(&delta))?;
    let expected = if action == "restore" {
        index.git(&["rev-parse", "HEAD^{tree}"], None)?
    } else {
        format!("{tree}\n").into_bytes()
    };
    require(
        index.git(&["write-tree"], None)? == expected,
        "unexpected tree after applying changes",
    )
}

fn pi_cpu(file: &Path) -> io::Result<String> {
    let text = fs::read_to_string(file)?;
    let flags: Vec<_> = text
        .split_whitespace()
        .filter_map(|s| s.strip_prefix("-mcpu="))
        .collect();
    require(
        matches!(&flags[..], ["generic"] | ["cortex_a76-ccpp"]),
        "unknown Pi wrapper target",
    )?;
    Ok(flags[0].into())
}
fn receipt(engine: &Path, name: &str, kit: &Path, wrappers: Option<&Path>) -> io::Result<String> {
    let (_, tree) = platform(name)?;
    let mut hash = Sha256::new();
    hash.update(format!("command-kit-v2 {PIN} {name} {tree}\n"));
    if name == "pi" {
        let wrappers = wrappers.ok_or_else(|| io::Error::other("missing Pi wrappers"))?;
        let cpu = pi_cpu(&wrappers.join("clang"))?;
        require(
            cpu == pi_cpu(&wrappers.join("clang++"))?,
            "mixed Pi wrapper targets",
        )?;
        hash.update(cpu);
    }
    let mut read = |dir: &Path, file: &str| -> io::Result<()> {
        let path = dir.join(file);
        let meta = path.symlink_metadata()?;
        require(
            meta.is_file() && meta.len() > 0,
            "missing or unsafe kit input",
        )?;
        hash.update(format!("{file} {}\n", sha(&path)?));
        Ok(())
    };
    for file in [
        "kit.sh",
        "config.py",
        "SCsub",
        "register_types.cpp",
        "register_types.h",
        "adapter_count.h",
        "host/src/pin.rs",
        "pin-1219/trees",
        "pin-1219/SHA256SUMS",
    ] {
        read(engine, file)?;
    }
    if name == "pi" {
        read(engine, "pi-wrappers.sh")?;
    }
    if name == "windows" {
        for f in [
            "host/src/windows/objects.rs",
            "host/src/windows/plan.txt",
            "command_sim_policy.h",
            "command_sim_windows.h",
            "dozen_identity.h",
            "windows_dozen.h",
        ] {
            read(engine, f)?;
        }
        read(kit, "resource.o")?;
    }
    for line in RECIPES.lines() {
        let (sum, file) = line.split_once("  ").unwrap();
        let path = format!("pin-1219/{file}");
        require(sha(&engine.join(&path))? == sum, "changed patch")?;
        read(engine, &path)?;
    }
    read(
        kit,
        if name == "mac" {
            "engine.o"
        } else {
            "engine.a"
        },
    )?;
    if matches!(name, "mac" | "windows" | "pi" | "linux") {
        read(kit, "flags")?;
    }
    if matches!(name, "windows" | "pi" | "linux") {
        for h in ["zlib.h", "zconf.h"] {
            read(kit, h)?;
        }
    }
    Ok(format!("{PIN} {tree} {:x}\n", hash.finalize()))
}
pub fn dispatch(engine: &Path, args: &[String]) -> io::Result<()> {
    let [action, name, rest @ ..] = args else {
        return Err(io::Error::other("expected action and platform"));
    };
    match action.as_str() {
        "apply" | "restore" | "verify" if rest.is_empty() => sources(engine, name, action),
        "record" | "check" if rest.len() == 1 + usize::from(name == "pi") => {
            let kit = Path::new(&rest[0]);
            let file = kit.join("engine.pin");
            if action == "record" {
                sources(engine, name, "verify")?;
                let version = fs::read_to_string("core/version_hash.gen.cpp")?;
                require(
                    version
                        .lines()
                        .any(|s| s == format!("const char *const GODOT_VERSION_HASH = \"{PIN}\";")),
                    "wrong compiled Godot pin",
                )?;
                let stamp = receipt(engine, name, kit, rest.get(1).map(Path::new))?;
                fs::File::create_new(file)?.write_all(stamp.as_bytes())
            } else {
                require(
                    file.symlink_metadata()?.is_file()
                        && fs::read_to_string(file)?
                            == receipt(engine, name, kit, rest.get(1).map(Path::new))?,
                    "stale engine kit, rebuild with kit.sh",
                )
            }
        }
        _ => Err(io::Error::other("bad kit pin arguments")),
    }
}
