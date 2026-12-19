//! A game played from a shell goes on between calls, as it does over MCP: a ces of its own keeps it, until it is stopped or forgotten.
use super::game;
use super::list::{Answer, Tools};
use serde_json::{json, Value};
use std::io::{BufRead, BufReader, Read, Write};
use std::net::Shutdown;
use std::os::unix::net::{UnixListener, UnixStream};
use std::os::unix::process::CommandExt;
use std::path::{Path, PathBuf};
use std::process::{Command, Stdio};
use std::sync::atomic::{AtomicBool, Ordering};
use std::sync::{Arc, Mutex};
use std::time::{Duration, Instant};

const FORGOTTEN: Duration = Duration::from_secs(300);

/// Where a game's keeper listens. Another after ces is built anew.
fn door(project: &Path) -> Result<PathBuf, String> {
    let me = std::env::current_exe().and_then(|me| Ok((me.metadata()?.modified()?, me))).map_err(|error| error.to_string())?;
    let hash = crate::hash(format!("{me:?}{}", project.display()).bytes().map(u64::from));
    Ok(std::env::temp_dir().join(format!("ces-{hash:016x}")))
}

/// A tool's answer about the game that is kept; None if none is, and `begin` is not asked.
pub fn ask(project: &Path, name: &str, args: &Value, begin: bool) -> Result<Option<Answer>, String> {
    let door = door(project)?;
    let mut link = UnixStream::connect(&door);
    if link.is_err() {
        if !begin {
            return Ok(None);
        }
        let me = std::env::current_exe().map_err(|error| error.to_string())?;
        Command::new(me).arg("keep").arg(&door).arg(project).current_dir("/").process_group(0)
            .stdin(Stdio::null()).stdout(Stdio::null()).stderr(Stdio::null()).spawn().map_err(|error| error.to_string())?;
        let start = Instant::now();
        while link.is_err() && start.elapsed() < Duration::from_secs(10) {
            std::thread::sleep(Duration::from_millis(5));
            link = UnixStream::connect(&door);
        }
    }
    let mut link = link.map_err(|error| format!("{}: {error}", door.display()))?;
    writeln!(link, "{}", json!({"name": name, "args": args})).map_err(|error| error.to_string())?;
    let mut line = String::new();
    BufReader::new(link).read_line(&mut line).map_err(|error| error.to_string())?;
    let answer: Value = serde_json::from_str(&line).map_err(|_| "the game's keeper has ended: call play again")?;
    Ok(Some(Answer { text: answer["text"].as_str().unwrap_or("").into(), picture: answer["picture"].as_str().map(PathBuf::from), failed: answer["failed"] == json!(true) }))
}

/// `ces keep DOOR PROJECT`: what `ask` begins.
pub fn main(args: &[String]) -> i32 {
    let [door, project] = args else { return 2 };
    if UnixStream::connect(door).is_ok() {
        return 0; // another was first
    }
    let _ = std::fs::remove_file(door); // not a game's
    let Ok(listener) = UnixListener::bind(door) else { return 1 };
    let _ = listener.set_nonblocking(true);
    let tools = Arc::new(Mutex::new(Tools::default()));
    let mut asked = Instant::now();
    while asked.elapsed() < FORGOTTEN && Path::new(project).exists() {
        if let Ok((link, _)) = listener.accept() {
            let (tools, door) = (Arc::clone(&tools), PathBuf::from(door));
            std::thread::spawn(move || answer(&tools, &door, link));
            asked = Instant::now();
        } else if tools.try_lock().is_err() {
            asked = Instant::now(); // it is busy
        }
        std::thread::sleep(Duration::from_millis(5));
    }
    let _ = std::fs::remove_file(door); // not a game's
    0
}

/// One call. A game that is busy, or stuck, ends when it is stopped, or when whoever asked is gone.
fn answer(tools: &Mutex<Tools>, door: &Path, mut link: UnixStream) {
    let mut line = String::new();
    let _ = link.set_nonblocking(false);
    let _ = link.set_read_timeout(Some(Duration::from_secs(5)));
    let _ = BufReader::new(&link).read_line(&mut line);
    let Ok(request) = serde_json::from_str::<Value>(&line) else { return };
    let name = request["name"].as_str().unwrap_or("");
    if name == "stop" && tools.try_lock().is_err() {
        game::end_all();
    }
    let Ok(mut tools) = tools.lock() else { return };
    let done = Arc::new(AtomicBool::new(false));
    if let Ok(mut gone) = link.try_clone() {
        let done = Arc::clone(&done);
        let _ = gone.set_read_timeout(None);
        std::thread::spawn(move || {
            let _ = gone.read(&mut [0]);
            if !done.load(Ordering::Relaxed) {
                game::end_all();
            }
        });
    }
    let answer = tools.call(name, &request["args"]);
    done.store(true, Ordering::Relaxed);
    let _ = writeln!(link, "{}", json!({"text": answer.text, "picture": answer.picture, "failed": answer.failed}));
    let _ = link.shutdown(Shutdown::Both);
    if name == "stop" {
        let _ = std::fs::remove_file(door); // not a game's
        std::process::exit(0);
    }
}
