mod build;
mod cpu_import;
mod input;
#[cfg(all(test, unix))]
mod matrix;
mod pin;
mod plan;
mod windows;
use serde_json::{json, Value};
use sha2::{Digest, Sha256};
use std::{
    env,
    fs::File,
    io::{self, Read, Write},
    path::{Path, PathBuf},
    process::{Command, Stdio},
};

fn sha(path: &Path) -> io::Result<String> {
    hash(&mut File::open(path)?)
}
fn hash(file: &mut File) -> io::Result<String> {
    let mut digest = Sha256::new();
    io::copy(file, &mut digest)?;
    Ok(format!("{:x}", digest.finalize()))
}

fn host() -> &'static str {
    if cfg!(target_arch = "aarch64") {
        "mac"
    } else {
        "mac-intel"
    }
}

fn worker(path: &Path) -> io::Result<String> {
    let mut file = File::open(path)?;
    let mut header = [0; 16];
    file.read_exact(&mut header)?;
    let (cpu, sub) = if host() == "mac" {
        (0x100000c_u32, 0_u32)
    } else {
        (0x1000007, 3)
    };
    if header[0..4] != [0xcf, 0xfa, 0xed, 0xfe]
        || header[4..8] != cpu.to_le_bytes()
        || header[8..12] != sub.to_le_bytes()
        || header[12..16] != 2u32.to_le_bytes()
    {
        return Err(io::Error::other(
            "Build All needs the selected Studio architecture",
        ));
    }
    let mut hash = Sha256::new();
    hash.update(header);
    io::copy(&mut file, &mut hash)?;
    Ok(format!("{:x}", hash.finalize()))
}

fn select(studio: &Path) -> io::Result<(PathBuf, String)> {
    if !cfg!(target_os = "macos") {
        return Err(io::Error::other("needs approved host Studio"));
    }
    let out = Command::new("/usr/bin/python3")
        .arg("-IB")
        .arg(studio.parent().unwrap().join("scripts/studio-runtime.py"))
        .current_dir(studio)
        .env_remove("COMMAND_ENGINE")
        .output()?;
    if !out.status.success() {
        return Err(io::Error::other(
            String::from_utf8_lossy(&out.stderr).trim().to_owned(),
        ));
    }
    let stdout = std::str::from_utf8(&out.stdout).map_err(io::Error::other)?;
    let path = stdout.strip_suffix('\n').unwrap_or(stdout);
    if !path.starts_with('/') || path.contains(['\n', '\r']) {
        return Err(io::Error::other("invalid Studio path"));
    }
    let path = PathBuf::from(path);
    Ok((path.clone(), worker(&path)?))
}

fn dispatch(studio: &Path, project: &Path, kind: &str, out: &Path) -> io::Result<Value> {
    let (exe, sha) = select(studio)?;
    let args = json!({"project":project,"kind":kind});
    let status = build::command(&exe, studio, out)
        .arg("build")
        .arg(args.to_string())
        .current_dir(studio)
        .env_remove("COMMAND_ENGINE")
        .stdout(Stdio::from(io::stderr()))
        .status()?;
    if !status.success() {
        return Err(io::Error::other(format!("Studio export returned {status}")));
    }
    if worker(&exe)? != sha {
        return Err(io::Error::other("Studio changed during export"));
    }
    Ok(json!({"executable":exe,"sha256":sha}))
}

fn export(
    rows: &mut Value,
    supplied: bool,
    mut run: impl FnMut(&str) -> io::Result<Value>,
) -> bool {
    let host = host();
    let other = if host == "mac" { "mac-intel" } else { "mac" };
    let mut ok = true;
    for kind in [
        host,
        other,
        "windows",
        "pi",
        "linux",
        "linux-arm",
        "ios",
        "tvos",
        "page",
    ] {
        let simulator = format!("{kind}-simulator");
        let mut row = if matches!(kind, "ios" | "tvos")
            && rows[kind]["state"] != "built"
            && rows[&simulator]["state"] == "built"
        {
            simulator.as_str()
        } else {
            kind
        };
        if !matches!(
            rows[row]["state"].as_str(),
            Some("built" | "templates built")
        ) {
            continue;
        }
        let mut action = kind;
        if kind == host {
            rows[row]["export"] = json!("kit only, host export uses selected Studio");
            if supplied {
                rows[row]["error"] = json!("an imported host kit cannot be exported as Studio");
                return false;
            }
            row = "app";
            action = "app";
            rows[row] = json!({"state":"selected Studio","physical":"unverified"});
        }
        match run(action) {
            Ok(identity) => {
                rows[row]["worker"] = identity;
                rows[row]["export"] = json!("exported");
            }
            Err(error) => {
                rows[row]["error"] = json!(error.to_string());
                rows[row]["export"] = json!("failed");
                ok = false;
            }
        }
    }
    ok
}

const HELP: &str = "Usage: ./build.sh all [--dry-run] [--output DIRECTORY] [--inputs FILE] [--inputs-only] [--project DIRECTORY]
Stage source kits or verified desktop profiles. With --project, run exports using the approved Studio installation.";

fn main() -> io::Result<std::process::ExitCode> {
    use std::{fs, process::ExitCode};
    let studio = Path::new(env!("CARGO_MANIFEST_DIR"))
        .parent()
        .unwrap()
        .parent()
        .unwrap();
    if env::args_os().nth(1).as_deref() == Some(std::ffi::OsStr::new("pin")) {
        pin::dispatch(
            &studio.join("engine"),
            &env::args().skip(2).collect::<Vec<_>>(),
        )?;
        return Ok(ExitCode::SUCCESS);
    }
    let mut arguments = env::args_os().skip(1);
    if env::args_os().nth(1).as_deref() == Some(std::ffi::OsStr::new("windows")) {
        windows::dispatch(env::args_os().skip(2))?;
        return Ok(ExitCode::SUCCESS);
    }
    let mut output = studio.join("target/all");
    let mut inputs = json!({});
    let mut project = None;
    let (mut only, mut dry) = (false, false);
    let mut seen = std::collections::HashSet::new();
    while let Some(arg) = arguments.next() {
        if !seen.insert(arg.clone()) {
            return Err(io::Error::other("duplicate option"));
        }
        let mut path = || {
            arguments
                .next()
                .filter(|p| !p.is_empty() && !p.as_encoded_bytes().starts_with(b"-"))
                .map(PathBuf::from)
                .ok_or_else(|| {
                    io::Error::other(format!("missing path after {}", Path::new(&arg).display()))
                })
        };
        match arg.to_str() {
            Some("--output") => output = path()?,
            Some("--inputs") => {
                inputs = serde_json::from_reader::<_, input::Unique>(File::open(path()?)?)?.0
            }
            Some("--inputs-only") => only = true,
            Some("--dry-run") => dry = true,
            Some("--project") => {
                let p = path()?.canonicalize()?;
                if !p.is_dir() {
                    return Err(io::Error::other(
                        "project must be a Studio project directory",
                    ));
                }
                project = Some(p)
            }
            Some("-h" | "--help") => {
                println!("{HELP}");
                return Ok(ExitCode::SUCCESS);
            }
            _ => return Err(io::Error::other(HELP)),
        }
    }
    let kit = env::var_os("KIT")
        .map(PathBuf::from)
        .or_else(|| {
            env::var_os("HOME")
                .map(|h| PathBuf::from(h).join("Developer/Command-Engine-cache/studio-engine/kit"))
        })
        .ok_or_else(|| io::Error::other("set KIT or HOME"))?;
    let kit = std::path::absolute(kit)?;
    let mut rows = plan::plan(studio, &kit, &inputs, only)?;
    if project.is_some() && inputs.get(host()).is_some() {
        return Err(io::Error::other(
            "an imported host kit cannot be exported as Studio",
        ));
    }
    if dry {
        println!("{rows:#}");
        return Ok(ExitCode::SUCCESS);
    }
    let output = std::path::absolute(output)?;
    if let Some(p) = output.parent() {
        fs::create_dir_all(p)?
    }
    fs::create_dir(&output)?;
    let mut ok = inputs
        .as_object()
        .unwrap()
        .keys()
        .all(|name| rows[name]["state"] == "planned");
    ok &= build::Build {
        studio,
        kit: &kit,
        out: &output,
    }
    .execute(&mut rows);
    if let Some(project) = project {
        ok &= export(&mut rows, inputs.get(host()).is_some(), |kind| {
            dispatch(studio, &project, kind, &output)
        });
    }
    let report = format!("{rows:#}");
    writeln!(File::create_new(output.join("report.json"))?, "{report}")?;
    println!("{report}");
    ok &= has_kit(&rows);
    Ok(if ok {
        ExitCode::SUCCESS
    } else {
        ExitCode::FAILURE
    })
}

fn has_kit(rows: &Value) -> bool {
    plan::TARGETS
        .iter()
        .any(|(target, _)| rows[*target]["state"] == "built")
}

#[test]
fn templates_alone_are_not_a_kit() {
    let mut rows = json!({"page":{"state":"templates built","export":"exported"}});
    assert!(!has_kit(&rows));
    rows["ios-simulator"] = json!({"state":"built"});
    assert!(has_kit(&rows));
}

#[cfg(test)]
mod tests {
    use super::*;

    fn matrix() -> Value {
        json!({(host()):{"state":"built","sha256":"kit"},"ios-simulator":{"state":"built"},
               "windows":{"state":"built"},"linux":{"state":"missing"},"page":{"state":"templates built"}})
    }

    #[test]
    fn never_credits_a_kit_with_an_app_export() {
        let mut rows = matrix();
        let mut calls = Vec::new();
        assert!(export(&mut rows, false, |k| {
            calls.push(k.to_string());
            Ok(json!("verified"))
        }));
        assert_eq!(calls, ["app", "windows", "ios", "page"]);
        assert_ne!(rows[host()]["export"], "exported");
        assert_eq!(rows[host()]["sha256"], "kit");
        assert_eq!(rows["app"]["worker"], "verified");
        assert_eq!(rows["ios-simulator"]["export"], "exported");
        assert!(rows["linux"]["export"].is_null());
    }

    #[test]
    fn supplied_host_stops_before_dispatch() {
        let mut rows = matrix();
        assert!(!export(&mut rows, true, |_| panic!("no child")));
        assert!(rows["app"].is_null());
        assert_ne!(rows[host()]["export"], "exported");
    }

    #[test]
    fn reports_failure_separately_for_each_target() {
        let mut rows = matrix();
        assert!(!export(&mut rows, false, |_| Err(io::Error::other(
            "refused"
        ))));
        for kind in ["app", "windows", "ios-simulator", "page"] {
            assert_eq!(rows[kind]["export"], "failed");
            assert_eq!(rows[kind]["error"], "refused");
        }
    }
}
