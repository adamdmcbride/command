//! Source and imported-kit planning. Keep ordering explicit, including portable first.
use crate::cpu_import::{self as cpu, Spec};
use serde_json::{json, Value};
use std::{
    env,
    fs::File,
    io::{self, Read},
    path::{Path, PathBuf},
    process::Command,
};

pub const TARGETS: &[(&str, &str)] = &[
    ("mac", "aarch64-apple-darwin"),
    (
        "windows",
        if cfg!(windows) {
            "x86_64-pc-windows-msvc"
        } else {
            "x86_64-pc-windows-gnu"
        },
    ),
    ("pi", "aarch64-unknown-linux-gnu"),
    ("ios", "aarch64-apple-ios"),
    ("ios-simulator", "aarch64-apple-ios-sim"),
    ("tvos", "aarch64-apple-tvos"),
    ("tvos-simulator", "aarch64-apple-tvos-sim"),
    ("mac-intel", "x86_64-apple-darwin"),
    ("linux", "x86_64-unknown-linux-gnu"),
    ("linux-arm", "aarch64-unknown-linux-gnu"),
];

fn tool(name: &str) -> Option<PathBuf> {
    let path = env::var_os("PATH")?;
    env::split_paths(&path).map(|p| p.join(name)).find(|p| {
        #[cfg(unix)]
        {
            use std::os::unix::fs::PermissionsExt;
            p.metadata()
                .is_ok_and(|m| m.is_file() && m.permissions().mode() & 0o111 != 0)
        }
        #[cfg(not(unix))]
        {
            p.is_file() || p.with_extension("exe").is_file()
        }
    })
}
fn has_std(triple: &str) -> bool {
    let Ok(out) = Command::new("rustc")
        .args(["--print", "target-libdir", "--target", triple])
        .output()
    else {
        return false;
    };
    out.status.success()
        && std::fs::read_dir(String::from_utf8_lossy(&out.stdout).trim()).is_ok_and(|mut items| {
            items.any(|item| {
                item.is_ok_and(|f| {
                    let file = f.file_name();
                    let name = file.to_string_lossy();
                    name.starts_with("libstd-") && name.ends_with(".rlib")
                })
            })
        })
}

pub fn linker(target: &str, triple: &str) -> io::Result<Option<PathBuf>> {
    let name = if target == "windows" && !cfg!(windows) {
        "x86_64-w64-mingw32-clang".to_string()
    } else if matches!(target, "pi" | "linux" | "linux-arm")
        && !(cfg!(target_os = "linux") && triple.split('-').next() == Some(env::consts::ARCH))
    {
        env::var(format!(
            "CES_{}_LINKER",
            target.replace('-', "_").to_uppercase()
        ))
        .unwrap_or_else(|_| format!("{}-gcc", triple.replace("-unknown", "")))
    } else {
        return Ok(None);
    };
    tool(&name)
        .map(Some)
        .ok_or_else(|| io::Error::other("missing baseline linker"))
}

pub fn kit(root: &Path, target: &str, profile: &str) -> PathBuf {
    let suffix = match (target, profile) {
        ("mac", _) => String::new(),
        ("mac-intel", _) => "-intel".into(),
        ("pi", "portable") => "-portable-pi".into(),
        _ => format!("-{target}"),
    };
    let mut path = root.as_os_str().to_owned();
    path.push(suffix);
    PathBuf::from(path).join(if target.starts_with("mac") {
        "engine.o"
    } else {
        "engine.a"
    })
}

pub fn roles(target: &str) -> &'static [&'static str] {
    match cpu::profiles(target) {
        [] => &["portable"],
        other => other,
    }
}

fn source(studio: &Path, kit: &Path, target: &str, profile: &str) -> io::Result<Value> {
    if target.starts_with("linux") || cfg!(windows) {
        return Err(io::Error::other("needs prebuilt input"));
    }
    if target != "windows" && target != "pi" && !cfg!(target_os = "macos") {
        return Err(io::Error::other("needs Mac"));
    }
    let parent = studio.parent().unwrap();
    for file in [
        kit,
        &parent.join("dispatcher/src/dispatcher.cpp"),
        &parent.join("sim/core/include"),
    ] {
        if !file.exists() {
            return Err(io::Error::other(format!("missing {}", file.display())));
        }
    }
    for name in [
        "cmake",
        "cargo",
        if target == "windows" {
            "x86_64-w64-mingw32-clang++"
        } else {
            "bash"
        },
    ] {
        if tool(name).is_none() {
            return Err(io::Error::other(format!("missing {name}")));
        }
    }
    if target.starts_with("mac") {
        let mut header = [0_u8; 8];
        File::open(kit)?.read_exact(&mut header)?;
        let cpu = if target == "mac" {
            0x100000c_u32
        } else {
            0x1000007
        };
        if header[..4] != [0xcf, 0xfa, 0xed, 0xfe] || header[4..] != cpu.to_le_bytes() {
            return Err(io::Error::other("kit architecture mismatch"));
        }
    }
    Ok(json!({"source":"build","flags":cpu::flags(target,profile).unwrap_or(("",""))}))
}

fn imported(target: &str, input: &Value) -> io::Result<Value> {
    let mut specs = Vec::new();
    for profile in roles(target) {
        let Some(row) = input.get(profile) else {
            continue;
        };
        specs.push(Spec {
            profile,
            path: Path::new(row["path"].as_str().unwrap_or("")),
            abi: row["abi"].as_str().unwrap_or(""),
            sha256: row["sha256"].as_str().unwrap_or(""),
        });
    }
    let paths = cpu::roster(target, &specs)?;
    let mut variants = json!({});
    for (spec, path) in specs.iter().zip(paths) {
        variants[spec.profile] = json!({"source":path,"sha256":spec.sha256,"abi":spec.abi});
    }
    Ok(variants)
}

pub fn plan(studio: &Path, root: &Path, inputs: &Value, only: bool) -> io::Result<Value> {
    for (target, roster) in inputs
        .as_object()
        .ok_or_else(|| io::Error::other("expected desktop inputs"))?
    {
        let names = cpu::profiles(target);
        if names.is_empty()
            || !roster.as_object().is_some_and(|obj| {
                obj.iter()
                    .all(|(k, v)| names.contains(&k.as_str()) && v.is_object())
            })
        {
            return Err(io::Error::other(format!(
                "unknown desktop target or profile: {target}"
            )));
        }
    }
    if only && inputs.as_object().unwrap().is_empty() {
        return Err(io::Error::other("--inputs-only needs --inputs"));
    }
    let mut rows = json!({});
    for &(target, triple) in TARGETS {
        let supplied = inputs.get(target);
        if only && supplied.is_none() {
            continue;
        }
        let mut variants = json!({});
        if let Some(input) = supplied {
            variants = imported(target, input)?;
        } else {
            for &role in roles(target) {
                variants[role] = source(studio, &kit(root, target, role), target, role)
                    .unwrap_or_else(|e| json!({"unavailable":e.to_string()}));
            }
        }
        let state = if !has_std(triple) {
            format!("missing Rust std {triple}")
        } else if let Err(e) = linker(target, triple) {
            e.to_string()
        } else {
            variants["portable"]["unavailable"]
                .as_str()
                .unwrap_or("planned")
                .to_owned()
        };
        rows[target] =
            json!({"triple":triple,"state":state,"physical":"unverified","variants":variants});
    }
    if !only {
        rows["page"] = json!({"state":if tool("bun").is_some() && has_std("wasm32-unknown-unknown") {"planned"} else {"missing bun or wasm32 std"},"physical":"unverified"});
    }
    Ok(rows)
}
