//! A person's wish for a game, carried out by the AI on this machine: what the studio's own window (`app/`) runs. `ces ask` tells which
//! AIs are here; `ces ask WHO FOLDER` has the wish on stdin, one line of JSON, and tells a line of JSON at a time what the AI says and
//! does. It stops when stdin closes.
use super::own;
use serde_json::{json, Value};
use std::io::{BufRead, BufReader, Read, Write};
#[cfg(unix)]
use std::os::unix::process::CommandExt;
#[cfg(windows)]
use std::os::windows::process::CommandExt;
use std::path::{Path, PathBuf};
use std::process::{Command, Stdio};
use std::sync::atomic::{AtomicBool, Ordering};
use std::sync::Arc;

const AIS: [&str; 2] = ["claude", "codex"];

/// Where programs are: an app opened from the Finder is told little of it.
fn places() -> Vec<PathBuf> {
    let mut all = Vec::new();
    if let Some(home) = std::env::var_os(if cfg!(windows) { "USERPROFILE" } else { "HOME" }) {
        all.extend([".local/bin", ".claude/local", ".bun/bin"].map(|place| Path::new(&home).join(place)));
    }
    #[cfg(unix)]
    all.extend(["/opt/homebrew/bin", "/usr/local/bin", "/usr/bin", "/bin"].map(PathBuf::from));
    #[cfg(windows)]
    if let Some(app) = std::env::var_os("LOCALAPPDATA") {
        all.push(Path::new(&app).join("Microsoft/WinGet/Links"));
    }
    all.extend(std::env::split_paths(&std::env::var_os("PATH").unwrap_or_default()));
    all.retain(|dir| dir.is_absolute());
    all
}

pub fn program(name: &str) -> Option<PathBuf> {
    let file = format!("{name}{}", std::env::consts::EXE_SUFFIX);
    places().into_iter().map(|place| place.join(&file)).find(|path| path.metadata().is_ok_and(|m| own::runnable(&m)))
}

pub fn main(args: &[String]) -> i32 {
    if let [word, who] = args {
        if word == "sign_in" {
            return sign_in(who);
        }
    }
    let [who, folder, ..] = args else {
        println!("{}", json!(AIS.iter().filter(|name| program(name).is_some()).collect::<Vec<_>>()));
        return 0;
    };
    let failed = run(who, Path::new(folder)).err();
    tell(&json!({"end": failed.clone().unwrap_or_default(), "failed": failed.is_some()}));
    i32::from(failed.is_some())
}

/// In a window of the Terminal's: the AI's own way to sign in, which is between the person and it.
fn sign_in(who: &str) -> i32 {
    let words: &[&str] = if who == "claude" { &["auth", "login"] } else { &["login"] };
    if !AIS.contains(&who) { return 1; }
    let Some(program) = program(who) else { return 1 };
    #[cfg(windows)]
    {
        // CREATE_NEW_CONSOLE gives login its own terminal, without a command shell.
        Command::new(program).args(words).creation_flags(0x10).spawn().map_or(1, |_| 0)
    }
    #[cfg(target_os = "linux")]
    {
        for (name, flag) in [("x-terminal-emulator", "-e"), ("konsole", "-e"), ("gnome-terminal", "--"), ("xterm", "-e")] {
            if let Some(terminal) = self::program(name) {
                return Command::new(terminal).arg(flag).arg(&program).args(words)
                    .spawn().map_or(1, |_| 0);
            }
        }
        eprintln!("Run {who} {} in your terminal", words.join(" "));
        1
    }
    #[cfg(target_os = "macos")]
    {
    let line = format!("'{}' {}", program.display().to_string().replace('\'', "'\\''"), words.join(" "));
    let script = format!("tell application \"Terminal\"\nactivate\ndo script {}\nend tell", json!(line));
    Command::new("/usr/bin/osascript").args(["-e", &script]).status().map_or(1, |status| i32::from(!status.success()))
    }
}

fn tell(line: &Value) {
    let mut out = std::io::stdout();
    let _ = writeln!(out, "{line}").and_then(|()| out.flush());
}

fn run(who: &str, folder: &Path) -> Result<(), String> {
    if !AIS.contains(&who) {
        return Err(format!("there is no AI named {who}"));
    }
    let program = program(who).ok_or_else(|| format!("{who} is not on this machine"))?;
    let folder = super::list::project(&json!({"project": folder}))?;
    own::make_folder(&folder)?;
    let mut line = String::new();
    std::io::stdin().read_line(&mut line).map_err(|error| error.to_string())?;
    let wish: String = serde_json::from_str(&line).map_err(|error| format!("the wish is not JSON: {error}"))?;
    let me = std::env::current_exe().map_err(|error| error.to_string())?.display().to_string();

    let mut ai = Command::new(program);
    if who == "claude" {
        // it has the tools and the game's folder, and nothing else: no shell, and nothing that the game's folder sets up
        ai.args(["-p", "--output-format", "stream-json", "--verbose", "--permission-mode", "acceptEdits", "--setting-sources", "user",
            "--settings", r#"{"disableAllHooks":true}"#, "--strict-mcp-config", "--mcp-config"])
            .arg(json!({"mcpServers": {"engine": {"command": me, "args": ["mcp"]}}}).to_string())
            .args(["--tools", "Read,Edit,Write,Glob,Grep", "--allowedTools", "mcp__engine", "--", &prompt(&folder, &wish)]);
    } else {
        ai.args(["exec", "--json", "--ignore-user-config", "--ignore-rules", "--skip-git-repo-check", "-s", "workspace-write", "-c", &format!("mcp_servers.engine.command={}", json!(me)),
            "-c", "mcp_servers.engine.args=[\"mcp\"]", "-c", "mcp_servers.engine.default_tools_approval_mode=\"approve\"", "-c", "mcp_servers.engine.tool_timeout_sec=900", "--", &prompt(&folder, &wish)]);
    }
    let paths = std::env::join_paths(places()).map_err(|error| error.to_string())?;
    #[cfg(unix)]
    ai.process_group(0);
    #[cfg(windows)]
    ai.creation_flags(0x08000000); // CREATE_NO_WINDOW
    let mut ai = ai.env("PATH", paths).current_dir(&folder).stdin(Stdio::null()).stdout(Stdio::piped()).stderr(Stdio::piped())
        .spawn().map_err(|error| format!("{who}: {error}"))?;

    // whoever asked may stop it: the AI, its tools and the game they run are one group
    let stopped = Arc::new(AtomicBool::new(false));
    let (stop, id) = (Arc::clone(&stopped), ai.id());
    std::thread::spawn(move || {
        let _ = std::io::stdin().read_to_end(&mut Vec::new());
        stop.store(true, Ordering::Relaxed);
        #[cfg(unix)]
        let _ = Command::new("/bin/kill").args(["-TERM", "--", &format!("-{id}")]).status();
        #[cfg(windows)]
        if let Some(root) = std::env::var_os("SystemRoot") {
            let _ = Command::new(Path::new(&root).join("System32/taskkill.exe"))
                .args(["/PID", &id.to_string(), "/T", "/F"]).creation_flags(0x08000000).output();
        }
    });
    let wrong = ai.stderr.take();
    let wrong = std::thread::spawn(move || {
        let mut last = String::new();
        for line in wrong.into_iter().flat_map(|wrong| BufReader::new(wrong).lines()).map_while(Result::ok) {
            if !line.trim().is_empty() {
                last = line;
            }
        }
        last
    });
    let mut trouble = None;
    for line in ai.stdout.take().into_iter().flat_map(|out| BufReader::new(out).lines()).map_while(Result::ok) {
        let Ok(line) = serde_json::from_str::<Value>(&line) else { continue };
        // (it says why it can not go on as it says all else)
        let says = heard(&line);
        for line in says.iter().filter(|line| !signed_out(line["says"].as_str().unwrap_or(""))) {
            tell(line);
        }
        trouble = went_wrong(&line).or(trouble);
    }
    let good = ai.wait().is_ok_and(|status| status.success());
    if stopped.load(Ordering::Relaxed) {
        return Err("Stopped.".into());
    }
    let diagnostic = wrong.join().unwrap_or_default();
    if !good && trouble.is_none() {
        trouble = Some(if diagnostic.is_empty() { format!("{who} stopped without a message") } else { diagnostic });
    }
    match trouble {
        Some(trouble) if signed_out(&trouble) => {
            tell(&json!({"sign_in": who}));
            Err("You are not signed in yet.".into())
        }
        Some(trouble) => Err(plain(&trouble)),
        None => Ok(()),
    }
}

fn prompt(folder: &Path, wish: &str) -> String {
    let start = if folder.join("project.godot").is_file() {
        "The game is there. Read its AGENTS.md and NOTES.md first."
    } else {
        "There is no game yet. Begin with the tool new_game, its `project` this folder: choose the kind, and a short good name for the game. Then read its AGENTS.md."
    };
    format!("You make a game for a person, in the folder {}. They are not a programmer. They see only what you write to them, in a small window: short, plain sentences, no file names and no code. \
        {start} Work until what they ask for is there, played and looked at by you, and `check` passes; ask them nothing. At the end: what they can do now, in two or three sentences, and the keys.\n\nThey ask: {wish}", folder.display())
}

fn signed_out(text: &str) -> bool {
    let text = text.to_ascii_lowercase();
    ["not logged in", "please run /login", "oauth token has expired", "401 unauthorized", "codex login", "claude auth login"]
        .iter().any(|words| text.contains(words))
}

/// What went wrong, out of the JSON it may come in.
fn plain(text: &str) -> String {
    let json: Value = serde_json::from_str(text).unwrap_or_default();
    json["error"]["message"].as_str().unwrap_or(text).to_string()
}

/// What a line of the AI's own says of what it says and does.
fn heard(line: &Value) -> Vec<Value> {
    let does = |name: &str, input: &Value| json!({"does": deed(name, input)});
    if line["type"] == "assistant" {
        return line["message"]["content"].as_array().into_iter().flatten().filter_map(|part| match part["type"].as_str()? {
            "text" => Some(json!({"says": part["text"].as_str()?.trim()})),
            "tool_use" => Some(does(part["name"].as_str()?, &part["input"])),
            _ => None,
        }).collect();
    }
    let item = &line["item"];
    match (line["type"].as_str().unwrap_or(""), item["type"].as_str().unwrap_or("")) {
        ("item.completed", "agent_message") => vec![json!({"says": item["text"].as_str().unwrap_or("").trim()})],
        ("item.started", "mcp_tool_call") => vec![does(item["tool"].as_str().unwrap_or(""), &item["arguments"])],
        ("item.started", "command_execution") => vec![does("Read", &Value::Null)],
        ("item.completed", "file_change") => vec![does("Edit", &json!({"file_path": item["changes"][0]["path"]}))],
        _ => Vec::new(),
    }
}

fn deed(name: &str, input: &Value) -> String {
    let file = input["file_path"].as_str().and_then(|path| Path::new(path).file_name()).map(|name| format!(" {}", name.to_string_lossy())).unwrap_or_default();
    match name.rsplit("__").next().unwrap_or("") {
        "new_game" => "Starting a new game".into(),
        "play" => "Playing it".into(),
        "check" => "Checking it".into(),
        "model" => "Looking at a model".into(),
        "make" => format!("Making a {}", input["what"].as_str().unwrap_or("thing")),
        "build" => "Making it an app".into(),
        "Edit" | "Write" => format!("Writing{file}"),
        "lookup" | "state" | "stop" | "Read" | "Glob" | "Grep" => "Looking things up".into(),
        _ => "Working".into(),
    }
}

fn went_wrong(line: &Value) -> Option<String> {
    let text = match line["type"].as_str()? {
        "result" if line["is_error"] == true => line["result"].as_str().unwrap_or("the AI stopped before it was done"),
        "turn.failed" => line["error"]["message"].as_str()?,
        _ => return None,
    };
    Some(text.to_string())
}

#[cfg(test)]
mod tests {
    use serde_json::json;
    #[test]
    fn what_either_ai_says_and_does_is_heard() {
        let claude = json!({"type": "assistant", "message": {"content": [{"type": "text", "text": " Hello. "}, {"type": "tool_use", "name": "mcp__engine__play", "input": {}},
            {"type": "tool_use", "name": "Write", "input": {"file_path": "/a/main.gd"}}]}});
        assert_eq!(super::heard(&claude), [json!({"says": "Hello."}), json!({"does": "Playing it"}), json!({"does": "Writing main.gd"})]);
        assert_eq!(super::heard(&json!({"type": "item.completed", "item": {"type": "agent_message", "text": "Hi"}})), [json!({"says": "Hi"})]);
        assert_eq!(super::heard(&json!({"type": "item.started", "item": {"type": "mcp_tool_call", "tool": "make", "arguments": {"what": "model"}}})), [json!({"does": "Making a model"})]);
        assert!(super::heard(&json!({"type": "user"})).is_empty());
        assert_eq!(super::went_wrong(&json!({"type": "result", "is_error": true, "result": "no credit"})).as_deref(), Some("no credit"));
        assert_eq!(super::plain(r#"{"error":{"message":"no such model"}}"#), "no such model");
        assert!(super::signed_out("Please run codex login"));
        assert!(super::signed_out("NOT LOGGED IN"));
        assert!(!super::signed_out("no credits"));
        assert!(super::signed_out("Not logged in · Please run /login"));
        assert!(super::went_wrong(&json!({"type": "result", "is_error": false, "result": "fine"})).is_none());
    }
}
