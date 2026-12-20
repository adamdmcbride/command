//! Makes a Windows release of Command Engine Studio (R-0691), on the Mac:
//!   studio-package --version 0.3.0 --engine game.exe --tools ces.exe --launcher command-studio.exe --out DIR
//!                  [--repo adamdmcbride/command] [--log-url https://...] [--notes "..."] [--kits DIR] [--allow-behind]
//! Leaves in DIR, for one GitHub release tagged v<version>:
//!   CommandEngineStudio-Setup-<v>.exe   the launcher with the app zip on its end: what people download and open
//!   CommandEngineStudio-win-x64-<v>.zip the app folder alone: what installed studios update from
//!   latest.json                          version, zip name, its SHA-256, notes (the updater reads releases/latest/download/latest.json)
//!   SHA256SUMS
//! Before packaging it checks the source is current (R-0693): the checkout has every commit of main, and the Godot fork pin is the one
//! tools/command-godot/GodotRevision names. --allow-behind is for a private test build only; it is written into version.json.
use serde_json::{json, Value};
use sha2::{Digest, Sha256};
use std::path::{Path, PathBuf};
use std::process::Command;

const MAGIC: &[u8; 8] = b"CESPAYLD";

fn main() {
    if let Err(error) = run() {
        eprintln!("studio-package: {error}");
        std::process::exit(1);
    }
}

fn git(args: &[&str], at: &Path) -> Result<String, String> {
    let out = Command::new("git").args(args).current_dir(at).output().map_err(|e| e.to_string())?;
    if out.status.success() { Ok(String::from_utf8_lossy(&out.stdout).trim().to_string()) } else { Err(format!("git {}: {}", args.join(" "), String::from_utf8_lossy(&out.stderr).trim())) }
}

fn sha256(path: &Path) -> Result<String, String> {
    let bytes = std::fs::read(path).map_err(|e| format!("{}: {e}", path.display()))?;
    Ok(Sha256::digest(&bytes).iter().map(|b| format!("{b:02x}")).collect())
}

fn copy(from: &Path, to: &Path) -> Result<(), String> {
    if let Some(up) = to.parent() {
        std::fs::create_dir_all(up).map_err(|e| e.to_string())?;
    }
    std::fs::copy(from, to).map(|_| ()).map_err(|e| format!("{} -> {}: {e}", from.display(), to.display()))
}

fn copy_tree(from: &Path, to: &Path) -> Result<(), String> {
    if from.is_dir() {
        std::fs::create_dir_all(to).map_err(|e| e.to_string())?;
        for entry in std::fs::read_dir(from).map_err(|e| e.to_string())?.flatten() {
            copy_tree(&entry.path(), &to.join(entry.file_name()))?;
        }
        Ok(())
    } else {
        copy(from, to)
    }
}

/// The source this release is made from is not behind (R-0693).
fn freshness(studio: &Path, engine: &Path) -> Result<Value, String> {
    let head = git(&["rev-parse", "HEAD"], studio)?;
    let main = git(&["rev-parse", "main"], studio)?;
    let has_main = Command::new("git").args(["merge-base", "--is-ancestor", "main", "HEAD"]).current_dir(studio).status().map_err(|e| e.to_string())?.success();
    let dirty = !git(&["status", "--porcelain", "--untracked-files=no"], studio)?.is_empty();
    let pin = std::fs::read_to_string(studio.join("../tools/command-godot/GodotRevision")).unwrap_or_default().trim().to_string();
    // which Godot the engine was built from: STUDIO_GODOT_REVISION, else the godot_revision file beside the engine
    let beside = engine.parent().map(|dir| dir.join("godot_revision")).unwrap_or_default();
    let kit_pin = std::env::var("STUDIO_GODOT_REVISION").ok().filter(|r| !r.trim().is_empty())
        .or_else(|| std::fs::read_to_string(&beside).ok()).unwrap_or_default().trim().to_string();
    let mut problems = Vec::new();
    if !has_main {
        problems.push(format!("HEAD {head} does not contain main {main}: merge main first"));
    }
    if dirty {
        problems.push("uncommitted changes in the checkout: commit what is packaged".to_string());
    }
    if kit_pin.is_empty() {
        problems.push(format!("no record of which Godot the engine was built from: set STUDIO_GODOT_REVISION or write it to {}", beside.display()));
    } else if pin.len() != 40 || !pin.bytes().all(|b| b.is_ascii_hexdigit()) || pin != kit_pin {
        problems.push(format!("the engine kit was built from Godot {kit_pin}, the pin is {pin}"));
    }
    Ok(json!({ "head": head, "main": main, "contains_main": has_main, "dirty": dirty, "godot_pin": pin, "kit_godot": kit_pin, "problems": problems }))
}

fn run() -> Result<(), String> {
    let args: Vec<String> = std::env::args().skip(1).collect();
    let get = |name: &str| args.iter().position(|a| a == name).and_then(|i| args.get(i + 1)).cloned();
    let need = |name: &str| get(name).ok_or_else(|| format!("{name} is needed"));
    let version = need("--version")?;
    if version.split('.').count() != 3 || version.split('.').any(|p| p.parse::<u64>().is_err()) {
        return Err(format!("version must be like 0.3.0, not {version}"));
    }
    let engine = PathBuf::from(need("--engine")?);
    let tools = PathBuf::from(need("--tools")?);
    let launcher = PathBuf::from(need("--launcher")?);
    let out = PathBuf::from(need("--out")?);
    let repo = get("--repo").unwrap_or_else(|| "adamdmcbride/command".into());
    let log_url = get("--log-url").unwrap_or_default();
    let notes = get("--notes").unwrap_or_default();
    let update_url = get("--update-url").unwrap_or_default();
    let allow_behind = args.iter().any(|a| a == "--allow-behind");
    let studio = std::env::current_dir().map_err(|e| e.to_string())?;
    if !studio.join("app/main.gd").is_file() {
        return Err("run this in the studio folder (studio/)".into());
    }
    let fresh = freshness(&studio, &engine)?;
    let problems = fresh["problems"].as_array().cloned().unwrap_or_default();
    if !problems.is_empty() && !allow_behind {
        return Err(format!("the source is not current:\n  {}", problems.iter().map(|p| p.as_str().unwrap_or("")).collect::<Vec<_>>().join("\n  ")));
    }
    if out.exists() {
        return Err(format!("{} exists: choose a fresh folder", out.display()));
    }
    let stage = out.join(format!("app-{version}"));
    copy(&engine, &stage.join("ces-engine.exe"))?;
    copy(&tools, &stage.join("ces.exe"))?;
    copy(&launcher, &stage.join("command-studio.exe"))?;
    stage_window(&studio.join("app"), &stage.join("window"))?;
    for file in ["LICENSE", "THIRD_PARTY.md"] {
        copy(&studio.join(file), &stage.join(file))?;
    }
    if let Some(kits) = get("--kits") {
        copy_tree(Path::new(&kits), &stage.join("kits"))?;
    }
    let built = Command::new("date").args(["-u", "+%Y-%m-%dT%H:%M:%SZ"]).output().map(|o| String::from_utf8_lossy(&o.stdout).trim().to_string()).unwrap_or_default();
    let about = json!({
        "name": "Command Engine Studio", "version": version, "platform": "windows-x64", "built": built, "source": fresh,
        "test_build": !problems.is_empty(),
        "files": { "ces-engine.exe": sha256(&engine)?, "ces.exe": sha256(&tools)?, "command-studio.exe": sha256(&launcher)? },
    });
    std::fs::write(stage.join("version.json"), serde_json::to_vec_pretty(&about).unwrap()).map_err(|e| e.to_string())?;
    std::fs::write(stage.join("release.json"), serde_json::to_vec_pretty(&json!({ "repo": repo, "log_url": log_url, "update_url": update_url })).unwrap()).map_err(|e| e.to_string())?;
    // the zip holds the folder's contents (no top folder): installs and updates unpack it into app-<version>
    let zip_name = format!("CommandEngineStudio-win-x64-{version}.zip");
    let zip = out.join(&zip_name);
    let done = Command::new("zip").args(["-q", "-r", "-X"]).arg(&zip).arg(".").current_dir(&stage).status().map_err(|e| format!("zip: {e}"))?;
    if !done.success() {
        return Err("zip failed".into());
    }
    // Setup = launcher + zip + where the zip starts + CESPAYLD
    let setup_name = format!("CommandEngineStudio-Setup-{version}.exe");
    let mut setup = std::fs::read(&launcher).map_err(|e| e.to_string())?;
    let start = setup.len() as u64;
    setup.extend(std::fs::read(&zip).map_err(|e| e.to_string())?);
    setup.extend(start.to_le_bytes());
    setup.extend(MAGIC);
    std::fs::write(out.join(&setup_name), &setup).map_err(|e| e.to_string())?;
    let zip_sha = sha256(&zip)?;
    let latest = json!({ "version": version, "zip": zip_name, "sha256": zip_sha, "setup": setup_name, "notes": notes, "built": built });
    std::fs::write(out.join("latest.json"), serde_json::to_vec_pretty(&latest).unwrap()).map_err(|e| e.to_string())?;
    let sums = [&zip_name, &setup_name, &"latest.json".to_string()].iter().map(|n| Ok(format!("{}  {n}\n", sha256(&out.join(n))?))).collect::<Result<String, String>>()?;
    std::fs::write(out.join("SHA256SUMS"), sums).map_err(|e| e.to_string())?;
    std::fs::remove_dir_all(&stage).map_err(|e| e.to_string())?;
    println!("{}", json!({ "out": out, "setup": setup_name, "zip": zip_name, "sha256": zip_sha, "test_build": !problems.is_empty(), "problems": problems }));
    Ok(())
}

fn stage_window(app: &Path, window: &Path) -> Result<(), String> {
    for file in ["project.godot", "main.tscn", "main.gd", "release.gd"] {
        copy(&app.join(file), &window.join(file))?;
    }
    // A release template never runs the editor's class scan. The window has no global classes.
    let cache = window.join(".godot");
    std::fs::create_dir(&cache).map_err(|e| e.to_string())?;
    std::fs::write(cache.join("global_script_class_cache.cfg"), b"list=Array[Dictionary]([])\n")
        .map_err(|e| e.to_string())
}

#[test]
fn packaged_window_has_its_own_class_cache() {
    let app = Path::new(env!("CARGO_MANIFEST_DIR")).join("../../app");
    let root = std::env::temp_dir().join(format!("ces-window-{}", std::process::id()));
    std::fs::create_dir(&root).unwrap();
    stage_window(&app, &root).unwrap();
    for name in ["main.gd", "release.gd"] {
        let source = std::fs::read_to_string(root.join(name)).unwrap();
        assert!(!source.lines().any(|line| line.starts_with("class_name ")));
    }
    assert_eq!(std::fs::read(root.join(".godot/global_script_class_cache.cfg")).unwrap(),
               b"list=Array[Dictionary]([])\n");
    std::fs::remove_dir_all(root).unwrap();
}
