//! One running game: the engine's process, the link to the agent script inside it, and what it printed.
use super::own::Real;
use super::own;
use serde_json::{json, Value};
use std::io::{BufRead, BufReader, Read, Write};
use std::net::{TcpListener, TcpStream};
use std::path::{Path, PathBuf};
use std::process::{Child, ChildStderr, ChildStdin, ChildStdout, Command, Stdio};
use std::sync::{Arc, Mutex, MutexGuard, PoisonError};
use std::thread::JoinHandle;
use std::time::{Duration, Instant, SystemTime};

const DRIVER: &str = include_str!("driver.gd");

#[derive(Clone, PartialEq, Default)]
pub struct Options {
    pub headless: bool,
    pub live: bool,
    pub seed: u64,
    /// So many copies at once, that all keep going; 0 or 1: one.
    pub copies: usize,
    pub check: bool,
    /// A model to look at in place of the game.
    pub show: Option<String>,
    /// With no saves from before, and none left after.
    pub test: bool,
}

impl Options {
    pub fn differs(&self, other: &Options) -> &'static str {
        match () {
            () if self.headless != other.headless => "headless",
            () if self.live != other.live => "live",
            () if self.seed != other.seed => "seed",
            () => "in",
        }
    }
}

pub struct Game {
    pub project: PathBuf,
    pub options: Options,
    started: SystemTime,
    watched_worlds: Vec<PathBuf>,
    child: Child,
    link: BufReader<TcpStream>,
    log: Log,
    /// How many answers it has given.
    heard: usize,
    /// The other copies.
    others: Vec<Game>,
}

fn drawing_limit(windowed_mac: bool, heard: usize, limit: Duration) -> Duration {
    // The handshake precedes compilation of scene-specific pipelines on the first draw.
    if windowed_mac && heard == 1 { limit.max(Duration::from_secs(60)) } else { limit }
}

impl Drop for Game {
    fn drop(&mut self) {
        self.end();
        if self.options.test {
            let _ = own::remove(&self.project.join(".command").join(home(&self.options, 1)));
        }
    }
}

/// The engines that run. Each reads its stdin, and ends when that closes: when these tools end, however they do, or `end_all` is called.
static RUNNING: Mutex<Vec<(u32, ChildStdin)>> = Mutex::new(Vec::new());

fn running() -> MutexGuard<'static, Vec<(u32, ChildStdin)>> {
    RUNNING.lock().unwrap_or_else(PoisonError::into_inner)
}

/// Ends every game, also one that no longer answers: whoever waits for it hears that it has ended.
pub fn end_all() {
    running().clear();
}

fn kill(child: &mut Child) {
    let _ = child.kill();
    let _ = child.wait();
    running().retain(|(id, _)| *id != child.id());
}

/// What an engine has printed since it was last asked.
// (the last: whose a person plays)
#[derive(Clone, Default)]
struct Log(Arc<Mutex<Said>>, Arc<Mutex<Vec<JoinHandle<()>>>>, Option<PathBuf>);

#[derive(Default)]
struct Said {
    lines: Vec<String>,
    /// So many are kept: of what it prints, of warnings, and of mistakes, that no number of others may crowd out.
    kept: [usize; 3],
    /// The answer each way has come to: the driver says so on both before it gives one.
    come: [usize; 2],
}

const KEPT: usize = 20_000;

impl Log {
    fn lock(&self) -> MutexGuard<'_, Said> {
        self.0.lock().unwrap_or_else(PoisonError::into_inner)
    }

    fn listen(&self, out: ChildStdout, wrong: ChildStderr) {
        let mut readers = self.1.lock().unwrap_or_else(PoisonError::into_inner);
        readers.push(self.reader(out, 0));
        readers.push(self.reader(wrong, 1));
    }

    fn reader(&self, from: impl Read + Send + 'static, way: usize) -> JoinHandle<()> {
        let log = self.clone();
        std::thread::spawn(move || {
            let mut from = BufReader::new(from);
            let mut kind = 0;
            loop {
                let mut line = Vec::new();
                if !matches!((&mut from).take(1 << 16).read_until(b'\n', &mut line), Ok(1..)) {
                    return;
                }
                let line = String::from_utf8_lossy(&line).trim_end().to_string();
                let mut said = log.lock();
                if let Some(number) = line.strip_prefix("ces answers ").and_then(|number| number.parse().ok()) {
                    said.come[way] = number;
                    continue;
                }
                if let Some(project) = log.2.as_ref().filter(|_| line == "ces hears a person") {
                    super::person::ask(project);
                    continue;
                }
                if !line.starts_with("   ") { // (more about the one before)
                    kind = if !wrong(&line) { 0 } else if line.contains("WARNING:") { 1 } else { 2 };
                }
                if said.kept[kind] < KEPT {
                    said.kept[kind] += 1;
                    said.lines.push(line);
                }
            }
        })
    }

    /// All of it, once the engine is gone.
    fn rest(&self) -> Vec<String> {
        let end = Instant::now() + Duration::from_secs(2); // (what it started may still hold its end)
        for reader in std::mem::take(&mut *self.1.lock().unwrap_or_else(PoisonError::into_inner)) {
            while !reader.is_finished() && Instant::now() < end {
                std::thread::sleep(Duration::from_millis(1));
            }
        }
        self.take()
    }

    fn take(&self) -> Vec<String> {
        let mut said = self.lock();
        said.kept = [0; 3];
        std::mem::take(&mut said.lines)
    }
}

// Only the tools build can authorize a different runtime. A project, launcher
// or its sibling manifest cannot supply its own approval.
fn approved_override(program: &Path, project: Option<&Path>, pins: [&str; 4]) -> Result<(), String> {
    use super::graphics::{verify_digest, Kit};
    let [entry, profiles, graphics, graph] = pins;
    let dir = program.parent().filter(|p| p.ends_with("Contents/MacOS"))
        .ok_or("COMMAND_ENGINE needs an approved Studio app")?;
    if !program.is_absolute() || program.real().as_deref().ok() != Some(program)
        || project.is_some_and(|root| program.starts_with(root)) {
        return Err("invalid COMMAND_ENGINE path".into());
    }
    verify_digest(program, &Value::from(entry), "Studio executable")?;
    let marker = super::build::profile_marker(program);
    if profiles.is_empty() {
        if !matches!(marker.symlink_metadata(), Err(e) if e.kind() == std::io::ErrorKind::NotFound) {
            return Err("unexpected Studio profiles".into());
        }
    } else {
        verify_digest(&marker, &Value::from(profiles), "Studio profiles")?;
    }
    let meta = dir.with_file_name("Resources").join("command-graphics.json");
    verify_digest(&meta, &Value::from(graphics), "Studio graphics metadata")?;
    let kit = Kit::read(program, project.unwrap_or(dir))?.ok_or("missing Studio graphics")?;
    kit.require_graph(graph)?;
    super::build::mac_roster(program, super::build::HOST_ARCH)?;
    Ok(())
}

fn selected_override(project: Option<&Path>) -> Result<Option<PathBuf>, String> {
    let Some(path) = std::env::var_os("COMMAND_ENGINE") else { return Ok(None) };
    let path = PathBuf::from(path);
    approved_override(&path, project, [
        option_env!("COMMAND_MAC_OVERRIDE_ENTRY_SHA256").unwrap_or(""),
        option_env!("COMMAND_MAC_OVERRIDE_PROFILES_SHA256").unwrap_or(""),
        option_env!("COMMAND_MAC_OVERRIDE_GRAPHICS_SHA256").unwrap_or(""),
        option_env!("COMMAND_MAC_OVERRIDE_GRAPH_SHA256").unwrap_or(""),
    ])?;
    Ok(Some(path))
}

pub fn engine() -> Result<PathBuf, String> {
    if let Some(path) = selected_override(None)? {
        return Ok(path);
    }
    let exe = std::env::current_exe().map_err(|error| error.to_string())?;
    // the Windows edition: the console ces.exe runs games with the engine program beside it
    let engine = exe.with_file_name("ces-engine.exe");
    if cfg!(windows) && exe.file_stem().is_some_and(|stem| stem == "ces") && engine.is_file() {
        return Ok(engine);
    }
    launcher_for(exe)
}

fn launcher_for(exe: PathBuf) -> Result<PathBuf, String> {
    // A Build All launcher execs one of its siblings. Export the launcher even when
    // this particular invocation runs an optimized sibling.
    let profile = matches!(exe.extension().and_then(|s| s.to_str()), Some("portable" | "m3" | "m5" | "avx2"));
    let launcher = exe.with_extension("");
    let studio = launcher.ends_with("Contents/MacOS/Command Engine Studio");
    if profile && (studio || launcher.file_name() == Some("game".as_ref())) {
        if !launcher.is_file() || !super::build::profile_marker(&launcher).is_file() {
            return Err("incomplete Studio CPU kit".into());
        }
        return Ok(launcher);
    }
    Ok(exe)
}

/// The game's own files: not the engine's caches, nor what it writes beside assets.
fn files(folder: &Path, found: &mut Vec<(PathBuf, SystemTime)>) {
    for entry in std::fs::read_dir(folder).into_iter().flatten().flatten() {
        let name = entry.file_name();
        let name = name.to_string_lossy();
        if name.starts_with('.') || name.ends_with(".import") || name.ends_with(".uid") {
            continue;
        }
        let Ok(kind) = entry.file_type() else { continue };
        if kind.is_symlink() {
            continue; // (`ready` tells of it)
        }
        if kind.is_dir() {
            // (a made world is the game's, though the engine is not to import it)
            if !entry.path().join(".gdignore").exists() || entry.path().join("world.json").exists() {
                files(&entry.path(), found);
            }
        } else {
            let time = entry.metadata().and_then(|data| data.modified()).unwrap_or(SystemTime::UNIX_EPOCH);
            found.push((entry.path(), time));
        }
    }
}

pub fn all_files(project: &Path) -> Vec<(PathBuf, SystemTime)> {
    let mut found = Vec::new();
    files(project, &mut found);
    found.sort();
    found
}

pub fn ends(path: &Path, with: &[&str]) -> bool {
    path.extension().and_then(|end| end.to_str()).is_some_and(|end| with.iter().any(|kind| end.eq_ignore_ascii_case(kind)))
}

/// Files the engine loads by way of what it makes of them (binding/command_files.cpp).
const ASSETS: [&str; 15] = ["png", "jpg", "jpeg", "webp", "svg", "wav", "ogg", "mp3", "ttf", "otf", "woff", "woff2", "glb", "gltf", "fbx"];
/// Those it does not read, and what to save them as.
const OTHER_ASSETS: [(&str, &str); 12] = [("blend", "glb"), ("obj", "glb"), ("stl", "glb"), ("bmp", "png"), ("tga", "png"), ("exr", "png"), ("hdr", "png"), ("dds", "png"), ("ktx", "png"),
    ("dae", "glb"), ("aiff", "wav"), ("flac", "ogg")];

/// The named classes of the game's scripts, as the engine reads them.
/// A file's place as the engine names it: `res://` and forward slashes, on Windows too.
pub fn res(project: &Path, path: &Path) -> String {
    let inside = path.strip_prefix(project).unwrap_or(path);
    let parts: Vec<String> = inside.components().map(|part| part.as_os_str().to_string_lossy().into_owned()).collect();
    format!("res://{}", parts.join("/"))
}

fn classes<'a>(project: &Path, files: impl Iterator<Item = &'a PathBuf>) -> String {
    let word = |line: &str, start: &str| line.strip_prefix(start).map(|rest| rest.split('#').next().unwrap_or("").trim().to_string());
    let mut list = Vec::new();
    for path in files.filter(|path| ends(path, &["gd"])) {
        let Ok(text) = own::read_text(path) else { continue };
        let Some(class) = text.lines().find_map(|line| word(line.trim_start().trim_start_matches("@abstract "), "class_name ")) else { continue };
        let name = class.split_whitespace().next().unwrap_or("").to_string();
        let place = res(project, path);
        let has = |mark: &str| text.lines().any(|line| line.trim_start().starts_with(mark));
        list.push(format!("{{\n\"base\": &\"{}\",\n\"class\": &\"{name}\",\n\"icon\": \"\",\n\"is_abstract\": {},\n\"is_tool\": {},\n\"language\": &\"GDScript\",\n\"path\": \"{place}\"\n}}",
            base(project, &text, 0), has("@abstract class_name"), has("@tool")));
    }
    format!("list=[{}]\n", list.join(", "))
}

/// What a script extends: a class's name, followed through scripts named by their place.
fn base(project: &Path, text: &str, depth: usize) -> String {
    let Some(rest) = text.lines().find_map(|line| {
        let line = line.trim_start();
        line.strip_prefix("extends ").or_else(|| line.contains("class_name ").then(|| line.split_once(" extends ")).flatten().map(|(_, rest)| rest))
    }) else { return "RefCounted".into() };
    let rest = rest.split('#').next().unwrap_or("").trim();
    let Some(place) = rest.strip_prefix('"').and_then(|rest| rest.split('"').next()) else { return rest.into() };
    match own::read_text(&project.join(place.trim_start_matches("res://"))) {
        Ok(text) if depth < 20 => text.lines().find_map(|line| line.strip_prefix("class_name ")).and_then(|rest| rest.split_whitespace().next())
            .map_or_else(|| base(project, &text, depth + 1), String::from),
        _ => "RefCounted".into(),
    }
}

pub fn prepare(project: &Path) -> Result<(PathBuf, PathBuf), String> {
    selected_override(Some(project))?;
    if !project.join("project.godot").is_file() {
        return Err(format!("{} is not a game: it has no project.godot (new_game makes one)", project.display()));
    }
    let folder = project.join(".command");
    let agent = folder.join("driver.gd");
    own::write(&agent, DRIVER)?;
    own::write(&folder.join(".gdignore"), "")?;
    Ok((folder, agent))
}

/// The engine, shut in (shut_in.sb): a game is someone's code, and a check of it runs it. Its saves and settings stay inside the project.
// Keep the game sandbox single-program. Resolve the same digest-pinned candidate
// before entering it. Pins come from the installed kit, never the exported project.
#[allow(dead_code)]
mod runtime {
    pub(super) fn resolve(exe: &Path, kit: &Path) -> Result<PathBuf, String> {
        let marker = super::super::build::profile_marker(kit);
        if !marker.exists() {
            return Ok(exe.to_owned());
        }
        let pins = super::own::read_text(&marker).map_err(|error| error.to_string())?;
        let forced = env::var_os("COMMAND_PORTABLE").as_deref() == Some("1".as_ref());
        let path = select(exe, detected(), forced, |candidate, profile| {
            let Some(pin) = pins.lines().filter_map(|s| s.split_once(' ')).find_map(|(key, hash)| (key == profile).then_some(hash)) else {
                return false;
            };
            if pin.len() != 64 || !pin.bytes().all(|b| b.is_ascii_hexdigit()) {
                return false;
            }
            super::super::graphics::verify_digest(candidate, &serde_json::json!(pin.to_ascii_lowercase()), "CPU profile").is_ok()
        }).map_err(|error| error.to_string())?;
        if env::var_os("COMMAND_SHOW_RUNTIME").is_some() {
            eprintln!("sandbox runtime {}", path.display());
        }
        Ok(path)
    }

    include!("../../engine/launch.rs");
}

fn command(program: &Path, project: &Path, folder: &Path, home: &str) -> Result<Command, String> {
    sandboxed(program, program, project, folder, home)
}

// Only the exported app smoke runs a pack. Project commands use their working directory.
fn app_command(program: &Path, kit: &Path, folder: &Path) -> Result<Command, String> {
    let mut start = sandboxed(program, kit, folder.parent().unwrap_or(folder), folder, "home")?;
    let contents = program.parent().and_then(Path::parent).ok_or("missing app contents")?;
    let mut pack = program.file_name().ok_or("missing app name")?.to_owned();
    pack.push(".pck");
    start.arg("--main-pack").arg(contents.join("Resources").join(pack));
    Ok(start)
}

fn sandboxed(program: &Path, kit: &Path, project: &Path, folder: &Path, home: &str) -> Result<Command, String> {
    let real = |path: &Path| path.real().map_err(|error| format!("{}: {error}", path.display()));
    let home = folder.join(home);
    let resolved = runtime::resolve(program, kit)?;
    if selected_override(Some(project))?.is_some_and(|selected| selected != kit) {
        return Err("Studio override changed before launch".into());
    }
    let graphics = super::graphics::Kit::read(kit, project)?;
    own::make_folder(&home)?;
    let mut command = shut_in(&real(&resolved)?, &real(project)?, graphics.is_some());
    command.env("HOME", &home).current_dir(project).stdin(Stdio::piped()).stdout(Stdio::piped()).stderr(Stdio::piped());
    Ok(command)
}

// Metal namespaces all three of its caches by bundle ID. Pass the correct
// parent to the existing policy, keeping the same three leaf permissions.
// Never let a game's bundle metadata select an arbitrary cache directory.
#[cfg(target_os = "macos")]
fn metal_cache(cache: &Path, id: &str) -> PathBuf {
    match id {
        "studio.command-engine" | "local.command.studio" | "local.command.studio.worldbuilder" | "game.highwater" | "game.world-builder" => cache.join(id),
        _ => cache.to_owned(),
    }
}

#[cfg(target_os = "macos")]
fn shut_in(program: &Path, project: &Path, mesa: bool) -> Command {
    extern "C" {
        fn sandbox_check(process: i32, operation: *const std::ffi::c_char, kind: i32, ...) -> i32;
    }
    // Safe: it only tells. One who is shut in already cannot be again: what holds the tools holds the game.
    if unsafe { sandbox_check(std::process::id() as i32, std::ptr::null(), 0) } != 0 {
        return Command::new(program);
    }
    let mut command = Command::new("/usr/bin/sandbox-exec");
    let cache = Command::new("/usr/bin/getconf").arg("DARWIN_USER_CACHE_DIR").output().map(|out| String::from_utf8_lossy(&out.stdout).trim().to_string()).unwrap_or_default();
    let cache = Path::new(&cache).real().unwrap_or_else(|_| "/nowhere".into());
    let cache = if mesa {
        let info = program.parent().and_then(Path::parent).map(|p| p.join("Info.plist"));
        let bundle = info.and_then(|file| Command::new("/usr/bin/plutil")
            .args(["-extract", "CFBundleIdentifier", "raw"]).arg(file).output().ok())
            .filter(|out| out.status.success());
        let id = bundle.as_ref().and_then(|out| std::str::from_utf8(&out.stdout).ok()).unwrap_or("").trim();
        metal_cache(&cache, id)
    } else {
        cache
    };
    for (name, path) in [("PROGRAM", program), ("FOLDER", program.parent().unwrap_or(program)), ("PROJECT", project), ("CACHE", &cache)] {
        command.arg("-D").arg(format!("{name}={}", path.display()));
    }
    let mut policy = include_str!("shut_in.sb").to_owned();
    if mesa {
        let contents = program.parent().unwrap().parent().unwrap();
        command.arg("-D").arg(format!("APP={}", contents.parent().unwrap().display()));
        command.arg("-D").arg(format!("CONTENTS={}", contents.display()));
        policy.push_str(include_str!("mesa.sb"));
    }
    command.arg("-p").arg(policy).arg(program);
    command
}
#[cfg(not(target_os = "macos"))]
fn shut_in(program: &Path, _: &Path, _: bool) -> Command {
    Command::new(program)
}

/// Starts it, to end when these tools do.
fn spawn(command: &mut Command, log: &Log) -> Result<Child, String> {
    let mut child = command.spawn().map_err(|error| format!("engine {:?} in {:?}: {error}", command.get_program(), command.get_current_dir()))?;
    running().extend(child.stdin.take().map(|line| (child.id(), line)));
    log.listen(child.stdout.take().unwrap(), child.stderr.take().unwrap());
    Ok(child)
}

/// Where a game's saves are: of the one that is played, or of a test.
fn home(options: &Options, copy: usize) -> String {
    match copy {
        1 if options.test => format!("test-{}", std::process::id()),
        1 => "home".into(),
        _ => format!("home{copy}"),
    }
}

/// With what it saved before, with nothing, or as the last one began: one that is done again goes the same.
#[derive(Clone, Copy, PartialEq)]
pub enum Begin {
    On,
    Fresh,
    Again,
}

/// What a game saved, but not what the engine worked out about its shaders, nor its log.
fn saves(home: &Path) -> Vec<PathBuf> {
    let all = |folder: &Path| own::list(folder).unwrap_or_default().into_iter().map(|name| folder.join(name)).collect::<Vec<_>>();
    let saves = home.join("Library/Application Support");
    // (those of a game that has a folder of its own are beside Godot's)
    all(&saves.join("Godot/app_userdata")).into_iter().chain(all(&saves).into_iter().filter(|one| !one.ends_with("Godot")))
        .flat_map(|game| all(&game)).filter(|one| !["shader_cache", "vulkan", "surfaces", "logs"].iter().any(|kept| one.ends_with(kept))).collect()
}

pub fn saved(project: &Path) -> bool {
    !saves(&project.join(".command/home")).is_empty()
}

fn begins(folder: &Path, home: &str, begin: Begin) -> Result<(), String> {
    let (home, before) = (folder.join(home), folder.join("before"));
    if begin != Begin::On {
        saves(&home).iter().try_for_each(|one| own::remove(one))?;
    }
    if !home.ends_with("home") {
        return Ok(());
    }
    let (from, to) = if begin == Begin::Again { (&before, &home) } else { (&home, &before) };
    if begin != Begin::Again {
        own::remove(&before)?;
    }
    saves(from).iter().try_for_each(|one| own::copy_all(one, &to.join(one.strip_prefix(from).unwrap_or(one))))
}

/// Makes the project ready to run: imports art and sound that changed, and lists its classes and libraries. Returns what it
/// could not import.
pub fn ready(project: &Path, folder: &Path) -> Result<Vec<String>, String> {
    // (one at a time: two at once would write the same files)
    let lock = own::lock(&folder.join("lock"))?;
    lock.lock().map_err(|error| error.to_string())?;
    let files = all_files(project);
    let cache = project.join(".godot");
    let parts = super::parts::place(project, &files)?;
    let scripts = files.iter().map(|(path, _)| path).chain(parts.iter().map(|(_, path)| path));
    write_new(&cache.join("global_script_class_cache.cfg"), &classes(project, scripts))?;
    write_new(&cache.join("extension_list.cfg"), &libraries(project, &files))?;
    let mut wrong = import(project, folder, &files)?;
    wrong.extend(links(project, project));
    for (path, _) in &files {
        let Some(end) = path.extension().and_then(|end| end.to_str()) else { continue };
        if let Some((kind, better)) = OTHER_ASSETS.iter().find(|(kind, _)| end.eq_ignore_ascii_case(kind)) {
            if !imported(project, path, "") {
                wrong.push(format!("WARNING: {} cannot be loaded: save it as .{better} (.{kind} is not read)", path.strip_prefix(project).unwrap_or(path).display()));
            }
        }
    }
    Ok(wrong)
}

/// A game's links, which ces does not go through: what they lead to would go untested in silence.
fn links(project: &Path, folder: &Path) -> Vec<String> {
    std::fs::read_dir(folder).into_iter().flatten().flatten().filter(|one| !one.file_name().to_string_lossy().starts_with('.')).flat_map(|one| match one.file_type() {
        Ok(kind) if kind.is_symlink() => vec![format!("WARNING: {} is a link, and left alone: put the file itself there", one.path().strip_prefix(project).unwrap_or(&one.path()).display())],
        Ok(kind) if kind.is_dir() => links(project, &one.path()),
        _ => Vec::new(),
    }).collect()
}

/// Studio once wrote predictor/Zstd ranges with flag 4. Stable 4.8 reads raw
/// pixels. Check the small index only, preserving compatible cache entries.
fn raw_stream(path: &Path) -> std::io::Result<bool> {
    let mut file = own::file(path)?;
    let len = file.metadata()?.len();
    let mut word = || {
        let mut bytes = [0; 4];
        file.read_exact(&mut bytes).map(|_| u32::from_le_bytes(bytes))
    };
    if word()? != u32::from_le_bytes(*b"GSTF") || word()? != 1 {
        return Ok(false);
    }
    let (mut w, mut h, size, format, last) = (word()?, word()?, word()?, word()?, word()?);
    // Only the six 8-bit formats emitted by command_files.cpp.
    let Some(&channels) = [1_u64, 2, 1, 2, 3, 4].get(format as usize) else { return Ok(false) };
    if w == 0 || h == 0 || u64::from(w) * u64::from(h) > u64::from(size) || last != w.max(h).ilog2() || len != 44 + 8 * (last as u64 + 1) + size as u64 {
        return Ok(false);
    }
    let mut at = 0_u64;
    for _ in 0..=last {
        let (offset, bytes) = (word()? as u64, word()? as u64);
        if offset != at || bytes != w as u64 * h as u64 * channels {
            return Ok(false);
        }
        at += bytes;
        w = (w / 2).max(1);
        h = (h / 2).max(1);
    }
    Ok(at == size as u64 && word()? & !3 == 0)
}

/// Whether the note beside a file names something made from it, as it is now.
fn imported(project: &Path, path: &Path, stamp: &str) -> bool {
    let mut note = path.as_os_str().to_owned();
    note.push(".import");
    let Ok(text) = own::read_text(Path::new(&note)) else { return false };
    let field = |name: &str| text.lines().filter_map(|line| line.split_once('=')).find(|(key, _)| *key == name || key.strip_prefix(name).is_some_and(|rest| rest.starts_with('.')))
        .map(|(_, value)| value.trim_matches('"').to_string());
    let Some(place) = field("path") else { return false };
    let output = project.join(place.trim_start_matches("res://"));
    let Ok(made) = output.metadata() else { return false };
    match field("command") {
        Some(last) => last == stamp && (!ends(&output, &["stex"]) || raw_stream(&output).unwrap_or(false)),
        // a Godot editor's own
        None => made.modified().ok() >= path.metadata().and_then(|data| data.modified()).ok(),
    }
}

// Only input settings belong in the key. The importer rewrites the remap and deps.
fn edge_stamp(note: &str) -> &'static str {
    let mut params = false;
    let (mut fix, mut premult, mut normal) = (false, false, false);
    for line in note.lines().map(str::trim) {
        if line.starts_with('[') {
            params = line == "[params]";
        } else if params {
            let Some((key, value)) = line.split_once('=') else { continue };
            let value = value.split(';').next().unwrap_or_default().trim();
            match key.trim() {
                "process/fix_alpha_border" => fix = value == "true",
                "process/premult_alpha" => premult = value == "true",
                "compress/normal_map" => normal = value == "1",
                _ => (),
            }
        }
    }
    if fix && !premult && !normal { "-edges1" } else { "" }
}

fn stamp(path: &Path) -> String {
    let Ok(data) = path.metadata() else { return String::new() };
    let time = data.modified().ok().and_then(|time| time.duration_since(SystemTime::UNIX_EPOCH).ok()).unwrap_or_default();
    // the last number: how the binding makes it
    let mut stamp = format!("{}-{}-3", data.len(), time.as_micros());
    if ends(path, &["png", "webp", "svg"]) {
        let mut note = path.as_os_str().to_owned();
        note.push(".import");
        if let Ok(text) = own::read_text(Path::new(&note)) {
            stamp.push_str(edge_stamp(&text));
        }
    }
    stamp
}

/// Where a file's import goes: its name, and its whole place as a number so that two of a name differ.
pub(super) fn made_from(place: &str) -> String {
    let hash = crate::hash(place.bytes().map(u64::from));
    let name = place.rsplit('/').next().unwrap_or(place);
    let end = if ends(Path::new(name), &["glb", "gltf", "fbx"]) { "scn" } else { "res" };
    format!("res://.godot/imported/{name}-{hash:016x}.{end}")
}

/// Whether the engine is to leave a file as it is: one of a made world's.
pub(super) fn as_it_is(project: &Path, path: &Path) -> bool {
    path.ancestors().skip(1).take_while(|up| *up != project).any(|up| up.join(".gdignore").exists())
}

fn import(project: &Path, folder: &Path, files: &[(PathBuf, SystemTime)]) -> Result<Vec<String>, String> {
    let tests = project.join("tests");
    let wanted: Vec<Value> = files.iter().filter(|(path, _)| ends(path, &ASSETS) && !path.starts_with(&tests) && !as_it_is(project, path)).filter_map(|(path, _)| {
        let stamp = stamp(path);
        let place = res(project, path);
        (!imported(project, path, &stamp)).then(|| json!({"place": place, "from": path, "to": made_from(&place), "stamp": stamp}))
    }).collect();
    let place = |one: &Value| one["place"].as_str().unwrap_or("").to_string();
    let (rings, wanted): (Vec<Value>, Vec<Value>) = wanted.into_iter().partition(|one| one["from"].as_str().is_some_and(|from| ring(Path::new(from))));
    let mut wrong: Vec<String> = rings.iter().map(|one| format!("ERROR: could not read {}: its nodes are in each other, in a ring", place(one))).collect();
    if wanted.is_empty() {
        return Ok(wrong);
    }
    job(project, folder, &json!({ "import": wanted }))?;
    // (whatever it told of, or none if it crashed)
    wrong.extend(wanted.iter().filter(|one| !one["from"].as_str().is_some_and(|from| imported(project, Path::new(from), one["stamp"].as_str().unwrap_or(""))))
        .map(|one| format!("ERROR: could not read {}: is the file whole, and what its name says?", place(one))));
    Ok(wrong)
}

/// Reimport derived pictures only. Include the cap, codec and threshold in the stamp
/// so a normal ready pass restores the original import on the next build.
pub fn import_at_most(project: &Path, folder: &Path, places: &[String], most: u32, format: &str, threshold: u32) -> Result<Vec<String>, String> {
    let wanted: Vec<Value> = places.iter().map(|place| {
        let from = project.join(place);
        let res = format!("res://{place}");
        json!({"place": res, "from": from, "to": made_from(&res), "stamp": format!("at-most-{most}-{format}-{threshold}-{}", stamp(&from))})
    }).collect();
    if wanted.is_empty() {
        return Ok(Vec::new());
    }
    let (ok, problems) = job(project, folder, &json!({"import": wanted, "most": most, "format": format, "gpu_from": threshold}))?;
    if !ok { return Err(format!("texture import failed: {}", problems.join("\n"))); }
    let mut wrong = problems;
    wrong.extend(wanted.iter().filter(|one| !one["from"].as_str().is_some_and(|from| imported(project, Path::new(from), one["stamp"].as_str().unwrap_or(""))))
        .map(|one| format!("ERROR: could not make {} smaller: is the file whole?", one["place"].as_str().unwrap_or(""))));
    Ok(wrong)
}

/// Whether a glTF file's nodes have each other for children, which the engine would follow for ever; or are too deep in each other.
fn ring(path: &Path) -> bool {
    if !ends(path, &["glb", "gltf"]) {
        return false;
    }
    let Ok(bytes) = own::read(path) else { return false };
    let text = match bytes.strip_prefix(b"glTF") {
        Some(rest) => rest.get(8..12).and_then(|size| rest.get(16..)?.get(..u32::from_le_bytes(size.try_into().ok()?) as usize)).unwrap_or(&[]),
        None => &bytes[..],
    };
    let Ok(all) = serde_json::from_slice::<Value>(text) else { return false };
    let mut parents = std::collections::HashMap::new();
    for (parent, node) in all["nodes"].as_array().into_iter().flatten().enumerate() {
        for child in node["children"].as_array().into_iter().flatten().filter_map(Value::as_u64) {
            parents.insert(child, parent as u64);
        }
    }
    parents.keys().any(|node| std::iter::successors(Some(*node), |at| parents.get(at).copied()).nth(500).is_some())
}

fn wait(child: &mut Child, what: &str) -> Result<std::process::ExitStatus, String> {
    wait_up_to(child, what, 300)
}

fn wait_up_to(child: &mut Child, what: &str, seconds: u64) -> Result<std::process::ExitStatus, String> {
    let end = Instant::now() + Duration::from_secs(seconds);
    loop {
        if let Some(status) = child.try_wait().map_err(|error| error.to_string())? {
            return Ok(status);
        }
        if Instant::now() > end {
            kill(child);
            return Err(format!("{what} took over {seconds} seconds over the game's files"));
        }
        std::thread::sleep(Duration::from_millis(5));
    }
}

/// A project can provide a GPU bake script. Use the same Studio sandbox as play.
/// A fresh directory prevents an earlier bake from masking a failed job.
pub(super) fn prebake(project: &Path, folder: &Path, into: &Path) -> Result<usize, String> {
    selected_override(Some(project))?;
    prebake_with(project, folder, into, |script, out| {
        let mut run = command(&engine()?, project, folder, "prebake")?;
        let log = Log::default();
        let mut child = spawn(run.arg("--path").arg(project).arg("--script").arg(script).arg("--").arg("--out").arg(out), &log)?;
        let status = wait_up_to(&mut child, "Studio pre-bake", 1800);
        kill(&mut child);
        let lines = log.rest();
        if !status?.success() {
            return Err(format!("pre-bake failed: {}", lines.iter().rev().take(10).rev().cloned().collect::<Vec<_>>().join("\n")));
        }
        Ok(())
    })
}

fn prebake_with(project: &Path, folder: &Path, into: &Path, bake: impl FnOnce(&str, &Path) -> Result<(), String>) -> Result<usize, String> {
    let Some(script) = super::build::setting(project, "studio", "prebake_script") else { return Ok(0) };
    let relative = script.strip_prefix("res://").ok_or("prebake_script must use res://")?;
    if !relative.ends_with(".gd") || relative.split('/').any(|s| matches!(s, "" | "." | "..")) {
        return Err("invalid prebake_script".into());
    }
    own::file(&project.join(relative)).map_err(|err| format!("{script}: {err}"))?;
    let scratch = own::Bench::in_folder(folder)?;
    let out = scratch.path("sheets");
    own::make_folder(&out)?;
    bake(&script, &out)?;
    let count = own::list(&out).map_err(|err| err.to_string())?.len();
    if count == 0 { return Err("pre-bake produced no files".into()); }
    own::copy_all(&out, into)?;
    Ok(count)
}

/// Has the engine do file work (binding/command_files.cpp): whether it went well, and the problems it told of.
pub fn job(project: &Path, folder: &Path, work: &Value) -> Result<(bool, Vec<String>), String> {
    selected_override(Some(project))?;
    let file = folder.join("job.json");
    own::write(&file, work.to_string())?;
    let log = Log::default();
    let mut child = spawn(command(&engine()?, project, folder, "home")?.arg("--headless").arg("--script").arg(folder.join("driver.gd")).env("COMMAND_JOB", &file), &log)?;
    let status = wait(&mut child, "The engine")?;
    kill(&mut child);
    Ok((status.success(), sort(&log.rest(), project).0))
}

pub fn write_new(path: &Path, text: &str) -> Result<(), String> {
    if own::read_text(path).is_ok_and(|old| old == text) { Ok(()) } else { own::write(path, text) }
}

/// The libraries a game brings for the engine to load before any script.
fn libraries(project: &Path, files: &[(PathBuf, SystemTime)]) -> String {
    files.iter().filter(|(path, _)| ends(path, &["gdextension"]))
        .map(|(path, _)| format!("{}\n", res(project, path))).collect()
}

impl Game {
    pub fn start(project: &Path, options: Options, begin: Begin) -> Result<Game, String> {
        let (folder, agent) = prepare(project)?;
        let started = SystemTime::now();
        let wrong = ready(project, &folder)?;
        let one = |copy: usize, wrong: Vec<String>| {
            let home = home(&options, copy);
            begins(&folder, &home, if copy > 1 || options.test { Begin::Fresh } else { begin })?;
            let mut start = command(&engine()?, project, &folder, &home)?;
            start.arg("--script").arg(&agent);
            Game::run(start, project, options.clone(), started, wrong)
        };
        let mut game = one(1, wrong)?;
        game.others = (2..=options.copies).map(|copy| one(copy, Vec::new())).collect::<Result<_, _>>()?;
        Ok(game)
    }

    /// A built app's program, run away from its project.
    pub fn app(program: &Path, kit: &Path, folder: &Path, options: Options) -> Result<Game, String> {
        let mut start = app_command(program, kit, folder)?;
        start.current_dir("/").arg("--script").arg(folder.join("driver.gd"));
        Game::run(start, folder, options, SystemTime::now(), Vec::new())
    }

    fn run(mut start: Command, project: &Path, options: Options, started: SystemTime, wrong: Vec<String>) -> Result<Game, String> {
        let door = TcpListener::bind("127.0.0.1:0").map_err(|error| error.to_string())?;
        door.set_nonblocking(true).map_err(|error| error.to_string())?;
        let port = door.local_addr().map_err(|error| error.to_string())?.port();
        let mut random = [0u8; 16];
        getrandom::fill(&mut random).map_err(|error| format!("no random numbers: {error}"))?; // the system's own, on every system
        let token: String = random.iter().map(|byte| format!("{byte:02x}")).collect();
        start
            .env("COMMAND_SHOW", options.show.as_deref().unwrap_or("")).env("COMMAND_PORT", port.to_string()).env("COMMAND_TOKEN", &token).env("COMMAND_SEED", options.seed.to_string())
            .env("COMMAND_LIVE", if options.live { "1" } else { "0" }).env("COMMAND_PACED", if options.copies > 1 { "1" } else { "0" }).env("COMMAND_CHECK", if options.check { "1" } else { "0" });
        if options.headless {
            start.arg("--headless");
        }
        #[cfg(all(target_os = "linux", target_arch = "aarch64"))]
        if !options.headless && super::kits::default_one(project) {
            start.args(["--rendering-method", "one"]);
        }
        if !options.live {
            start.args(["--fixed-fps", "60", "--disable-vsync"]);
        }
        let log = Log(Arc::default(), Arc::default(), options.live.then(|| project.into()));
        log.lock().lines = wrong;
        let mut child = spawn(&mut start, &log)?;
        // A cold KosmicKrisp pipeline cache can take over a minute before the
        // first scene connects. Keep the shorter limit for headless checks.
        let startup = if cfg!(target_os = "macos") && !options.headless { 180 } else { 60 };
        let end = Instant::now() + Duration::from_secs(startup);
        let stream = loop {
            if let Ok((stream, _)) = door.accept() {
                break stream;
            }
            let gone = child.try_wait().ok().flatten();
            if gone.is_some() || Instant::now() > end {
                kill(&mut child);
                let lines = log.rest();
                let tail = lines[lines.len().saturating_sub(12)..].join("\n");
                return Err(format!("the game did not start:\n{tail}"));
            }
            std::thread::sleep(Duration::from_millis(2));
        };
        stream.set_nonblocking(false).and_then(|()| stream.set_nodelay(true)).map_err(|error| error.to_string())?;
        let mut game = Game { project: project.into(), options, started, watched_worlds: Vec::new(), child, link: BufReader::new(stream), log, heard: 0, others: Vec::new() };
        let hello = game.hear(Duration::from_secs(30))?;
        if hello["token"] != json!(token) {
            return Err("something else connected in place of the game".into());
        }
        Ok(game)
    }

    pub fn wait(&mut self) {
        let _ = self.child.wait();
    }

    pub fn stale(&self) -> bool {
        // not its tests and notes
        all_files(&self.project).iter().any(|(path, time)| *time > self.started && !ends(path, &["md"]) && !self.takes(path, *time) && !path.starts_with(self.project.join("tests")))
    }

    /// A script it has, in a game a person plays: it takes the change by itself, and goes on.
    fn takes(&self, path: &Path, changed: SystemTime) -> bool {
        (self.options.live && ends(path, &["gd"]) && path.metadata().and_then(|file| file.created()).is_ok_and(|time| time < self.started))
            || (self.others.is_empty() && self.watched_worlds.iter().any(|world| {
                // The publisher writes the revision last. A later loose mesh or mask edit still needs a restart.
                world_input(world, path) && world.join("world.rev").symlink_metadata()
                    .is_ok_and(|stamp| stamp.is_file() && stamp.modified().is_ok_and(|t| t >= changed))
            }))
    }

    /// Which copy a step is for, as it says with `in`.
    pub fn copy(step: &Value) -> usize {
        step["in"].as_u64().unwrap_or(1).clamp(1, 8) as usize
    }

    /// How many copies steps need.
    pub fn copies(steps: &[Value]) -> usize {
        steps.iter().map(Game::copy).max().unwrap_or(1)
    }

    pub fn ask(&mut self, request: &Value, limit: Duration) -> Result<Value, String> {
        if self.others.is_empty() {
            return self.ask_one(request, limit);
        }
        if request.get("when").is_some() || request.get("watch").is_some() {
            return Err("`when` and `watch` are for a game that runs alone".into());
        }
        // each copy its own steps, in order
        let steps = request["steps"].as_array().cloned().unwrap_or_default();
        let mut results = Vec::new();
        let mut from = 0;
        for part in steps.chunk_by(|a, b| Game::copy(a) == Game::copy(b)) {
            let copy = Game::copy(&part[0]);
            let plain: Vec<Value> = part.iter().cloned().map(|mut step| {
                step.as_object_mut().map(|step| step.remove("in"));
                step
            }).collect();
            let answer = self.one(copy)?.ask_one(&json!({ "steps": plain }), limit).map_err(|error| format!("game {copy}: {error}"))?;
            for mut result in answer["results"].as_array().cloned().unwrap_or_default() {
                if let Some(step) = result["step"].as_u64() {
                    result["step"] = json!(step + from);
                }
                result["in"] = json!(copy);
                results.push(result);
            }
            from += part.len() as u64;
        }
        // and then all of them are looked at
        let mut answer = json!({});
        let mut pictures = Vec::new();
        for copy in (1..=self.others.len() + 1).rev() {
            let mut request = request.clone();
            request["steps"] = json!([]);
            if let Some(path) = request["look"]["path"].as_str().filter(|_| copy > 1) {
                let path = path.replace(".png", &format!("-{copy}.png"));
                request["look"]["path"] = json!(path);
                pictures.push(path);
            }
            answer = self.one(copy)?.ask_one(&request, limit).map_err(|error| format!("game {copy}: {error}"))?;
        }
        answer["results"] = json!(results);
        if !pictures.is_empty() {
            pictures.reverse();
            answer["the other games' pictures"] = json!(pictures);
        }
        Ok(answer)
    }

    fn one(&mut self, copy: usize) -> Result<&mut Game, String> {
        match copy {
            0 | 1 => Ok(self),
            _ => self.others.get_mut(copy - 2).ok_or(format!("there is no game {copy}")),
        }
    }

    fn ask_one(&mut self, request: &Value, limit: Duration) -> Result<Value, String> {
        let limit = drawing_limit(cfg!(target_os = "macos") && !self.options.headless, self.heard, limit);
        let _ = writeln!(self.link.get_mut(), "{request}"); // (if it cannot be, it has ended, as `hear` tells)
        self.hear(limit)
    }

    /// How it ended.
    fn ended(&mut self) -> String {
        // Godot closes its control socket before it finishes shutting down.
        let deadline = Instant::now() + Duration::from_secs(2);
        loop {
            match self.child.try_wait() {
                Ok(Some(status)) if status.success() => return "the game has ended: it quit (its own code called quit, or something pressed its Quit button)".into(),
                Ok(Some(status)) => return format!("the game has ended: it crashed, or was stopped ({status})"),
                Ok(None) if Instant::now() < deadline => std::thread::sleep(Duration::from_millis(5)),
                Ok(None) => return "the game closed its connection and is still running".into(),
                Err(error) => return format!("could not read the game's exit status: {error}"),
            }
        }
    }

    /// Ends it. What it printed last can still be read.
    pub fn end(&mut self) {
        // CommandDriver quits on EOF. Give the renderer a bounded chance to
        // persist new pipelines, even when the preview lasted only a few frames.
        if !self.options.headless && !self.options.test && matches!(self.child.try_wait(), Ok(None))
            && self.link.get_ref().shutdown(std::net::Shutdown::Write).is_ok()
        {
            let _ = wait_up_to(&mut self.child, "The preview", 2);
        }
        kill(&mut self.child);
        self.others.iter_mut().for_each(Game::end);
    }

    pub fn hear(&mut self, limit: Duration) -> Result<Value, String> {
        let _ = self.link.get_ref().set_read_timeout(Some(limit));
        let mut line = String::new();
        match self.link.read_line(&mut line) {
            Ok(0) => Err(self.ended()),
            Ok(_) => serde_json::from_str::<Value>(&line).map(|answer| {
                self.heard += 1;
                if let Some(worlds) = answer["worlds"].as_array() {
                    self.watched_worlds = worlds.iter().filter_map(|v| {
                        let name = v.as_str()?.strip_prefix("res://worlds/")?;
                        (!name.is_empty() && !name.starts_with('.') && !name.contains(['/', '\\'])).then(|| self.project.join("worlds").join(name))
                    }).collect();
                }
                only_known(answer)
            }).map_err(|error| format!("bad answer from the game: {error}")),
            Err(error) if matches!(error.kind(), std::io::ErrorKind::WouldBlock | std::io::ErrorKind::TimedOut) =>
                Err(format!("no answer for {} s: the game is stuck, perhaps in an endless loop; or what it was asked takes longer: ask for it in parts", limit.as_secs())),
            Err(_) => Err(self.ended()),
        }
    }

    /// What the game printed since the last call: (problems, other lines).
    pub fn news(&mut self) -> (Vec<String>, Vec<String>) {
        let end = Instant::now() + Duration::from_secs(2);
        let deaf = |game: &Game| game.log.lock().come[1] < game.heard;
        while (deaf(self) || self.log.lock().come[0] < self.heard) && Instant::now() < end && self.child.try_wait().is_ok_and(|status| status.is_none()) {
            std::thread::sleep(Duration::from_millis(1));
        }
        let gone = !self.child.try_wait().is_ok_and(|status| status.is_none());
        let (mut problems, mut printed) = sort(&if gone { self.log.rest() } else { self.log.take() }, &self.project);
        if deaf(self) {
            problems.push("ERROR: the game's mistakes cannot be heard: its project.godot (application/run/disable_stderr) or its code (Engine.print_error_messages) hides them".into());
        }
        for (i, other) in self.others.iter_mut().enumerate() {
            let said = |lines: Vec<String>| lines.into_iter().map(move |line| if line.contains("WARNING") { format!("WARNING in game {}: {line}", i + 2) } else { format!("game {}: {line}", i + 2) });
            let (wrong, other) = other.news();
            problems.extend(said(wrong));
            printed.extend(said(other));
        }
        (problems, printed)
    }
}

// Only the data that CommandMap.watch reloads. Scripts, scenes and other worlds still restart the game.
fn world_input(world: &Path, path: &Path) -> bool {
    let Ok(file) = path.strip_prefix(world) else { return false };
    matches!(file.to_str(), Some("world.json" | "world.rev" | "heights.f32" | "ground.png" | "kinds.png" | "lava.png"))
        || (file.parent() == Some(Path::new("models")) && ends(file, &["glb"]))
}

#[test]
fn watched_input_is_only_the_maps_data() {
    let world = Path::new("worlds/live");
    for name in ["ground.png", "world.rev", "models/tree.glb"] {
        assert!(world_input(world, &world.join(name)));
    }
    for name in ["script.gd", "world.gdextension", "models/tree.gd", "unrelated.png", "models/sub/tree.glb"] {
        assert!(!world_input(world, &world.join(name)));
    }
    assert!(!world_input(world, Path::new("worlds/other/ground.png")));
}

/// The game's code runs in the engine's process, and could answer for it: nothing it made up stands among what ces says.
fn only_known(mut answer: Value) -> Value {
    const KNOWN: [&str; 13] = ["token", "frame", "results", "state", "stopped", "look", "sounds", "perhaps wrong", "watch", "model", "files", "bad", "error"];
    if let Some(fields) = answer.as_object_mut() {
        fields.retain(|key, _| KNOWN.contains(&key.as_str()));
    }
    answer
}

fn wrong(line: &str) -> bool {
    ["SCRIPT ERROR:", "ERROR:", "WARNING:", "SHADER ERROR:", "USER ERROR:", "USER SCRIPT ERROR:", "USER WARNING:", "handle_crash:"].iter().any(|start| line.starts_with(start))
}

/// A line with each number in it as #: lines alike but for their numbers are one.
fn shape(line: &str) -> String {
    let mut out = String::new();
    for c in line.chars() {
        if !c.is_ascii_digit() {
            out.push(c);
        } else if !out.ends_with('#') {
            out.push('#');
        }
    }
    out.replace("#.#", "#").replace("-#", "#")
}

/// So many lines alike are told one by one; of more, the last.
const ALIKE: usize = 6;

/// What the engine printed: what is wrong, the cause first and each once; and the rest.
fn sort(lines: &[String], project: &Path) -> (Vec<String>, Vec<String>) {
    struct Problem {
        text: String,
        shape: String,
        count: usize,
        alike: bool,
    }
    let mut problems: Vec<Problem> = Vec::new();
    let mut other: Vec<(String, String, usize)> = Vec::new();
    let (mut shader, mut looks) = (String::new(), "");
    let mut i = 0;
    while i < lines.len() {
        let line = &lines[i];
        i += 1;
        if let Some(place) = line.strip_prefix("ces looks at res://") {
            looks = place;
        } else if wrong(line) {
            // (the keychains, which it is kept from, are nothing to it)
            let shut = lines.get(i).is_some_and(|more| more.contains("get_system_ca_certificates"));
            let mut places: Vec<&str> = Vec::new();
            // (a shader's own mistake: of the file that is being looked at, its line in brackets)
            let row = lines.get(i).and_then(|more| more.trim().strip_prefix("at: (null) (:")?.strip_suffix(')'));
            let shader_at = row.filter(|_| line.starts_with("SHADER")).map(|row| if looks.is_empty() { format!(" | line {row}") } else { format!(" | {looks}:{row}") }).unwrap_or_default();
            while i < lines.len() && lines[i].starts_with("   ") {
                let more = lines[i].trim();
                let place = more.trim_start_matches("at: ").trim_start_matches(|c: char| c == '[' || c == ']' || c.is_ascii_digit()).trim();
                if place.contains("res://") && !place.contains("res://.command/") && !places.contains(&place) {
                    places.push(place);
                }
                i += 1;
            }
            let at = shader_at + &places.iter().take(4).map(|place| format!(" | {place}")).collect::<String>();
            // what only follows from one before
            let follows = problems.iter().any(|known| {
                let here = places.first().and_then(|place| place.rsplit_once('(')).is_some_and(|(_, place)| known.text.contains(place));
                (line.contains("Failed to load script") && line.split('"').nth(1).is_some_and(|script| known.text.contains(script)))
                    || (line.contains("Cannot infer the type of") && here)
                    || (line.contains("Shader compilation failed") && known.text.starts_with("SHADER"))
                    || (line.contains("A placeholder will be created") && known.text.contains("Cannot get class"))
            });
            if shut || follows {
                continue;
            }
            let mut text = format!("{line}{at}");
            let like = shape(&text);
            if let Some(known) = problems.iter_mut().find(|known| known.shape == like) {
                known.count += 1;
                known.alike &= known.text.starts_with(&text);
                continue;
            }
            if let Some(hint) = super::reference::meant(&text).or_else(|| mistyped(&text, project)) {
                text.push_str(&hint);
            }
            problems.push(Problem { text, shape: like, count: 1, alike: true });
        } else if line.starts_with("--") && line.ends_with(" Shader--") || line.split_once(" | ").is_some_and(|(number, _)| !number.is_empty() && number.trim().parse::<u32>().is_ok()) {
            // a shader's whole text, of which one line is wrong
        } else if let Some(wrong) = line.strip_prefix('E').filter(|rest| rest.contains("-> ") && rest.trim_start().starts_with(|c: char| c.is_ascii_digit())) {
            shader = format!(" | line {}", wrong.trim());
        } else if !line.is_empty() && !["Godot Engine v", "Metal ", "Vulkan ", "OpenGL ", "TextServer"].iter().any(|start| line.starts_with(start)) {
            let like = shape(line);
            let alike = other.iter().filter(|(_, known, _)| *known == like).count();
            match other.iter_mut().rfind(|(_, known, _)| alike >= ALIKE && *known == like) {
                Some((last, _, count)) => {
                    *last = line.clone();
                    *count += 1;
                }
                None => other.push((line.clone(), like, alike + 1)),
            }
        }
    }
    if let Some(problem) = problems.iter_mut().rfind(|problem| problem.text.starts_with("SHADER")) {
        problem.text.push_str(&shader);
    }
    // mistakes before warnings
    problems.sort_by_key(|problem| problem.text.contains("WARNING:"));
    let (more, all) = (problems.len().saturating_sub(12), problems.len());
    let worst = problems.get(12..all).is_some_and(|rest| rest.iter().all(|problem| problem.text.contains("WARNING:")));
    let mut problems: Vec<String> = problems.into_iter().take(12).map(|problem| match problem.count {
        1 => problem.text,
        count if problem.alike => format!("{} (x{count})", problem.text),
        count => format!("{} (x{count}, with other numbers)", problem.text),
    }).collect();
    if more > 0 {
        problems.push(format!("{}... and {more} more", if worst { "WARNING: " } else { "" }));
    }
    let skip = other.len().saturating_sub(30);
    let mut last: Vec<String> = other.split_off(skip).into_iter().map(|(line, _, count)| if count > ALIKE { format!("{line} (the last of {count} like it)") } else { line }).collect();
    if skip > 0 {
        last.insert(0, format!("... {skip} lines, then:"));
    }
    (problems, last)
}

/// The name that does not exist in a line whose type the engine could not tell.
fn mistyped(problem: &str, project: &Path) -> Option<String> {
    let (_, place) = problem.split_once("Cannot infer the type of")?.1.split_once("(res://")?;
    let (file, line) = place.split(')').next()?.rsplit_once(':')?;
    let text = own::read_text(&project.join(file)).ok()?;
    let right = text.lines().nth(line.parse::<usize>().ok()?.checked_sub(1)?)?.split_once(":=")?.1;
    let wrong = right.split('.').skip(1).map(|rest| rest.split(|c: char| !c.is_alphanumeric() && c != '_').next().unwrap_or("")).find_map(|name| super::reference::better(name).map(|better| (name, better)));
    Some(match wrong {
        Some((name, better)) => format!(" | there is no {name}: did you mean {better}?"),
        None => " | what is right of := has no type known here: say it (var a: Node2D = ...), or leave it out (var a = ...)".into(),
    })
}

#[cfg(test)]
mod tests {
    #[cfg(target_os = "macos")]
    #[test]
    fn studio_uses_its_own_metal_cache() {
        let root = std::path::Path::new("/cache");
        for id in ["studio.command-engine", "local.command.studio", "local.command.studio.worldbuilder", "game.highwater", "game.world-builder"] {
            assert_eq!(super::metal_cache(root, id), root.join(id));
        }
        for id in ["", "game.other", "studio.command-engine/..", "/another"] {
            assert_eq!(super::metal_cache(root, id), root);
        }
    }

    #[test]
    fn first_draw_has_time_for_pipelines() {
        use std::time::Duration;
        let short = Duration::from_secs(17);
        let long = Duration::from_secs(120);
        assert_eq!(super::drawing_limit(true, 1, short), Duration::from_secs(60));
        assert_eq!(super::drawing_limit(true, 1, long), long);
        assert_eq!(super::drawing_limit(true, 2, short), short);
        assert_eq!(super::drawing_limit(false, 1, short), short);
    }

    #[test]
    fn portable_edges_follow_import_settings() {
        let enabled = "[params]\nprocess/fix_alpha_border=true\n";
        assert_eq!(super::edge_stamp(enabled), "-edges1");
        assert_eq!(super::edge_stamp(&format!("[deps]\ncommand=abc\n{enabled}")), "-edges1");
        for other in ["", "[params]\nprocess/fix_alpha_border=false", "[deps]\nprocess/fix_alpha_border=true"] {
            assert_eq!(super::edge_stamp(other), "");
        }
        for key in ["process/premult_alpha=true", "compress/normal_map=1"] {
            assert_eq!(super::edge_stamp(&format!("{enabled}{key}")), "");
        }
    }

    #[test]
    fn classes_are_listed_as_the_engine_reads_them() {
        let project = std::env::temp_dir().canonicalize().unwrap().join(format!("command-classes-{}", std::process::id()));
        std::fs::create_dir_all(project.join("sub")).unwrap();
        std::fs::write(project.join("a.gd"), "@tool\nclass_name A extends Node2D # yes\n").unwrap();
        std::fs::write(project.join("sub/b.Gd"), "extends \"res://a.gd\"\nclass_name B\n").unwrap();
        std::fs::write(project.join("c.gd"), "var class_name_ = 1\n").unwrap();
        let list = super::classes(&project, super::all_files(&project).iter().map(|(path, _)| path));
        std::fs::remove_dir_all(&project).unwrap();
        assert!(list.contains("\"base\": &\"Node2D\",\n\"class\": &\"A\"") && list.contains("\"is_tool\": true"), "{list}");
        assert!(list.contains("\"base\": &\"A\",\n\"class\": &\"B\"") && list.contains("res://sub/b.Gd"), "{list}");
        assert_eq!(list.matches("\"class\"").count(), 2);
    }

    #[test]
    fn problems_are_counted_and_placed() {
        let lines: Vec<String> = ["Godot Engine v4", "hello", "SCRIPT ERROR: bad", "   at: f (res://a.gd:3)", "   GDScript backtrace:",
            "SCRIPT ERROR: bad", "   at: f (res://a.gd:3)"].map(String::from).into();
        let sort = |lines: &[&str]| super::sort(&lines.iter().map(|line| (*line).to_string()).collect::<Vec<_>>(), std::path::Path::new("/nowhere"));
        let (problems, other) = super::sort(&lines, std::path::Path::new("/nowhere"));
        assert_eq!(problems, ["SCRIPT ERROR: bad | f (res://a.gd:3) (x2)"]);
        assert_eq!(other, ["hello"]);
        let (problems, other) = sort(&["SCRIPT ERROR: no key1", "   at: f (res://a.gd:3)", "SCRIPT ERROR: no key2", "   at: f (res://a.gd:3)", "at 1", "at 2"]);
        assert_eq!(problems, ["SCRIPT ERROR: no key1 | f (res://a.gd:3) (x2, with other numbers)"]);
        assert_eq!(other, ["at 1", "at 2"]);
        let many: Vec<String> = (1..=60).map(|i| format!("at {i}.5")).collect();
        let (_, other) = super::sort(&many, std::path::Path::new("/nowhere"));
        assert_eq!(other.len(), 6);
        assert_eq!(other[5], "at 60.5 (the last of 60 like it)");
        let (problems, _) = sort(&["SCRIPT ERROR: Parse Error: odd", "   at: GDScript::reload (res://a.gd:3)", "ERROR: Failed to load script \"res://a.gd\" with error \"Parse error\"."]);
        assert_eq!(problems.len(), 1, "what only follows is not told");
    }
}

#[cfg(test)]
mod profile_tests {
    use super::*;

    #[test]
    fn studio_siblings_require_the_launcher_and_pins() {
        let bench = own::Bench::new().unwrap();
        let studio = bench.path("Renamed.app/Contents/MacOS/Command Engine Studio");
        own::write(&studio, "launcher").unwrap();
        assert!(launcher_for(studio.with_added_extension("m5")).is_err());
        own::write(&studio.with_added_extension("profiles"), "misplaced").unwrap();
        assert!(launcher_for(studio.with_added_extension("m5")).is_err());
        own::write(&bench.path("Renamed.app/Contents/Resources/Command Engine Studio.profiles"), "pins").unwrap();
        for suffix in ["portable", "m3", "m5", "avx2"] {
            assert_eq!(launcher_for(studio.with_added_extension(suffix)).unwrap(), studio);
        }
        let other = studio.with_file_name("Demo.m5");
        assert_eq!(launcher_for(other.clone()).unwrap(), other);
        assert_eq!(launcher_for(studio.clone()).unwrap(), studio);
    }

    #[test]
    fn only_export_smoke_uses_main_pack() {
        use std::os::unix::fs::PermissionsExt;
        let bench = own::Bench::new().unwrap();
        let program = bench.path("Demo.app/Contents/MacOS/Demo.v2");
        let folder = bench.path("project/.command");
        own::make_folder(&folder).unwrap();
        own::write(&program, "launcher").unwrap();
        let sibling = program.with_added_extension("portable");
        own::write(&sibling, "abc").unwrap();
        std::fs::set_permissions(&sibling, std::fs::Permissions::from_mode(0o755)).unwrap();
        let pack = bench.path("Demo.app/Contents/Resources/Demo.v2.pck");
        own::write(&pack, "fixture").unwrap();
        for profiled in [false, true] {
            if profiled {
                own::write(&bench.path("Demo.app/Contents/Resources/Demo.v2.profiles"),
                    "portable ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad\n").unwrap();
                assert_eq!(runtime::resolve(&program, &program).unwrap(), sibling);
            }
            let project = command(&program, folder.parent().unwrap(), &folder, "home").unwrap();
            assert!(!project.get_args().any(|arg| arg == "--main-pack"));
            let app = app_command(&program, &program, &folder).unwrap();
            let mut args = app.get_args().skip_while(|arg| *arg != "--main-pack");
            assert_eq!(args.nth(1), Some(pack.as_os_str()));
            assert!(args.next().is_none());
        }
    }
}

#[cfg(test)]
mod cooker {
    use super::*;

    #[test]
    fn prebake_accepts_only_fresh_successful_output() {
        let bench = own::Bench::new().unwrap();
        let root = bench.path("");
        let folder = bench.path(".command");
        let into = bench.path("shipped");
        own::write(&folder.join("prebaked/old"), "old").unwrap();
        let set = |s: &str| own::write(&root.join("project.godot"), s).unwrap();
        set("[application]\nprebake_script=\"res://ignored.gd\"");
        assert_eq!(prebake_with(&root, &folder, &into, |_, _| panic!()).unwrap(), 0);
        set("[studio]\nprebake_script=\"res://../bad.gd\"");
        assert!(prebake_with(&root, &folder, &into, |_, _| panic!()).is_err());
        set("[studio]\nprebake_script=\"res://bake.gd\"");
        own::write(&root.join("bake.gd"), "fixture").unwrap();
        assert!(prebake_with(&root, &folder, &into, |_, _| Ok(())).is_err());
        assert!(prebake_with(&root, &folder, &into, |_, out| {
            own::write(&out.join("partial"), "bad")?;
            Err("failed".into())
        }).is_err());
        assert!(!into.exists());
        assert_eq!(prebake_with(&root, &folder, &into, |script, out| {
            assert_eq!(script, "res://bake.gd");
            own::write(&out.join("sheet.json"), "fresh")
        }).unwrap(), 1);
        assert_eq!(own::read_text(&into.join("sheet.json")).unwrap(), "fresh");
        assert!(folder.join("prebaked/old").exists());
        assert_eq!(own::list(&folder).unwrap().len(), 1);
    }
}


#[test]
fn stream_cache_requires_raw_mips() {
    let bench = own::Bench::new().unwrap();
    let file = bench.path("t.stex");
    // 3x2 RGBA8, then 1x1. The last level and flags must be checked too.
    let mut words = [u32::from_le_bytes(*b"GSTF"), 1, 3, 2, 28, 5, 1, 0, 24, 24, 4, 0, 0, 0, 0];
    let save = |header: &[u32], count| {
        let mut bytes: Vec<_> = header.iter().flat_map(|n| n.to_le_bytes()).collect();
        bytes.resize(bytes.len() + count, 0);
        own::write(&file, bytes).unwrap();
        raw_stream(&file).unwrap_or(false)
    };
    assert!(save(&words, 28));
    assert!(!save(&words, 27));
    for (index, value) in [(0, 0), (1, 2), (2, 0), (3, u32::MAX), (5, 6), (6, 32), (9, 22), (10, 3), (11, 4)] {
        let old = words[index];
        words[index] = value;
        assert!(!save(&words, 28));
        words[index] = old;
    }
}
