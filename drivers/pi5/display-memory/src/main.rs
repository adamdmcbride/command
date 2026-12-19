// Startup interlock for the reviewed r26, one-seat, 64 MiB configuration.
// No modesetting, process control, file writes, cache reclaim, or clock changes.
use serde_json::Value;
use sha2::{Digest, Sha256};
use std::{env, fs, io::Read, path::Path, process::ExitCode};

const TOTAL_KIB: u64 = 65536;
const RECOVERY_KIB: u64 = 31380;
// Measured KWin 1080p buffers and the two 64x64 cursor allocations on this board.
const SCANOUT_KIB: u64 = 2 * (8_298_496 / 1024) + 2 * (20_480 / 1024);
const MIN_FREE_KIB: u64 = RECOVERY_KIB + SCANOUT_KIB;
const OUTPUT: &str = "HDMI-A-2";
const CONFIG: &str = "home/steamos/.config/command-kde/kwinoutputconfig.json";

type Check<T> = Result<T, String>;
fn read(path: &Path, limit: u64) -> Check<Vec<u8>> {
    let mut bytes = Vec::new();
    let file = fs::File::open(path).map_err(|e| format!("{}: {e}", path.display()))?;
    file.take(limit + 1)
        .read_to_end(&mut bytes)
        .map_err(|e| e.to_string())?;
    if bytes.is_empty() || bytes.len() as u64 > limit {
        return Err(format!("invalid size for {}", path.display()));
    }
    Ok(bytes)
}
fn text(path: &Path) -> Check<String> {
    String::from_utf8(read(path, 65536)?).map_err(|e| e.to_string())
}
fn hash(data: &[u8]) -> String {
    format!("{:x}", Sha256::digest(data))
}
fn pool(info: &str) -> Check<u64> {
    let field = |key: &str| -> Check<u64> {
        let mut rows = info.lines().filter_map(|l| l.strip_prefix(key));
        let fields: Vec<_> = rows.next().unwrap_or("").split_ascii_whitespace().collect();
        if rows.next().is_some() || fields.len() != 2 || fields[1] != "kB" {
            return Err(format!("invalid {key}"));
        }
        fields[0]
            .parse()
            .map_err(|_| format!("bad number for {key}"))
    };
    let total = field("CmaTotal:")?;
    let free = field("CmaFree:")?;
    if total != TOTAL_KIB || free > total || free % 4 != 0 {
        return Err(format!("unexpected CMA total={total} free={free} KiB"));
    }
    Ok(free)
}

fn memory(info: &str) -> Check<u64> {
    let free = pool(info)?;
    if free < MIN_FREE_KIB {
        return Err(format!("CMA free={free} KiB, require free>={MIN_FREE_KIB}"));
    }
    Ok(free)
}

// Inspect the effective task constraint. With r26's numa_policy=interleave
// the return code of set_mempolicy alone says nothing about placement.
fn client(root: &Path, task: &str) -> Check<u64> {
    if task != "self"
        && !task
            .parse::<u32>()
            .is_ok_and(|p| p > 0 && p.to_string() == task)
    {
        return Err("expected numeric PID".into());
    }
    if text(&root.join("sys/devices/system/node/online"))?.trim() != "0-7" {
        return Err("expected eight online memory nodes".into());
    }
    let proc = root.join("proc");
    let status = text(&proc.join(task).join("status"))?;
    let mut allowed = status
        .lines()
        .filter_map(|l| l.strip_prefix("Mems_allowed_list:"));
    if allowed.next().map(str::trim) != Some("1-7") || allowed.next().is_some() {
        return Err("client memory nodes must be 1-7".into());
    }
    let free = pool(&text(&proc.join("meminfo"))?)?;
    let zones =
        String::from_utf8(read(&proc.join("zoneinfo"), 1024 * 1024)?).map_err(|e| e.to_string())?;
    let mut on_zero = false;
    let mut seen = false;
    for line in zones.lines() {
        if let Some(node) = line.strip_prefix("Node ") {
            on_zero = node.split_once(',').is_some_and(|(id, _)| id.trim() == "0");
        }
        if let Some(count) = line.trim_start().strip_prefix("nr_free_cma ") {
            let pages = count
                .trim()
                .parse::<u64>()
                .map_err(|_| "invalid CMA zone")?;
            if pages != 0 {
                if !on_zero {
                    return Err("free CMA outside node 0".into());
                }
                seen = true;
            }
        }
    }
    if !seen || free == 0 {
        return Err("cannot locate free CMA on node 0".into());
    }
    Ok(free)
}

fn profile(config: &[u8], pins: &[String]) -> Check<()> {
    if !pins.contains(&hash(config)) {
        return Err("KWin profile differs from the reviewed 1080p60 file".into());
    }
    let json: Value = serde_json::from_slice(config).map_err(|e| e.to_string())?;
    let outputs = &json[0]["data"];
    let display = &outputs[0];
    let mode = &display["mode"];
    if json.as_array().map(Vec::len) != Some(2)
        || json[0]["name"] != "outputs"
        || json[1]["name"] != "setups"
        || json[1]["data"].as_array().map(Vec::len) != Some(1)
        || outputs.as_array().map(Vec::len) != Some(1)
        || display["connectorName"] != OUTPUT
        || mode["width"] != 1920
        || mode["height"] != 1080
        || mode["refreshRate"] != 60000
    {
        return Err("require one reviewed HDMI-A-2 1920x1080@60 setup".into());
    }
    Ok(())
}
fn display(root: &Path, edid_pin: &str) -> Check<()> {
    let card = fs::canonicalize(root.join("dev/dri/by-path/platform-gpu-card"))
        .map_err(|e| e.to_string())?;
    let name = card
        .file_name()
        .and_then(|n| n.to_str())
        .ok_or("missing vc4 card")?;
    if name
        .strip_prefix("card")
        .is_none_or(|n| n.parse::<u32>().is_err())
    {
        return Err("unexpected vc4 device".into());
    }
    let mut seen = false;
    for item in fs::read_dir(root.join("sys/class/drm")).map_err(|e| e.to_string())? {
        let item = item.map_err(|e| e.to_string())?;
        let id = item.file_name();
        let id = id.to_str().ok_or("invalid connector name")?;
        if !id.starts_with("card") || !id.contains('-') {
            continue;
        }
        let dir = item.path();
        match text(&dir.join("status"))?.trim() {
            "disconnected" => continue,
            "connected" if id == format!("{name}-{OUTPUT}") => (),
            _ => return Err(format!("unexpected connector or state: {id}")),
        }
        if hash(&read(&dir.join("edid"), 32768)?) != edid_pin
            || !text(&dir.join("modes"))?.lines().any(|m| m == "1920x1080")
        {
            return Err("monitor changed or 1080p mode absent".into());
        }
        seen = true;
    }
    if !seen {
        return Err("reviewed monitor absent".into());
    }
    Ok(())
}
fn single_seat(proc: &Path) -> Check<()> {
    // Called before KWin and before the nested guest. An inactive VT can
    // retain its scanout allocations even if the active VT has changed.
    for entry in fs::read_dir(proc).map_err(|e| e.to_string())? {
        let entry = entry.map_err(|e| e.to_string())?;
        if entry.file_name().to_string_lossy().parse::<u32>().is_err() {
            continue;
        }
        let path = entry.path().join("comm");
        let comm = match fs::read_to_string(&path) {
            Ok(c) => c,
            Err(e) if e.kind() == std::io::ErrorKind::NotFound => continue,
            Err(e) => return Err(format!("{}: {e}", path.display())),
        };
        if matches!(
            comm.trim(),
            "kwin_wayland" | "kwin_x11" | "Hyprland" | "gamescope" | "Xorg" | "weston" | "sway"
        ) {
            return Err(format!(
                "{} still running before primary display startup",
                comm.trim()
            ));
        }
    }
    Ok(())
}
fn check(root: &Path, profile_pins: &[String], edid_pin: &str) -> Check<u64> {
    let proc = root.join("proc");
    single_seat(&proc)?;
    display(root, edid_pin)?;
    let config = root.join(CONFIG);
    if !fs::symlink_metadata(&config)
        .map_err(|e| e.to_string())?
        .is_file()
    {
        return Err("KWin settings must be a regular file".into());
    }
    profile(&read(&config, 1024 * 1024)?, profile_pins)?;
    memory(&text(&proc.join("meminfo"))?)
}
fn main() -> ExitCode {
    let args: Vec<_> = env::args().skip(1).collect();
    if args.first().is_some_and(|v| v == "--check-client") && args.len() <= 2 {
        let task = args.get(1).map_or("self", String::as_str);
        return match client(Path::new("/"), task) {
            Ok(free) => {
                println!("CLIENT_PLACEMENT_OK task={task} allowed=1-7 free_KiB={free}");
                ExitCode::SUCCESS
            }
            Err(reason) => {
                eprintln!("CLIENT_PLACEMENT_HOLD {reason}");
                ExitCode::FAILURE
            }
        };
    }
    if args.len() < 2
        || args.len() > 3
        || args.iter().any(|s| {
            s.len() != 64
                || !s
                    .bytes()
                    .all(|b| b.is_ascii_hexdigit() && !b.is_ascii_uppercase())
        })
    {
        eprintln!("usage: command-display-memory EDID_SHA256 SEED_SHA256 [REWRITE_SHA256]");
        eprintln!("       command-display-memory --check-client [PID]");
        return ExitCode::from(2);
    };
    match check(Path::new("/"), &args[1..], &args[0]) {
        Ok(free) => {
            println!("DISPLAY_MEMORY_READY free_KiB={free} budget_KiB={SCANOUT_KIB}");
            ExitCode::SUCCESS
        }
        Err(reason) => {
            eprintln!("DISPLAY_MEMORY_HOLD {reason}");
            ExitCode::FAILURE
        }
    }
}

#[cfg(test)]
mod tests;
