//! What a person playing says to the AI. They say it to ces itself, in a window of the system's, and it is kept where no game can
//! write: so nothing that a game does can pass for it.
use super::own::Real;
use super::own;
use std::path::{Path, PathBuf};
use std::process::Command;
use std::sync::atomic::{AtomicBool, Ordering};

fn kept(project: &Path) -> Option<PathBuf> {
    let support = super::own::support().real().ok()?;
    let hash = crate::hash(project.to_string_lossy().bytes().map(u64::from));
    Some(support.join(format!("Command Engine/said/{hash:016x}.txt")))
}

/// Asks them, one window at a time.
pub fn ask(project: &Path) {
    static OPEN: AtomicBool = AtomicBool::new(false);
    if OPEN.swap(true, Ordering::Relaxed) {
        return;
    }
    let project = project.to_path_buf();
    std::thread::spawn(move || {
        // (nothing of the game's is in it)
        let out = Command::new("/usr/bin/osascript").args(["-e", "activate", "-e", "text returned of (display dialog \"Tell the AI what you think of this moment of the game.\" with title \"Command Engine\" default answer \"\")"]).output();
        if let Some(out) = out.ok().filter(|out| out.status.success()) {
            if let Some(file) = kept(&project) {
                said(&file, &String::from_utf8_lossy(&out.stdout));
            }
        }
        // (a game that asks for ever leaves some peace)
        std::thread::sleep(std::time::Duration::from_secs(3));
        OPEN.store(false, Ordering::Relaxed);
    });
}

fn said(file: &Path, text: &str) {
    let text = text.split_whitespace().collect::<Vec<_>>().join(" ");
    if !text.is_empty() {
        let _ = own::write(file, own::read_text(file).unwrap_or_default() + &text + "\n");
    }
}

/// What they said since last asked.
pub fn heard(project: &Path) -> Vec<String> {
    kept(project).map(|file| taken(&file)).unwrap_or_default()
}

fn taken(file: &Path) -> Vec<String> {
    let Ok(text) = own::read_text(file) else { return Vec::new() };
    let _ = own::remove(file);
    text.lines().map(String::from).collect()
}

#[cfg(test)]
mod tests {
    #[test]
    fn what_is_said_is_heard_once() {
        let bench = super::own::Bench::new().unwrap();
        let file = bench.path("said/it.txt");
        super::said(&file, "  it is\ntoo hard ");
        super::said(&file, "");
        super::said(&file, "but fun");
        assert_eq!(super::taken(&file), ["it is too hard", "but fun"]);
        assert!(super::taken(&file).is_empty());
    }
}
