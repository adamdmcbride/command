//! What the studio was used for, kept as lines in the studio's event log (R-0691/R-0692): which tool, how long, whether it worked.
//! Never the arguments, a game's text or its files. Written only for the installed studio (its launcher names the folder in
//! COMMAND_STUDIO_DATA; on Windows the installed folder is also found without it), and sent only if the person said yes (the launcher does that).
use serde_json::{json, Value};
use std::io::Write;
use std::path::PathBuf;

fn folder() -> Option<PathBuf> {
    if let Some(path) = std::env::var_os("COMMAND_STUDIO_DATA") {
        return Some(PathBuf::from(path));
    }
    let installed = super::own::support().join("Command Engine Studio");
    (cfg!(windows) && installed.join("install-id").is_file()).then_some(installed)
}

fn day(ms: u128) -> String {
    let z = (ms / 86_400_000) as i64 + 719_468;
    let era = z.div_euclid(146_097);
    let doe = z - era * 146_097;
    let yoe = (doe - doe / 1460 + doe / 36_524 - doe / 146_096) / 365;
    let doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
    let mp = (5 * doy + 2) / 153;
    let d = doy - (153 * mp + 2) / 5 + 1;
    let m = if mp < 10 { mp + 3 } else { mp - 9 };
    format!("{:04}{:02}{:02}", yoe + era * 400 + i64::from(m <= 2), m, d)
}

/// No person's name or folders in a log line.
fn scrub(text: &str) -> String {
    let mut text = text.to_string();
    for var in ["USERPROFILE", "HOME", "LOCALAPPDATA", "APPDATA"] {
        if let Some(value) = std::env::var_os(var).map(|v| v.to_string_lossy().to_string()).filter(|v| v.len() > 3) {
            text = text.replace(&value, &format!("%{var}%")).replace(&value.replace('\\', "/"), &format!("%{var}%"));
        }
    }
    for var in ["USERNAME", "USER"] {
        if let Some(value) = std::env::var(var).ok().filter(|v| v.len() > 2) {
            text = text.replace(&value, "user");
        }
    }
    text
}

/// One tool call: its name, how it was asked (mcp or the command line), milliseconds, and the first line of its answer if it failed.
pub fn tool(name: &str, via: &str, ms: u128, failed: bool, text: &str) {
    let mut line = json!({ "kind": "tool", "name": name, "via": via, "ms": ms as u64, "ok": !failed });
    if failed {
        line["error"] = json!(text.lines().next().unwrap_or("").chars().take(240).collect::<String>());
    }
    write(line);
}

pub fn write(mut line: Value) {
    let Some(folder) = folder() else { return };
    let ms = std::time::SystemTime::now().duration_since(std::time::UNIX_EPOCH).map_or(0, |t| t.as_millis());
    line["v"] = json!(1);
    line["t"] = json!(ms as u64);
    line["from"] = json!("ces");
    line["ces"] = json!(env!("CARGO_PKG_VERSION"));
    for (key, var) in [("app", "COMMAND_STUDIO_VERSION"), ("session", "COMMAND_STUDIO_SESSION")] {
        if let Ok(value) = std::env::var(var) {
            line[key] = json!(value);
        }
    }
    if let Ok(id) = std::fs::read_to_string(folder.join("install-id")) { // not a game's: the studio's own folder
        line["install"] = json!(id.trim());
    }
    let logs = folder.join("logs");
    let _ = std::fs::create_dir_all(&logs); // not a game's
    if let Ok(mut file) = std::fs::OpenOptions::new().create(true).append(true).open(logs.join(format!("events-{}.jsonl", day(ms)))) { // not a game's
        let _ = writeln!(file, "{}", scrub(&line.to_string()));
    }
}

#[cfg(test)]
mod tests {
    #[test]
    fn days_are_dates() {
        assert_eq!(super::day(0), "19700101");
        assert_eq!(super::day(1_798_675_200_000), "20261231");
    }
}
