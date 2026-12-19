//! For us: read what installed studios sent (R-0691). Runs on the Mac.
//!   studio-logs pull  --url https://<worker> --token <READ_TOKEN> [--into DIR] [--since 2026-12-19]
//!   studio-logs report [DIR]       (DIR: what pull filled, or any folder of events-*.jsonl, e.g. a person's logs folder)
//! The report: installs, sessions, versions, crashes and their last log lines, tools used (count, failures, median and slowest times),
//! frame rates by graphics card, studio window actions, update and consent events, and the commonest errors.
use serde_json::Value;
use std::collections::{BTreeMap, BTreeSet};
use std::path::{Path, PathBuf};
use std::process::Command;

fn main() {
    let args: Vec<String> = std::env::args().skip(1).collect();
    let get = |name: &str| args.iter().position(|a| a == name).and_then(|i| args.get(i + 1)).cloned();
    let home = std::env::var("HOME").unwrap_or_default();
    let default_dir = PathBuf::from(&home).join("Developer/command-studio-logs");
    let code = match args.first().map(String::as_str) {
        Some("pull") => pull(
            &get("--url").or_else(|| std::env::var("STUDIO_LOGS_URL").ok()).unwrap_or_default(),
            &get("--token").or_else(|| std::env::var("STUDIO_LOGS_TOKEN").ok()).unwrap_or_default(),
            &get("--into").map(PathBuf::from).unwrap_or(default_dir),
            &get("--since").unwrap_or_default(),
        ),
        Some("report") => report(&args.get(1).map(PathBuf::from).unwrap_or(default_dir)),
        _ => {
            eprintln!("studio-logs pull --url URL --token TOKEN [--into DIR] [--since YYYY-MM-DD]\nstudio-logs report [DIR]");
            2
        }
    };
    std::process::exit(code);
}

fn curl(url: &str, token: &str, out: Option<&Path>) -> Result<Vec<u8>, String> {
    let mut command = Command::new("curl");
    command.args(["-fsS", "--max-time", "120", "-H", &format!("Authorization: Bearer {token}")]);
    if let Some(out) = out {
        command.arg("-o").arg(out);
    }
    let done = command.arg(url).output().map_err(|e| e.to_string())?;
    if done.status.success() { Ok(done.stdout) } else { Err(format!("{url}: {}", String::from_utf8_lossy(&done.stderr).trim())) }
}

fn encode(text: &str) -> String {
    text.bytes().map(|b| if b.is_ascii_alphanumeric() || b"-_./".contains(&b) { (b as char).to_string() } else { format!("%{b:02X}") }).collect()
}

fn pull(url: &str, token: &str, into: &Path, since: &str) -> i32 {
    if !url.starts_with("https://") || token.is_empty() {
        eprintln!("need --url https://... and --token (or STUDIO_LOGS_URL and STUDIO_LOGS_TOKEN)");
        return 2;
    }
    let mut fetched = 0;
    for prefix in ["events/", "reports/"] {
        let mut cursor = String::new();
        loop {
            let list = format!("{url}/v1/list?prefix={}{}", encode(prefix), if cursor.is_empty() { String::new() } else { format!("&cursor={}", encode(&cursor)) });
            let page: Value = match curl(&list, token, None).and_then(|b| serde_json::from_slice(&b).map_err(|e| e.to_string())) {
                Ok(page) => page,
                Err(error) => { eprintln!("{error}"); return 1; }
            };
            for item in page["keys"].as_array().into_iter().flatten() {
                let key = item["key"].as_str().unwrap_or("");
                let day = key.split('/').nth(1).unwrap_or("");
                if key.contains("..") || (!since.is_empty() && day < since) {
                    continue;
                }
                let path = into.join(key);
                if path.is_file() {
                    continue;
                }
                let _ = std::fs::create_dir_all(path.parent().unwrap());
                if let Err(error) = curl(&format!("{url}/v1/get?key={}", encode(key)), token, Some(&path)) {
                    eprintln!("{error}");
                    continue;
                }
                fetched += 1;
            }
            match page["cursor"].as_str() {
                Some(next) => cursor = next.to_string(),
                None => break,
            }
        }
    }
    println!("fetched {fetched} new files into {}", into.display());
    0
}

fn files(dir: &Path, found: &mut Vec<PathBuf>) {
    for entry in std::fs::read_dir(dir).into_iter().flatten().flatten() {
        let path = entry.path();
        if path.is_dir() {
            files(&path, found);
        } else if path.extension().is_some_and(|e| e == "jsonl") {
            found.push(path);
        }
    }
}

fn percentile(values: &mut [f64], at: f64) -> f64 {
    if values.is_empty() {
        return 0.0;
    }
    values.sort_by(|a, b| a.total_cmp(b));
    values[((values.len() - 1) as f64 * at).round() as usize]
}

fn report(dir: &Path) -> i32 {
    let mut found = Vec::new();
    files(dir, &mut found);
    let mut events = Vec::new();
    for path in &found {
        for line in std::fs::read_to_string(path).unwrap_or_default().lines() {
            if let Ok(event) = serde_json::from_str::<Value>(line) {
                events.push(event);
            }
        }
    }
    if events.is_empty() {
        println!("no events in {}", dir.display());
        return 1;
    }
    let text = |e: &Value, k: &str| e[k].as_str().unwrap_or("?").to_string();
    let installs: BTreeSet<String> = events.iter().map(|e| text(e, "install")).collect();
    let sessions: BTreeSet<String> = events.iter().filter_map(|e| e["session"].as_str().map(str::to_string)).collect();
    let mut versions: BTreeMap<String, usize> = BTreeMap::new();
    let mut kinds: BTreeMap<String, usize> = BTreeMap::new();
    let mut tools: BTreeMap<String, (usize, usize, Vec<f64>)> = BTreeMap::new();
    let mut errors: BTreeMap<String, usize> = BTreeMap::new();
    let mut fps: BTreeMap<String, Vec<f64>> = BTreeMap::new();
    let mut actions: BTreeMap<String, usize> = BTreeMap::new();
    let mut crashes = Vec::new();
    let mut session_seconds = Vec::new();
    let mut systems: BTreeMap<String, usize> = BTreeMap::new();
    for e in &events {
        let kind = text(e, "kind");
        *kinds.entry(kind.clone()).or_default() += 1;
        if kind == "session_start" {
            *versions.entry(text(e, "app")).or_default() += 1;
        }
        match kind.as_str() {
            "tool" => {
                let entry = tools.entry(text(e, "name")).or_default();
                entry.0 += 1;
                if e["ok"] == Value::Bool(false) {
                    entry.1 += 1;
                    *errors.entry(format!("{}: {}", text(e, "name"), text(e, "error"))).or_default() += 1;
                }
                entry.2.push(e["ms"].as_f64().unwrap_or(0.0));
            }
            "perf" => fps.entry(text(e, "gpu")).or_default().push(e["fps"].as_f64().unwrap_or(0.0)),
            "system" => *systems.entry(format!("{} | {} | {} MB", text(e, "os"), text(e, "gpu"), e["ram_mb"].as_u64().unwrap_or(0))).or_default() += 1,
            "action" => *actions.entry(text(e, "name")).or_default() += 1,
            "error" => *errors.entry(format!("studio: {}", text(e, "message"))).or_default() += 1,
            "session_end" => session_seconds.push(e["seconds"].as_f64().unwrap_or(0.0)),
            "crash" => crashes.push(e.clone()),
            _ => {}
        }
    }
    println!("# Command Engine Studio logs: {}\n", dir.display());
    println!("{} events, {} installs, {} sessions, {} crashes", events.len(), installs.len(), sessions.len(), crashes.len());
    println!("session length: median {:.0} s, longest {:.0} s", percentile(&mut session_seconds.clone(), 0.5), percentile(&mut session_seconds, 1.0));
    println!("\n## Versions started\n{}", versions.iter().map(|(v, n)| format!("  {v}: {n}")).collect::<Vec<_>>().join("\n"));
    println!("\n## Machines\n{}", systems.iter().map(|(s, n)| format!("  {n} x {s}")).collect::<Vec<_>>().join("\n"));
    println!("\n## Frame rate in the studio window (by graphics card)");
    for (gpu, values) in &mut fps {
        println!("  {gpu}: median {:.0} fps, worst 5% {:.0} fps ({} samples)", percentile(values, 0.5), percentile(values, 0.05), values.len());
    }
    println!("\n## Tools (calls, failures, median ms, slowest 5% ms)");
    let mut ranked: Vec<_> = tools.iter_mut().collect();
    ranked.sort_by_key(|(_, (n, _, _))| std::cmp::Reverse(*n));
    for (name, (n, failed, ms)) in ranked {
        println!("  {name}: {n}, {failed} failed, {:.0}, {:.0}", percentile(ms, 0.5), percentile(ms, 0.95));
    }
    println!("\n## Studio window actions\n{}", actions.iter().map(|(a, n)| format!("  {a}: {n}")).collect::<Vec<_>>().join("\n"));
    let mut common: Vec<_> = errors.into_iter().collect();
    common.sort_by_key(|(_, n)| std::cmp::Reverse(*n));
    println!("\n## Commonest errors\n{}", common.iter().take(15).map(|(e, n)| format!("  {n} x {e}")).collect::<Vec<_>>().join("\n"));
    println!("\n## Crashes (newest 5)");
    for crash in crashes.iter().rev().take(5) {
        println!("  app {} code {} after {} s\n    {}", text(crash, "app"), crash["code"], crash["seconds"], text(crash, "log_tail").lines().rev().take(6).collect::<Vec<_>>().into_iter().rev().collect::<Vec<_>>().join("\n    "));
    }
    println!("\n## Event kinds\n{}", kinds.iter().map(|(k, n)| format!("  {k}: {n}")).collect::<Vec<_>>().join("\n"));
    0
}
