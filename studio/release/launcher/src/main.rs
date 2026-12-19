//! Command Engine Studio for Windows: one small program that installs the studio, starts it, keeps it up to date and sends its logs.
//!
//! Installed (per user, no administrator):
//!   %LOCALAPPDATA%\Programs\Command Engine Studio\   Command Engine Studio.exe (this), current.txt, release.json, app-<version>\
//!   %LOCALAPPDATA%\Command Engine Studio\            settings.json, install-id, logs\, staging\, pending.json
//! app-<version> holds the studio itself (ces-engine.exe, ces.exe, studio.pck, kits\, version.json). Each update is a new folder beside
//! the old one, switched to the next time the studio starts, so a running studio is never written over and the one before stays to go back to.
//!
//! Updates come from GitHub Releases (R-0692): releases/latest/download/latest.json says the newest version, its zip and that zip's SHA-256.
//! Logs: events-<date>.jsonl, written by the launcher, the studio window and ces; sent only after the person said yes (settings.json
//! "send_logs": true), never their prompts, game text or files. "Send report" sends a bundle when they ask for it.
//!
//! Windows-only tools it uses come with Windows 10 1803 and later: curl.exe, tar.exe, reg.exe, powershell.exe.
use serde_json::{json, Value};
use sha2::{Digest, Sha256};
use std::fs;
use std::io::{Read, Seek, SeekFrom, Write};
use std::path::{Path, PathBuf};
use std::process::{Command, Stdio};
use std::time::{Duration, SystemTime, UNIX_EPOCH};

const NAME: &str = "Command Engine Studio";
const KEY: &str = r"HKCU\Software\Microsoft\Windows\CurrentVersion\Uninstall\CommandEngineStudio";
const MAGIC: &[u8; 8] = b"CESPAYLD";
const DEFAULT_REPO: &str = "adamdmcbride/command";
const KEEP_LOG_DAYS: u64 = 14;

fn main() {
    let args: Vec<String> = std::env::args().skip(1).collect();
    let me = std::env::current_exe().unwrap_or_default();
    let setup = me.file_stem().is_some_and(|stem| stem.to_string_lossy().to_lowercase().contains("setup"));
    let first = args.first().map(String::as_str).unwrap_or("");
    let code = match first {
        "--setup" => setup_main(&args[1..]),
        _ if setup && !first.starts_with("--") => setup_main(&args),
        "--uninstall" => uninstall(args.iter().any(|arg| arg == "--purge")),
        "--check-update" => answer(check()),
        "--download-update" => answer(download()),
        "--send-report" => answer(send_report(args.get(1).map(String::as_str).unwrap_or(""))),
        "--upload" => answer(upload()),
        "--consent" => answer(consent(args.get(1).map(String::as_str))),
        "--version" => { println!("{}", env!("CARGO_PKG_VERSION")); 0 }
        "--help" => { println!("{}", HELP); 0 }
        _ => launch(&args),
    };
    std::process::exit(code);
}

const HELP: &str = "Command Engine Studio\n  (no arguments)        start the studio\n  --setup [--root DIR] [--no-shortcuts] [--quiet]   install (a Setup file does this when opened)\n  --uninstall [--purge] remove it (--purge: its logs and settings too)\n  --check-update        is there a newer version? (JSON)\n  --download-update     get it; it is used the next time the studio starts (JSON)\n  --consent yes|no      send anonymous logs or not\n  --send-report [NOTE]  send a bundle of logs now\n  --upload              send logs not yet sent (when allowed)";

fn answer(result: Result<Value, String>) -> i32 {
    match result {
        Ok(value) => { println!("{value}"); 0 }
        Err(error) => { println!("{}", json!({ "error": error })); 1 }
    }
}

// ---------- places ----------

fn local_app_data() -> PathBuf {
    std::env::var_os("LOCALAPPDATA").map(PathBuf::from).unwrap_or_else(|| std::env::temp_dir())
}

/// Where the studio is installed: beside this program, once installed.
fn root() -> PathBuf {
    std::env::current_exe().ok().and_then(|me| me.parent().map(Path::to_path_buf)).unwrap_or_default()
}

/// Its own data, kept across updates: settings, logs, downloads.
fn data() -> PathBuf {
    std::env::var_os("COMMAND_STUDIO_DATA").map(PathBuf::from).unwrap_or_else(|| local_app_data().join(NAME))
}

fn logs() -> PathBuf {
    data().join("logs")
}

fn read_json(path: &Path) -> Value {
    fs::read(path).ok().and_then(|bytes| serde_json::from_slice(&bytes).ok()).unwrap_or(Value::Null)
}

fn write_json(path: &Path, value: &Value) -> Result<(), String> {
    if let Some(up) = path.parent() {
        fs::create_dir_all(up).map_err(|e| format!("{}: {e}", up.display()))?;
    }
    let beside = path.with_extension("tmp");
    fs::write(&beside, serde_json::to_vec_pretty(value).unwrap()).map_err(|e| format!("{}: {e}", beside.display()))?;
    fs::rename(&beside, path).map_err(|e| format!("{}: {e}", path.display()))
}

fn settings() -> Value {
    read_json(&data().join("settings.json"))
}

/// What the release says about itself: which GitHub project updates come from, where logs go.
fn release() -> Value {
    read_json(&root().join("release.json"))
}

fn repo() -> String {
    release()["repo"].as_str().unwrap_or(DEFAULT_REPO).to_string()
}

fn log_url() -> Option<String> {
    release()["log_url"].as_str().filter(|url| url.starts_with("https://")).map(str::to_string)
}

fn current_version(root: &Path) -> Option<String> {
    fs::read_to_string(root.join("current.txt")).ok().map(|text| text.trim().to_string()).filter(|text| !text.is_empty())
}

// ---------- small helpers ----------

fn now_ms() -> u128 {
    SystemTime::now().duration_since(UNIX_EPOCH).map_or(0, |time| time.as_millis())
}

fn today() -> String {
    // days since 1970 to a civil date (Howard Hinnant's algorithm), so the file name needs no time zone library
    let days = (now_ms() / 86_400_000) as i64;
    let z = days + 719_468;
    let era = z.div_euclid(146_097);
    let doe = z - era * 146_097;
    let yoe = (doe - doe / 1460 + doe / 36_524 - doe / 146_096) / 365;
    let doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
    let mp = (5 * doy + 2) / 153;
    let d = doy - (153 * mp + 2) / 5 + 1;
    let m = if mp < 10 { mp + 3 } else { mp - 9 };
    format!("{:04}{:02}{:02}", yoe + era * 400 + i64::from(m <= 2), m, d)
}

/// A random 128-bit name, from the random seeds Rust's hash maps get.
fn random_id() -> String {
    use std::hash::{BuildHasher, Hasher};
    let mut out = String::new();
    for salt in 0..2u64 {
        let mut hasher = std::collections::hash_map::RandomState::new().build_hasher();
        hasher.write_u128(now_ms());
        hasher.write_u64(salt ^ u64::from(std::process::id()));
        out.push_str(&format!("{:016x}", hasher.finish()));
    }
    out
}

fn install_id() -> String {
    let path = data().join("install-id");
    if let Ok(id) = fs::read_to_string(&path) {
        if id.trim().len() == 32 {
            return id.trim().to_string();
        }
    }
    let id = random_id();
    let _ = fs::create_dir_all(data());
    let _ = fs::write(&path, &id);
    id
}

/// No names of people or their folders in what is sent.
fn scrub(text: &str) -> String {
    let mut text = text.to_string();
    for (var, put) in [("USERPROFILE", "%USERPROFILE%"), ("LOCALAPPDATA", "%LOCALAPPDATA%"), ("APPDATA", "%APPDATA%")] {
        if let Some(value) = std::env::var_os(var) {
            let value = value.to_string_lossy().to_string();
            if value.len() > 3 {
                text = text.replace(&value, put).replace(&value.replace('\\', "/"), put);
            }
        }
    }
    if let Ok(user) = std::env::var("USERNAME") {
        if user.len() > 2 {
            text = text.replace(&user, "user");
        }
    }
    text
}

/// One line in today's event log. Kept on this PC whether or not it is ever sent.
fn event(kind: &str, mut fields: Value) {
    let Some(map) = fields.as_object_mut() else { return };
    map.insert("v".into(), json!(1));
    map.insert("t".into(), json!(now_ms() as u64));
    map.insert("kind".into(), json!(kind));
    map.insert("install".into(), json!(install_id()));
    map.insert("from".into(), json!("launcher"));
    if let Some(version) = current_version(&root()) {
        map.insert("app".into(), json!(version));
    }
    if let Ok(session) = std::env::var("COMMAND_STUDIO_SESSION") {
        map.insert("session".into(), json!(session));
    }
    let line = scrub(&fields.to_string());
    let _ = fs::create_dir_all(logs());
    if let Ok(mut file) = fs::OpenOptions::new().create(true).append(true).open(logs().join(format!("events-{}.jsonl", today()))) {
        let _ = writeln!(file, "{line}");
    }
}

#[cfg(windows)]
fn hidden(command: &mut Command) -> &mut Command {
    use std::os::windows::process::CommandExt;
    command.creation_flags(0x0800_0000) // CREATE_NO_WINDOW
}
#[cfg(not(windows))]
fn hidden(command: &mut Command) -> &mut Command {
    command
}

fn run(program: &str, args: &[&str]) -> Result<String, String> {
    let out = hidden(&mut Command::new(program)).args(args).stdin(Stdio::null()).output().map_err(|e| format!("{program}: {e}"))?;
    if out.status.success() {
        Ok(String::from_utf8_lossy(&out.stdout).to_string())
    } else {
        Err(format!("{program} failed: {}", String::from_utf8_lossy(&out.stderr).trim()))
    }
}

fn curl_get(url: &str, to: Option<&Path>) -> Result<Vec<u8>, String> {
    let mut args = vec!["-fsSL", "--retry", "2", "--connect-timeout", "15", "-A", "CommandEngineStudio"];
    let path;
    if let Some(to) = to {
        path = to.display().to_string();
        args.extend(["-o", &path]);
    } else {
        args.extend(["--max-time", "30"]);
    }
    args.push(url);
    let out = hidden(&mut Command::new("curl.exe")).args(&args).stdin(Stdio::null()).output().map_err(|e| format!("curl: {e}"))?;
    if out.status.success() { Ok(out.stdout) } else { Err(format!("download failed: {url}: {}", String::from_utf8_lossy(&out.stderr).trim())) }
}

fn curl_post(url: &str, file: &Path, kind: &str) -> Result<String, String> {
    let body = format!("@{}", file.display());
    let header = format!("X-Install: {}", install_id());
    let out = hidden(&mut Command::new("curl.exe"))
        .args(["-fsS", "--max-time", "60", "-A", "CommandEngineStudio", "-H", &format!("Content-Type: {kind}"), "-H", &header, "--data-binary", &body, url])
        .stdin(Stdio::null()).output().map_err(|e| format!("curl: {e}"))?;
    if out.status.success() { Ok(String::from_utf8_lossy(&out.stdout).to_string()) } else { Err(format!("upload failed: {}", String::from_utf8_lossy(&out.stderr).trim())) }
}

fn sha256_file(path: &Path) -> Result<String, String> {
    let mut file = fs::File::open(path).map_err(|e| format!("{}: {e}", path.display()))?;
    let mut hasher = Sha256::new();
    let mut buffer = vec![0u8; 1 << 20];
    loop {
        let n = file.read(&mut buffer).map_err(|e| e.to_string())?;
        if n == 0 {
            break;
        }
        hasher.update(&buffer[..n]);
    }
    Ok(hasher.finalize().iter().map(|b| format!("{b:02x}")).collect())
}

/// 0.3.10 is newer than 0.3.9.
fn newer(a: &str, b: &str) -> bool {
    let parts = |v: &str| v.trim_start_matches('v').split(['.', '-']).map(|p| p.parse::<u64>().unwrap_or(0)).collect::<Vec<_>>();
    parts(a) > parts(b)
}

fn message(text: &str) {
    #[cfg(windows)]
    {
        #[link(name = "user32")]
        extern "system" {
            fn MessageBoxW(window: *mut std::ffi::c_void, text: *const u16, title: *const u16, kind: u32) -> i32;
        }
        let wide = |s: &str| s.encode_utf16().chain(Some(0)).collect::<Vec<u16>>();
        // Safe: both strings end in 0 and outlive the call.
        unsafe { MessageBoxW(std::ptr::null_mut(), wide(text).as_ptr(), wide(NAME).as_ptr(), 0x40) };
    }
    #[cfg(not(windows))]
    eprintln!("{text}");
}

fn unzip(zip: &Path, into: &Path) -> Result<(), String> {
    fs::create_dir_all(into).map_err(|e| format!("{}: {e}", into.display()))?;
    run("tar.exe", &["-xf", &zip.display().to_string(), "-C", &into.display().to_string()]).map(|_| ())
}

// ---------- start ----------

fn launch(args: &[String]) -> i32 {
    let root = root();
    apply_pending(&root);
    let Some(version) = current_version(&root) else {
        message("Command Engine Studio is not installed here. Run its Setup file.");
        return 1;
    };
    let app = root.join(format!("app-{version}"));
    let engine = app.join("ces-engine.exe");
    // the window: a pack, or its project folder (a release template runs one with --path)
    let pack = app.join("studio.pck");
    let window = app.join("window");
    let opening: [&std::ffi::OsStr; 2] = if pack.is_file() { ["--main-pack".as_ref(), pack.as_os_str()] } else { ["--path".as_ref(), window.as_os_str()] };
    if !engine.is_file() || !(pack.is_file() || window.join("project.godot").is_file()) {
        message(&format!("Command Engine Studio {version} is incomplete. Run its Setup file again."));
        return 1;
    }
    let session = random_id();
    std::env::set_var("COMMAND_STUDIO_SESSION", &session);
    let godot_log = logs().join(format!("godot-{}-{}.log", today(), &session[..8]));
    let _ = fs::create_dir_all(logs());
    event("session_start", json!({
        "launcher": env!("CARGO_PKG_VERSION"),
        "cpu": std::env::var("PROCESSOR_IDENTIFIER").unwrap_or_default(),
        "threads": std::thread::available_parallelism().map_or(0, |n| n.get()),
        "send_logs": settings()["send_logs"].as_bool(),
    }));
    // what was not sent yet goes now, beside the studio, at low priority
    if settings()["send_logs"].as_bool() == Some(true) {
        if let Ok(me) = std::env::current_exe() {
            let _ = hidden(&mut Command::new(me)).arg("--upload").stdin(Stdio::null()).stdout(Stdio::null()).stderr(Stdio::null()).spawn();
        }
    }
    let started = std::time::Instant::now();
    let status = Command::new(&engine)
        .args(opening).arg("--log-file").arg(&godot_log)
        .args(args)
        .env("COMMAND_STUDIO_INSTALL", &root)
        .env("COMMAND_STUDIO_DATA", data())
        .env("COMMAND_STUDIO_VERSION", &version)
        .env("COMMAND_STUDIO_LAUNCHER", std::env::current_exe().unwrap_or_default())
        .current_dir(&app)
        .status();
    let seconds = started.elapsed().as_secs();
    match status {
        Ok(status) => {
            let code = status.code().unwrap_or(-1);
            event("session_end", json!({ "code": code, "seconds": seconds }));
            if code != 0 {
                let tail = fs::read_to_string(&godot_log).unwrap_or_default();
                let tail: Vec<&str> = tail.lines().rev().take(60).collect();
                event("crash", json!({ "code": code, "seconds": seconds, "log_tail": tail.into_iter().rev().collect::<Vec<_>>().join("\n") }));
            }
            code
        }
        Err(error) => {
            event("start_failed", json!({ "error": error.to_string() }));
            message(&format!("Command Engine Studio could not start: {error}"));
            1
        }
    }
}

/// A downloaded update becomes the current version; this program too, if the update has a new one.
fn apply_pending(root: &Path) {
    let pending = data().join("pending.json");
    let wanted = read_json(&pending);
    let Some(version) = wanted["version"].as_str() else { return };
    let app = root.join(format!("app-{version}"));
    if read_json(&app.join("version.json"))["version"].as_str() != Some(version) {
        let _ = fs::remove_file(&pending);
        return;
    }
    let previous = current_version(root);
    if fs::write(root.join("current.txt.new"), version).and_then(|()| fs::rename(root.join("current.txt.new"), root.join("current.txt"))).is_err() {
        return;
    }
    let _ = fs::remove_file(&pending);
    // a running program can be renamed on Windows, not written over
    let mine = root.join(format!("{NAME}.exe"));
    let theirs = app.join("command-studio.exe");
    if theirs.is_file() && sha256_file(&theirs).ok() != sha256_file(&mine).ok() {
        let old = root.join(format!("{NAME}.old.exe"));
        let _ = fs::remove_file(&old);
        if fs::rename(&mine, &old).is_ok() && fs::copy(&theirs, &mine).is_err() {
            let _ = fs::rename(&old, &mine);
        }
    }
    // keep the new one and the one before; remove older ones
    if let Ok(entries) = fs::read_dir(root) {
        for entry in entries.flatten() {
            let name = entry.file_name().to_string_lossy().to_string();
            let Some(other) = name.strip_prefix("app-") else { continue };
            if other != version && Some(other) != previous.as_deref() {
                let _ = fs::remove_dir_all(entry.path());
            }
        }
    }
    event("updated", json!({ "from": previous, "to": version }));
}

// ---------- updates ----------

/// Where releases are: GitHub's for the project, or release.json "update_url" (an https address, or this PC itself for tests).
fn releases() -> String {
    let own = release()["update_url"].as_str().map(|url| url.trim_end_matches('/').to_string());
    own.filter(|url| url.starts_with("https://") || url.starts_with("http://127.0.0.1:"))
        .unwrap_or_else(|| format!("https://github.com/{}/releases", repo()))
}

fn latest() -> Result<Value, String> {
    let url = format!("{}/latest/download/latest.json", releases());
    serde_json::from_slice(&curl_get(&url, None)?).map_err(|e| format!("latest.json: {e}"))
}

fn check() -> Result<Value, String> {
    let current = current_version(&root()).unwrap_or_default();
    let latest = latest()?;
    let newest = latest["version"].as_str().unwrap_or("").to_string();
    let pending = read_json(&data().join("pending.json"))["version"].as_str().map(str::to_string);
    Ok(json!({
        "current": current, "latest": newest, "update": newer(&newest, &current),
        "ready": pending.as_deref() == Some(newest.as_str()), "notes": latest["notes"],
    }))
}

fn download() -> Result<Value, String> {
    let root = root();
    let current = current_version(&root).unwrap_or_default();
    let latest = latest()?;
    let version = latest["version"].as_str().ok_or("latest.json has no version")?.to_string();
    if !newer(&version, &current) {
        return Ok(json!({ "current": current, "latest": version, "update": false }));
    }
    if version.is_empty() || version.split('.').any(|part| part.parse::<u64>().is_err()) {
        return Err(format!("not a version: {version}"));
    }
    let app = root.join(format!("app-{version}"));
    if read_json(&app.join("version.json"))["version"].as_str() != Some(version.as_str()) {
        let zip_name = latest["zip"].as_str().ok_or("latest.json has no zip")?;
        let want = latest["sha256"].as_str().ok_or("latest.json has no sha256")?.to_lowercase();
        if zip_name.contains(['/', '\\']) {
            return Err("bad zip name".into());
        }
        let staging = data().join("staging");
        fs::create_dir_all(&staging).map_err(|e| e.to_string())?;
        let part = staging.join(format!("{zip_name}.part"));
        curl_get(&format!("{}/download/v{version}/{zip_name}", releases()), Some(&part))?;
        let got = sha256_file(&part)?;
        if got != want {
            let _ = fs::remove_file(&part);
            event("update_failed", json!({ "to": version, "error": "sha256 mismatch" }));
            return Err(format!("the download does not match its checksum ({got})"));
        }
        let unpacked = root.join(format!("app-{version}.new"));
        let _ = fs::remove_dir_all(&unpacked);
        unzip(&part, &unpacked)?;
        let _ = fs::remove_file(&part);
        if read_json(&unpacked.join("version.json"))["version"].as_str() != Some(version.as_str()) {
            let _ = fs::remove_dir_all(&unpacked);
            return Err("the download is not that version".into());
        }
        let _ = fs::remove_dir_all(&app);
        fs::rename(&unpacked, &app).map_err(|e| e.to_string())?;
    }
    write_json(&data().join("pending.json"), &json!({ "version": version }))?;
    event("update_ready", json!({ "from": current, "to": version }));
    Ok(json!({ "current": current, "latest": version, "update": true, "ready": true, "restart": true }))
}

// ---------- logs ----------

fn consent(answer: Option<&str>) -> Result<Value, String> {
    let mut all = settings();
    if !all.is_object() {
        all = json!({});
    }
    if let Some(answer) = answer {
        let yes = matches!(answer, "yes" | "true" | "1" | "on");
        all["send_logs"] = json!(yes);
        all["asked"] = json!(true);
        write_json(&data().join("settings.json"), &all)?;
        event("consent", json!({ "send_logs": yes }));
    }
    Ok(json!({ "send_logs": all["send_logs"], "asked": all["asked"], "logs": logs() }))
}

/// Sends what was logged since last time, if the person allowed it. Removes logs older than two weeks.
fn upload() -> Result<Value, String> {
    let logs = logs();
    let entries: Vec<_> = fs::read_dir(&logs).map(|read| read.flatten().collect()).unwrap_or_default();
    let old = SystemTime::now() - Duration::from_secs(KEEP_LOG_DAYS * 86_400);
    for entry in &entries {
        if entry.metadata().and_then(|m| m.modified()).is_ok_and(|time| time < old) {
            let _ = fs::remove_file(entry.path());
        }
    }
    if settings()["send_logs"].as_bool() != Some(true) {
        return Ok(json!({ "sent": 0, "why": "not allowed" }));
    }
    let Some(url) = log_url() else { return Ok(json!({ "sent": 0, "why": "no log address in release.json" })) };
    let sent_path = data().join("sent.json");
    let mut sent = read_json(&sent_path);
    if !sent.is_object() {
        sent = json!({});
    }
    let mut total = 0u64;
    let mut names: Vec<_> = entries.iter().map(|e| e.file_name().to_string_lossy().to_string()).filter(|n| n.starts_with("events-") && n.ends_with(".jsonl")).collect();
    names.sort();
    for name in names {
        let path = logs.join(&name);
        let done = sent[&name].as_u64().unwrap_or(0);
        let mut file = fs::File::open(&path).map_err(|e| e.to_string())?;
        let size = file.metadata().map_err(|e| e.to_string())?.len();
        if size <= done {
            continue;
        }
        file.seek(SeekFrom::Start(done)).map_err(|e| e.to_string())?;
        let mut new = Vec::new();
        file.read_to_end(&mut new).map_err(|e| e.to_string())?;
        // whole lines only: one may be being written
        let Some(end) = new.iter().rposition(|&b| b == b'\n') else { continue };
        let body = data().join("staging").join("upload.jsonl");
        let _ = fs::create_dir_all(body.parent().unwrap());
        fs::write(&body, &new[..=end]).map_err(|e| e.to_string())?;
        curl_post(&format!("{url}/v1/events"), &body, "application/x-ndjson")?;
        let _ = fs::remove_file(&body);
        sent[&name] = json!(done + end as u64 + 1);
        total += end as u64 + 1;
        write_json(&sent_path, &sent)?;
    }
    Ok(json!({ "sent": total }))
}

/// A bundle of the recent logs, sent because the person pressed Send report (with or without the everyday yes).
fn send_report(note: &str) -> Result<Value, String> {
    let logs = logs();
    let staging = data().join("staging").join(format!("report-{}", &random_id()[..12]));
    fs::create_dir_all(&staging).map_err(|e| e.to_string())?;
    let mut entries: Vec<_> = fs::read_dir(&logs).map(|read| read.flatten().collect()).unwrap_or_default();
    entries.sort_by_key(|e| std::cmp::Reverse(e.metadata().and_then(|m| m.modified()).unwrap_or(UNIX_EPOCH)));
    for entry in entries.iter().take(8) {
        if let Ok(text) = fs::read_to_string(entry.path()) {
            let _ = fs::write(staging.join(entry.file_name()), scrub(&text));
        }
    }
    let _ = fs::write(staging.join("note.txt"), scrub(note));
    let _ = fs::write(staging.join("about.json"), json!({ "install": install_id(), "app": current_version(&root()), "launcher": env!("CARGO_PKG_VERSION") }).to_string());
    let zip = staging.with_extension("zip");
    run("tar.exe", &["-a", "-cf", &zip.display().to_string(), "-C", &staging.display().to_string(), "."])?;
    let _ = fs::remove_dir_all(&staging);
    event("report", json!({ "bytes": fs::metadata(&zip).map_or(0, |m| m.len()) }));
    match log_url() {
        Some(url) => {
            let reply = curl_post(&format!("{url}/v1/report"), &zip, "application/zip")?;
            let _ = fs::remove_file(&zip);
            Ok(json!({ "sent": true, "reply": reply.trim() }))
        }
        None => Ok(json!({ "sent": false, "saved": zip })),
    }
}

// ---------- install and remove ----------

fn setup_main(args: &[String]) -> i32 {
    let flag = |name: &str| args.iter().any(|arg| arg == name);
    let chosen = args.iter().position(|arg| arg == "--root").and_then(|at| args.get(at + 1)).map(PathBuf::from);
    let quiet = flag("--quiet");
    match setup(chosen, !flag("--no-shortcuts")) {
        Ok((root, version)) => {
            if quiet {
                println!("{}", json!({ "installed": version, "root": root }));
            } else {
                let _ = Command::new(root.join(format!("{NAME}.exe"))).spawn();
            }
            0
        }
        Err(error) => {
            if quiet { println!("{}", json!({ "error": error })) } else { message(&format!("Setup failed: {error}")) }
            1
        }
    }
}

/// The payload is a zip of one app folder, put at the end of this program: [program][zip][offset as 8 bytes][CESPAYLD].
fn payload(into: &Path) -> Result<(), String> {
    let me = std::env::current_exe().map_err(|e| e.to_string())?;
    let mut file = fs::File::open(&me).map_err(|e| e.to_string())?;
    let size = file.metadata().map_err(|e| e.to_string())?.len();
    let mut tail = [0u8; 16];
    file.seek(SeekFrom::End(-16)).map_err(|e| e.to_string())?;
    file.read_exact(&mut tail).map_err(|e| e.to_string())?;
    if &tail[8..] != MAGIC {
        return Err("this Setup file holds no studio (it may be damaged; download it again)".into());
    }
    let start = u64::from_le_bytes(tail[..8].try_into().unwrap());
    if start >= size - 16 {
        return Err("damaged Setup file".into());
    }
    file.seek(SeekFrom::Start(start)).map_err(|e| e.to_string())?;
    let mut zip = fs::File::create(into).map_err(|e| e.to_string())?;
    std::io::copy(&mut file.take(size - 16 - start), &mut zip).map_err(|e| e.to_string())?;
    Ok(())
}

fn setup(chosen: Option<PathBuf>, shortcuts: bool) -> Result<(PathBuf, String), String> {
    let root = chosen.unwrap_or_else(|| local_app_data().join("Programs").join(NAME));
    fs::create_dir_all(&root).map_err(|e| format!("{}: {e}", root.display()))?;
    let staging = data().join("staging");
    fs::create_dir_all(&staging).map_err(|e| e.to_string())?;
    let zip = staging.join("setup.zip");
    payload(&zip)?;
    let unpacked = root.join("app-installing");
    let _ = fs::remove_dir_all(&unpacked);
    unzip(&zip, &unpacked)?;
    let _ = fs::remove_file(&zip);
    let about = read_json(&unpacked.join("version.json"));
    let version = about["version"].as_str().ok_or("the payload has no version.json")?.to_string();
    let app = root.join(format!("app-{version}"));
    let _ = fs::remove_dir_all(&app);
    fs::rename(&unpacked, &app).map_err(|e| e.to_string())?;
    let launcher = root.join(format!("{NAME}.exe"));
    let _ = fs::remove_file(root.join(format!("{NAME}.old.exe")));
    if launcher.exists() {
        let _ = fs::rename(&launcher, root.join(format!("{NAME}.old.exe")));
    }
    fs::copy(app.join("command-studio.exe"), &launcher).map_err(|e| format!("{}: {e}", launcher.display()))?;
    if app.join("release.json").is_file() {
        fs::copy(app.join("release.json"), root.join("release.json")).map_err(|e| e.to_string())?;
    }
    fs::write(root.join("current.txt"), &version).map_err(|e| e.to_string())?;
    let _ = install_id();
    if shortcuts {
        let target = launcher.display().to_string();
        let (links, key) = (links(), key());
        for link in &links {
            let script = format!("$s=(New-Object -ComObject WScript.Shell).CreateShortcut('{}');$s.TargetPath='{}';$s.WorkingDirectory='{}';$s.Save()",
                link.replace('\'', "''"), target.replace('\'', "''"), root.display().to_string().replace('\'', "''"));
            let _ = run("powershell.exe", &["-NoProfile", "-NonInteractive", "-Command", &script]);
        }
        let uninstall = format!("\"{target}\" --uninstall");
        for (name, kind, value) in [
            ("DisplayName", "REG_SZ", NAME.to_string()), ("DisplayVersion", "REG_SZ", version.clone()), ("Publisher", "REG_SZ", "Command".to_string()),
            ("InstallLocation", "REG_SZ", root.display().to_string()), ("DisplayIcon", "REG_SZ", target.clone()), ("UninstallString", "REG_SZ", uninstall),
            ("NoModify", "REG_DWORD", "1".to_string()), ("NoRepair", "REG_DWORD", "1".to_string()),
        ] {
            let _ = run("reg.exe", &["add", &key, "/v", name, "/t", kind, "/d", &value, "/f"]);
        }
        // what this install made, so that removing it takes away those and nothing of another install
        let made = json!({ "links": links, "key": key });
        fs::write(root.join("made.json"), made.to_string()).map_err(|e| e.to_string())?;
    }
    event("installed", json!({ "version": version, "shortcuts": shortcuts }));
    Ok((root, version))
}

/// The Apps list entry: COMMAND_STUDIO_REG_KEY (under HKCU\Software\) for a test install.
fn key() -> String {
    std::env::var("COMMAND_STUDIO_REG_KEY").ok().filter(|key| key.starts_with(r"HKCU\Software\")).unwrap_or_else(|| KEY.to_string())
}

/// The Start menu and desktop shortcuts: where Windows keeps them (a desktop may be in OneDrive), or in COMMAND_STUDIO_LINKS for a test.
fn links() -> Vec<String> {
    if let Ok(folder) = std::env::var("COMMAND_STUDIO_LINKS") {
        return vec![format!(r"{folder}\menu-{NAME}.lnk"), format!(r"{folder}\desktop-{NAME}.lnk")];
    }
    let folder = |which: &str| {
        let out = run("powershell.exe", &["-NoProfile", "-NonInteractive", "-Command", &format!("[Environment]::GetFolderPath('{which}')")]);
        out.ok().map(|text| text.trim().to_string()).filter(|text| !text.is_empty())
    };
    [folder("Programs"), folder("DesktopDirectory")].into_iter().flatten().map(|dir| format!(r"{dir}\{NAME}.lnk")).collect()
}

fn uninstall(purge: bool) -> i32 {
    let root = root();
    if !root.join("current.txt").is_file() {
        message("This is not an installed Command Engine Studio.");
        return 1;
    }
    event("uninstalled", json!({ "purge": purge }));
    // an install from before made.json (0.3.0), in the usual place, made the usual shortcuts and Apps list entry
    let usual = root == local_app_data().join("Programs").join(NAME);
    let made = fs::read_to_string(root.join("made.json")).ok().and_then(|text| serde_json::from_str::<Value>(&text).ok())
        .or_else(|| usual.then(|| json!({ "key": key(), "links": links() })));
    if let Some(made) = made {
        if let Some(key) = made["key"].as_str().filter(|key| key.starts_with(r"HKCU\Software\")) {
            let _ = run("reg.exe", &["delete", key, "/f"]);
        }
        for link in made["links"].as_array().into_iter().flatten().filter_map(Value::as_str).filter(|link| link.ends_with(&format!("{NAME}.lnk"))) {
            let _ = fs::remove_file(link);
        }
    }
    // this program is in the folder: a second one removes it once this has ended
    let mut what = format!("ping -n 3 127.0.0.1 >nul & rmdir /s /q \"{}\"", root.display());
    if purge {
        what.push_str(&format!(" & rmdir /s /q \"{}\"", data().display()));
    }
    let mut cmd = Command::new("cmd.exe");
    #[cfg(windows)]
    {
        // cmd reads its own quotes: hand it the line as it is, not as Rust would quote it for other programs
        use std::os::windows::process::CommandExt;
        cmd.raw_arg(format!("/c {what}"));
    }
    #[cfg(not(windows))]
    cmd.args(["/c", &what]);
    let _ = hidden(&mut cmd).current_dir(std::env::temp_dir()).spawn();
    0
}
