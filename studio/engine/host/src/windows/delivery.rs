//! macOS cross-builder for a fresh, exclusively owned local workspace. No
//! remote paths, archive extraction, deployment or automatic approval here.
use super::{absent, pe, require, run};
use crate::{build::dozen_pin, input::Unique, sha};
use serde_json::{json, Value};
use sha2::{Digest, Sha256};
use std::{
    collections::BTreeSet,
    ffi::CString,
    fs,
    io::{self, Write},
    os::unix::{ffi::OsStrExt, fs::MetadataExt},
    path::Path,
    process::Command,
};

const FORK: &str = "bf7a302aabfaa41db70fdedf4886caa06d63923c";
const VOXEL: &str = "44ef4bf1e9914fed7c02b5577c494ff11342d2d2";
const CPP: &str = "7d69bf214ce5f4bd2a75ce9047f606bdd536e679";
const API: &str = "c0be5e2f1eaf3243e32acaf7bce04c591bcae6a6cab1246c446db9c6e3e81af5";
const FILES: [&str; 3] = ["game.exe", "dzn/dzn_icd.json", "dzn/vulkan_dzn.dll"];

fn pin(s: &str, n: usize) -> io::Result<()> {
    require(
        s.len() == n
            && s.bytes()
                .all(|b| b.is_ascii_hexdigit() && !b.is_ascii_uppercase()),
        "expected lowercase hex pin",
    )
}
fn physical(p: &Path) -> io::Result<()> {
    require(
        p.is_absolute()
            && p.canonicalize()?.as_os_str() == p.as_os_str()
            && p.symlink_metadata()?.is_dir(),
        "expected physical absolute directory",
    )
}
fn names(p: &Path) -> io::Result<BTreeSet<String>> {
    physical(p)?;
    fs::read_dir(p)?
        .map(|e| {
            e?.file_name()
                .into_string()
                .map_err(|_| io::Error::other("non-UTF8 name"))
        })
        .collect()
}
fn exact(p: &Path, expected: &[&str]) -> io::Result<()> {
    require(
        names(p)? == expected.iter().map(|s| s.to_string()).collect(),
        &format!("unexpected directory contents {}", p.display()),
    )
}
fn plain(path: &Path) -> io::Result<fs::Metadata> {
    let m = path.symlink_metadata()?;
    require(
        m.is_file() && m.nlink() == 1 && path.canonicalize()? == path,
        "linked or special input",
    )?;
    Ok(m)
}
fn check_file(p: &Path, digest: &str) -> io::Result<()> {
    plain(p)?;
    require(
        sha(p)? == digest,
        &format!("digest mismatch {}", p.display()),
    )
}
fn git(dir: &Path, args: &[&str]) -> io::Result<String> {
    let out = Command::new("/usr/bin/git")
        .env_clear()
        .env("PATH", "/usr/bin:/bin")
        .env("GIT_CONFIG_NOSYSTEM", "1")
        .env("GIT_ALLOW_PROTOCOL", "")
        .env("GIT_OPTIONAL_LOCKS", "0")
        .env("GIT_NO_REPLACE_OBJECTS", "1")
        .env("GIT_NO_LAZY_FETCH", "1")
        .args(["-c", "core.fsmonitor=false"])
        .current_dir(dir)
        .args(args)
        .output()?;
    require(out.status.success(), "failed to read local Git sources")?;
    String::from_utf8(out.stdout).map_err(io::Error::other)
}

fn scan(root: &Path, dir: &Path, entries: &mut BTreeSet<String>) -> io::Result<()> {
    for name in names(dir)? {
        if dir == root && name == ".git" {
            continue;
        }
        let path = dir.join(name);
        let rel = path
            .strip_prefix(root)
            .unwrap()
            .to_str()
            .unwrap()
            .to_string();
        if path.symlink_metadata()?.is_dir() {
            entries.insert(format!("{rel}/"));
            scan(root, &path, entries)?;
        } else {
            plain(&path)?;
            entries.insert(rel);
        }
    }
    Ok(())
}

// No index or status shortcuts. Bind even ignored inputs and every executable bit.
fn source(dir: &Path, rev: &str, engine: bool, fresh: bool) -> io::Result<String> {
    physical(dir)?;
    physical(&dir.join(".git"))?;
    require(
        git(dir, &["rev-parse", "HEAD"])? == format!("{rev}\n"),
        "unexpected source commit",
    )?;
    let mut args = vec!["ls-tree", "-rz", rev];
    if engine {
        args.extend(["--", "studio", "sim", "dispatcher"]);
    }
    let tree = git(dir, &args)?;
    verify_tree(dir, &tree, fresh)
}

fn verify_tree(dir: &Path, tree: &str, fresh: bool) -> io::Result<String> {
    require(tree.ends_with('\0'), "truncated source list")?;
    let mut files = Vec::new();
    let mut expected = BTreeSet::new();
    for row in tree.split_terminator('\0') {
        let (info, name) = row
            .split_once('\t')
            .ok_or_else(|| io::Error::other("invalid tree row"))?;
        let file = dir.join(name);
        let mode = if plain(&file)?.mode() & 0o111 != 0 {
            "100755"
        } else {
            "100644"
        };
        let hash = info
            .strip_prefix(&format!("{mode} blob "))
            .ok_or_else(|| io::Error::other("unexpected source mode"))?;
        require(expected.insert(name.to_string()), "duplicate source")?;
        for (pos, _) in name.match_indices('/') {
            expected.insert(name[..=pos].to_string());
        }
        files.push((name, hash));
    }
    require(!files.is_empty(), "empty source tree")?;
    if fresh {
        let mut actual = BTreeSet::new();
        scan(dir, dir, &mut actual)?;
        require(
            expected == actual,
            &format!("extra or missing source files in {}", dir.display()),
        )?;
    }
    for group in files.chunks(160) {
        let mut cmd = vec!["hash-object", "--no-filters", "--"];
        cmd.extend(group.iter().map(|x| x.0));
        require(
            git(dir, &cmd)?.lines().eq(group.iter().map(|x| x.1)),
            "changed source blob",
        )?;
    }
    Ok(format!("{:x}", Sha256::digest(tree)))
}

fn manifest(root: &Path, engine: &str, fresh: bool) -> io::Result<Value> {
    let mut hashes = json!({});
    for (name, rev) in [
        ("godot", FORK),
        ("godot_voxel", VOXEL),
        ("godot-cpp", CPP),
        ("src", engine),
    ] {
        let tree = source(&root.join(name), rev, name == "src", fresh)?;
        hashes[name] = json!({"commit":rev,"tree":tree});
    }
    Ok(hashes)
}
fn pair(dzn: &Path) -> io::Result<()> {
    exact(dzn, &["dzn_icd.json", "vulkan_dzn.dll"])?;
    check_file(&dzn.join("dzn_icd.json"), dozen_pin("manifest")?)?;
    check_file(&dzn.join("vulkan_dzn.dll"), dozen_pin("driver")?)
}

fn program(path: &Path) -> io::Result<String> {
    plain(path)?;
    pe::verify(path)?;
    let data = fs::read(path)?;
    for text in [
        "CES_DOZEN_V1 refused:",
        dozen_pin("manifest")?,
        dozen_pin("driver")?,
    ] {
        require(
            data.windows(text.len()).any(|s| s == text.as_bytes()),
            "missing Dozen bootstrap",
        )?;
    }
    Ok(format!("{:x}", Sha256::digest(&data)))
}

fn config(root: &Path, digest: &str) -> io::Result<Command> {
    let file = root.join("setup.json");
    check_file(&file, digest)?;
    let setup = serde_json::from_reader::<_, Unique>(fs::File::open(&file)?)?.0;
    let mut cmd = Command::new("/bin/bash");
    cmd.env_clear();
    let keys = ["PATH", "HOME", "CARGO_HOME", "RUSTUP_HOME"];
    require(
        setup.as_object().is_some_and(|o| o.len() == keys.len()),
        "unexpected tool settings",
    )?;
    for key in keys {
        let value = setup[key]
            .as_str()
            .ok_or_else(|| io::Error::other("missing setup path"))?;
        for p in value.split(':') {
            require(
                Path::new(p).is_absolute() && Path::new(p).is_dir(),
                "expected absolute tool paths",
            )?;
        }
        cmd.env(key, value);
    }
    cmd.env("KIT", root.join("godot/bin/kit"))
        .env("GODOT_CPP", root.join("godot-cpp"))
        .env(
            "GODOT_API",
            root.join("godot-cpp/gdextension/extension_api-4-8.json"),
        )
        .env("COMMAND_WINDOWS_DZN_DIR", root.join("dzn"))
        .env("CARGO_NET_OFFLINE", "true")
        .env("GIT_ALLOW_PROTOCOL", "")
        .env("GIT_NO_LAZY_FETCH", "1")
        .env("GIT_NO_REPLACE_OBJECTS", "1")
        .env("PYTHONDONTWRITEBYTECODE", "1")
        .env("CARGO_BUILD_JOBS", "3")
        .env("JOBS", "4");
    Ok(cmd)
}

fn identity(godot: &Path) -> io::Result<()> {
    for (name, needle) in [
        (
            "core/version_generated.gen.h",
            "#define GODOT_VERSION_STATUS \"stable\"".to_owned(),
        ),
        (
            "core/version_hash.gen.cpp",
            format!("const char *const GODOT_VERSION_HASH = \"{FORK}\";"),
        ),
        (
            "modules/modules_enabled.gen.h",
            "#define MODULE_ASTCENC_ENABLED".to_owned(),
        ),
        (
            "modules/modules_enabled.gen.h",
            "#define MODULE_COMMAND_ENABLED".to_owned(),
        ),
        (
            "modules/modules_enabled.gen.h",
            "#define MODULE_VOXEL_ENABLED".to_owned(),
        ),
    ] {
        let p = godot.join(name);
        plain(&p)?;
        require(
            fs::read_to_string(p)?
                .lines()
                .filter(|s| *s == needle)
                .count()
                == 1,
            "missing fork identity or module",
        )?;
    }
    Ok(())
}

fn kit(path: &Path, player: &str) -> io::Result<()> {
    exact(path, &["game.exe", "dzn"])?;
    pair(&path.join("dzn"))?;
    let exe = path.join("game.exe");
    check_file(&exe, player)?;
    require(program(&exe)? == player, "changed Windows player")
}
fn assemble(dest: &Path, exe: &Path, dzn: &Path, player: &str) -> io::Result<()> {
    fs::create_dir(dest)?;
    fs::create_dir(dest.join("dzn"))?;
    for (file, rel) in [
        exe.to_path_buf(),
        dzn.join("dzn_icd.json"),
        dzn.join("vulkan_dzn.dll"),
    ]
    .iter()
    .zip(FILES)
    {
        plain(file)?;
        let mut out = fs::File::create_new(dest.join(rel))?;
        io::copy(&mut fs::File::open(file)?, &mut out)?;
        out.sync_all()?;
    }
    kit(dest, player)
}

pub(super) fn build(root: &Path, engine: &str, setup: &str) -> io::Result<()> {
    pin(engine, 40)?;
    pin(setup, 64)?;
    exact(
        root,
        &[
            "godot",
            "godot-cpp",
            "godot_voxel",
            "src",
            "dzn",
            "setup.json",
        ],
    )?;
    require(
        !root.to_string_lossy().contains(char::is_whitespace),
        "use a workspace without spaces",
    )?;
    let job = root.join("job");
    fs::create_dir(&job)?;
    let lk = manifest(root, engine, true)?;
    let dzn = root.join("dzn");
    pair(&dzn)?;
    check_file(
        &root.join("godot-cpp/gdextension/extension_api-4-8.json"),
        API,
    )?;
    let studio = root.join("src/studio");
    let godot = root.join("godot");
    run(config(root, setup)?
        .current_dir(&godot)
        .arg(studio.join("engine/kit.sh"))
        .args(["windows", "module_astcenc_enabled=yes", "-j4"]))?;
    identity(&godot)?;
    require(
        lk == manifest(root, engine, false)?,
        "source changed during SCons",
    )?;
    pair(&dzn)?;
    run(config(root, setup)?
        .current_dir(&studio)
        .env("STUDIO_OUT", "target/windows")
        .args(["build.sh", "windows"]))?;
    require(
        lk == manifest(root, engine, false)?,
        "source changed during final link",
    )?;
    check_file(&root.join("setup.json"), setup)?;
    pair(&dzn)?;
    let exe = studio.join("target/windows/game.exe");
    let player = program(&exe)?;
    let returned = job.join("return");
    fs::create_dir(&returned)?;
    assemble(&returned.join("windows"), &exe, &dzn, &player)?;
    let report = json!({"v":1,"source":lk,"setup":setup,"api":API,"game":player,
        "engine":sha(&godot.join("bin/kit-windows/engine.a"))?,
        "manifest":dozen_pin("manifest")?,"driver":dozen_pin("driver")?});
    let receipt = returned.join("receipt.json");
    writeln!(fs::File::create_new(&receipt)?, "{report}")?;
    println!(
        "Windows offline return {} receipt {} player {}",
        returned.display(),
        sha(&receipt)?,
        player
    );
    Ok(())
}

fn inspect(returned: &Path, receipt: &str, player: &str) -> io::Result<()> {
    exact(returned, &["receipt.json", "windows"])?;
    let file = returned.join("receipt.json");
    check_file(&file, receipt)?;
    let doc = serde_json::from_reader::<_, Unique>(fs::File::open(file)?)?.0;
    let field = |value: &Value, len| pin(value.as_str().unwrap_or_default(), len);
    require(
        doc.as_object().is_some_and(|o| o.len() == 8)
            && doc["v"] == 1
            && doc["manifest"] == dozen_pin("manifest")?
            && doc["driver"] == dozen_pin("driver")?
            && doc["api"] == API
            && doc["game"] == player
            && doc["source"].as_object().is_some_and(|o| o.len() == 4),
        "wrong Windows receipt",
    )?;
    field(&doc["setup"], 64)?;
    field(&doc["engine"], 64)?;
    for (name, revision) in [
        ("godot", FORK),
        ("godot_voxel", VOXEL),
        ("godot-cpp", CPP),
        ("src", ""),
    ] {
        let s = &doc["source"][name];
        require(
            s.as_object().is_some_and(|o| o.len() == 2)
                && (revision.is_empty() || s["commit"] == revision),
            "wrong source receipt",
        )?;
        field(&s["commit"], 40)?;
        field(&s["tree"], 64)?;
    }
    kit(&returned.join("windows"), player)
}

fn publish(from: &Path, to: &Path) -> io::Result<()> {
    extern "C" {
        fn renamex_np(
            src: *const std::ffi::c_char,
            dst: *const std::ffi::c_char,
            flags: u32,
        ) -> i32;
    }
    let a = CString::new(from.as_os_str().as_bytes())?;
    let b = CString::new(to.as_os_str().as_bytes())?;
    // SAFETY: both strings are live and NUL-terminated throughout the call.
    // Darwin RENAME_EXCL refuses even an existing empty target directory.
    if unsafe { renamex_np(a.as_ptr(), b.as_ptr(), 4) } != 0 {
        return Err(io::Error::last_os_error());
    }
    Ok(())
}

pub(super) fn accept(from: &Path, kits: &Path, receipt: &str, player: &str) -> io::Result<()> {
    pin(receipt, 64)?;
    pin(player, 64)?;
    physical(kits)?;
    let dst = kits.join("windows");
    absent(&dst)?;
    inspect(from, receipt, player)?;
    let stage = kits.join(format!(".windows-{}", std::process::id()));
    assemble(
        &stage,
        &from.join("windows/game.exe"),
        &from.join("windows/dzn"),
        player,
    )?;
    inspect(from, receipt, player)?;
    publish(&stage, &dst)
}

#[cfg(test)]
mod tests {
    use super::*;
    use std::path::PathBuf;
    #[test]
    fn exact_source_including_ignored_files() {
        let dir = scratch("tree");
        fs::create_dir(dir.join("studio")).unwrap();
        let file = dir.join("studio/a");
        let row = "100644 blob 30d74d258442c7c65512eafab474568dd706c430\tstudio/a\0";
        fs::write(&file, "test").unwrap();
        verify_tree(&dir, row, true).unwrap();
        assert!(verify_tree(&dir, &row.replace("100644", "100755"), true).is_err());
        assert!(verify_tree(&dir, &row.repeat(2), true).is_err());
        assert!(verify_tree(&dir, row.trim_end_matches('\0'), true).is_err());
        fs::write(dir.join("studio/ignored"), "stale").unwrap();
        assert!(verify_tree(&dir, row, true).is_err());
        verify_tree(&dir, row, false).unwrap();
        fs::write(file, "drift").unwrap();
        assert!(verify_tree(&dir, row, false).is_err());
        fs::remove_dir_all(dir).unwrap();
    }

    #[test]
    #[ignore = "archived kit and synthetic receipt. Tests transfer and refusal only"]
    fn offline_acceptance() {
        let dir = PathBuf::from(std::env::var_os("WINDOWS_ARCHIVED_KIT").unwrap());
        let d = scratch("delivery");
        let returned = d.join("return");
        fs::create_dir(&returned).unwrap();
        let folder = returned.join("windows");
        run(Command::new("/bin/cp").arg("-cR").arg(&dir).arg(&folder)).unwrap();
        let player = "d0ccf9972fbb87f390f4df82c282a51778299c92deb8c3398dab87efd25817e5";
        let test = "0".repeat(64);
        let mut doc = json!({"v":1,"api":API,"setup":test,"engine":test,"game":player,
             "manifest":dozen_pin("manifest").unwrap(),"driver":dozen_pin("driver").unwrap()});
        for (name, rev) in [
            ("godot", FORK),
            ("godot-cpp", CPP),
            ("godot_voxel", VOXEL),
            ("src", "f4085011c700197350fb5e268e14fac3f37c40f7"),
        ] {
            doc["source"][name] = json!({"tree":test,"commit":rev});
        }
        let file = returned.join("receipt.json");
        fs::write(&file, doc.to_string()).unwrap();
        let digest = sha(&file).unwrap();
        assert!(accept(&returned, &d, &test, player).is_err());
        assert!(accept(&returned, &d, &digest, &test).is_err());
        for name in FILES {
            let p = folder.join(name);
            let hold = d.join("hold");
            fs::rename(&p, &hold).unwrap();
            assert!(accept(&returned, &d, &digest, player).is_err());
            fs::write(&p, "wrong").unwrap();
            assert!(accept(&returned, &d, &digest, player).is_err());
            fs::rename(&hold, &p).unwrap();
        }
        let extra = folder.join("extra");
        fs::write(&extra, "extra").unwrap();
        assert!(accept(&returned, &d, &digest, player).is_err());
        fs::remove_file(extra).unwrap();
        absent(&d.join("windows")).unwrap();
        accept(&returned, &d, &digest, player).unwrap();
        assert!(accept(&returned, &d, &digest, player).is_err());
        assert_eq!(sha(&d.join("windows/game.exe")).unwrap(), player);
        fs::remove_dir_all(d).unwrap();
    }
    fn scratch(name: &str) -> PathBuf {
        let d = std::env::temp_dir()
            .canonicalize()
            .unwrap()
            .join(format!("win-{}-{name}", std::process::id()));
        fs::create_dir(&d).unwrap();
        d
    }
    #[test]
    fn never_replaces_existing_kit() {
        let d = scratch("publish");
        let src = d.join("prepared");
        let dst = d.join("windows");
        fs::create_dir(&src).unwrap();
        fs::create_dir(&dst).unwrap();
        assert!(publish(&src, &dst).is_err());
        fs::remove_dir(&dst).unwrap();
        publish(&src, &dst).unwrap();
        assert!(dst.is_dir() && !src.exists());
        fs::remove_dir_all(d).unwrap();
    }
    #[test]
    fn setup_and_substitution_refusals() {
        let d = scratch("setup");
        let p = d.join("setup.json");
        fs::write(
            &p,
            r#"{"HOME":"/","PATH":"/bin:/usr/bin","CARGO_HOME":"/","RUSTUP_HOME":"/"}"#,
        )
        .unwrap();
        let digest = sha(&p).unwrap();
        config(&d, &digest).unwrap();
        fs::write(
            &p,
            r#"{"HOME":"/","PATH":"/bin","CARGO_HOME":"/","RUSTUP_HOME":"/","BASH_ENV":"bad"}"#,
        )
        .unwrap();
        assert!(config(&d, &digest).is_err());
        assert!(config(&d, &sha(&p).unwrap()).is_err());
        fs::hard_link(&p, d.join("alias")).unwrap();
        assert!(plain(&p).is_err());
        assert!(pin(&" ".repeat(64), 64).is_err());
        fs::remove_dir_all(d).unwrap();
    }
    #[test]
    #[ignore = "read-only historical Windows kit (no embedded commit, no release approval)"]
    fn historical_three_files() {
        let dir = PathBuf::from(std::env::var_os("WINDOWS_ARCHIVED_KIT").unwrap());
        kit(
            &dir,
            "d0ccf9972fbb87f390f4df82c282a51778299c92deb8c3398dab87efd25817e5",
        )
        .unwrap();
    }
}
