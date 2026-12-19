//! Real CLI refusal paths. No project.godot, so even the old exporter cannot start a game.
#![cfg(target_os = "macos")]
use serde_json::{json, Value};
use std::{fs, os::unix::fs::symlink, path::Path, process::Command};

#[test]
fn mac_targets_cannot_replace_the_pack_worker() {
    let root = std::env::temp_dir().canonicalize().unwrap().join(format!("mac-export-{}", std::process::id()));
    fs::create_dir(&root).unwrap();
    let host = if cfg!(target_arch = "aarch64") { "mac" } else { "mac-intel" };
    let other = if host == "mac" { "mac-intel" } else { "mac" };
    let kits = root.join("kits");
    let project = root.join("Empty");
    fs::create_dir(&project).unwrap();
    let invoke = |kind: &str, explicit: Option<&Path>| {
        let mut cmd = Command::new(env!("CARGO_BIN_EXE_command-tools"));
        cmd.current_dir(&root).env_clear().env("HOME", &root).env("PATH", "/usr/bin:/bin");
        if let Some(dir) = explicit {
            cmd.env("COMMAND_KITS", dir);
        }
        let out = cmd.arg("build").arg(json!({"kind":kind,"project":project}).to_string()).output().unwrap();
        assert_eq!(out.status.code(), Some(1), "{out:?}");
        assert!(fs::read_dir(&project).unwrap().next().is_none());
        String::from_utf8(out.stdout).unwrap()
    };
    let installed = root.join("Library/Application Support/Command Engine/kits");
    for dir in [&installed, &kits] {
        for kind in [host, other] {
            fs::create_dir_all(dir.join(kind)).unwrap();
            fs::write(dir.join(kind).join("game"), b"inert").unwrap();
        }
    }
    let missing = "native Mac kit export requires Studio graphics";
    let conflict = "remove the separate host kit and use the selected Studio app";
    let cross = "cross export needs the matching Build All launcher";
    assert_eq!(invoke(host, None).trim(), missing);
    assert!(invoke(other, None).contains(&format!("there is no {other} kit")));
    assert_eq!(invoke(host, Some(&kits)).trim(), conflict);
    assert_eq!(invoke(other, Some(&kits)).trim(), cross);
    let linked = root.join("linked");
    symlink(&kits, &linked).unwrap();
    assert_eq!(invoke(host, Some(&linked)).trim(), conflict);
    for (dir, expected) in [(None, missing), (Some(kits.as_path()), conflict)] {
        let text = invoke("all", dir);
        let line = text.lines().find_map(|line| line.strip_prefix("exports: ")).unwrap();
        let exports: Value = serde_json::from_str(line).unwrap();
        assert_eq!(exports[host], json!({"state":"failed","error":expected}));
        assert_eq!(exports[other], if dir.is_some() { json!({"state":"failed","error":cross}) } else { json!({"state":"unavailable"}) });
        assert!(text.lines().any(|row| row == format!("  {host}: {expected}")));
    }
    // One invocation must distinguish absent, present and aliased Linux
    // targets while keeping both Mac failures. No project means no packing.
    fs::create_dir(kits.join("pi")).unwrap();
    fs::write(kits.join("pi/game"), b"inert").unwrap();
    use std::os::unix::fs::PermissionsExt;
    fs::set_permissions(kits.join("pi/game"), fs::Permissions::from_mode(0o755)).unwrap();
    fs::create_dir(kits.join("linux-arm")).unwrap();
    symlink("../pi/game", kits.join("linux-arm/game")).unwrap();
    let arm = invoke("linux-arm", Some(&kits));
    let pi = invoke("pi", Some(&kits));
    assert!(arm.trim().starts_with(&format!("{}:", kits.join("linux-arm/game").display())));
    assert!(pi.contains("it has no project.godot"));
    let text = invoke("all", Some(&kits));
    let line = text.lines().find_map(|line| line.strip_prefix("exports: ")).unwrap();
    let exports: Value = serde_json::from_str(line).unwrap();
    assert_eq!(exports[host], json!({"state":"failed","error":conflict}));
    assert_eq!(exports[other], json!({"state":"failed","error":cross}));
    assert_eq!(exports["linux"], json!({"state":"unavailable"}));
    let denied = "export blocked by another target's preflight failure";
    for (target, message) in [("linux-arm", arm.trim()), ("pi", denied)] {
        assert_eq!(exports[target], json!({"state":"failed","error":message}));
        assert!(text.lines().any(|row| row == format!("  {target}: {message}")));
    }
    fs::write(project.join("project.godot"), "[application]\n").unwrap();
    let before = fs::read(project.join("project.godot")).unwrap();
    for kind in ["all", host, other, "app"] {
        let mut cmd = Command::new(env!("CARGO_BIN_EXE_command-tools"));
        cmd.current_dir(&root).env_clear().env("HOME", &root).env("PATH", "/usr/bin:/bin")
            .env("COMMAND_KITS", &kits);
        if kind == "app" {
            cmd.env("COMMAND_ENGINE", kits.join(host).join("game"));
        }
        let out = cmd.arg("build").arg(json!({"kind":kind,"project":project}).to_string()).output().unwrap();
        assert_eq!(out.status.code(), Some(1), "{out:?}");
        assert_eq!(fs::read_dir(&project).unwrap().count(), 1);
        assert_eq!(fs::read(project.join("project.godot")).unwrap(), before);
    }
    fs::remove_dir_all(root).unwrap();
}

/// Use the checkout's approved app. Never use the candidate kit as the tools binary.
#[test]
#[ignore = "requires an approved Studio bundle and explicit CES_TEST_MAC_APP=1"]
fn installed_studio_exports_portable() {
    assert_eq!(std::env::var("CES_TEST_MAC_APP").as_deref(), Ok("1"));
    assert!(std::env::var_os("COMMAND_ENGINE").is_none());
    let selector = Path::new(env!("CARGO_MANIFEST_DIR")).parent().unwrap().join("scripts/studio-runtime.py");
    let receipt = Path::new(&std::env::var_os("HOME").unwrap()).join(".local/share/command/studio48/active.json");
    let original = fs::read(&receipt).unwrap();
    let approval: Value = serde_json::from_slice(&original).unwrap();
    let name = "Command Engine Studio";
    let select = || {
        assert_eq!(fs::read(&receipt).unwrap(), original);
        let output = Command::new("/usr/bin/python3").arg("-IB").arg(&selector).output().unwrap();
        assert!(output.status.success(), "{output:?}");
        assert_eq!(fs::read(&receipt).unwrap(), original);
        let stdout = String::from_utf8(output.stdout).unwrap();
        let path = Path::new(stdout.strip_suffix('\n').unwrap());
        assert_eq!(path.to_str(), approval["executable"].as_str());
        for suffix in ["", ".portable", ".m5"] {
            assert!(approval["mac_package"]["files"][format!("MacOS/{name}{suffix}")].is_string());
        }
        path.to_owned()
    };
    let tools = select();
    let src = tools.parent().unwrap().parent().unwrap();
    let tmp = std::env::temp_dir().canonicalize().unwrap().join(format!("installed-export-{}", std::process::id()));
    fs::create_dir(&tmp).unwrap();
    let kits = tmp.join("kits");
    fs::create_dir(&kits).unwrap();
    let host = if cfg!(target_arch = "aarch64") { "mac" } else { "mac-intel" };
    let arch = if host == "mac" { "arm64" } else { "x86_64" };
    assert!(Command::new("/usr/bin/lipo").arg(&tools).args(["-verify_arch", arch]).status().unwrap().success());
    for kind in [host, "all", "app"] {
        let project = tmp.join(kind);
        for (command, args) in [("new_game", json!({"project":project,"name":"Bounded"})),
                                ("build", json!({"project":project,"kind":kind}))] {
            let status = Command::new(select()).arg(command).arg(args.to_string()).env("COMMAND_KITS", &kits).status().unwrap();
            assert!(status.success());
        }
        assert_eq!(tools, select());
        check_export(src, &project.join("build").join(if kind == host { host } else { "" }), name);
    }
    fs::remove_dir_all(tmp).unwrap();
}

fn check_export(src: &Path, folder: &Path, name: &str) {
    assert!(folder.join("Bounded.zip").is_file());
    let app = folder.join("Bounded.app");
    assert!(Command::new("/usr/bin/codesign").args(["--verify", "--strict", "--deep"]).arg(&app).status().unwrap().success());
    let dst = app.join("Contents");
    let equal = |a: &Path, b: &Path| {
        assert!(b.symlink_metadata().unwrap().is_file());
        assert!(Command::new("/usr/bin/cmp").arg("-s").arg(a).arg(b).status().unwrap().success());
    };
    for file in ["Frameworks/libvulkan.1.dylib", "Frameworks/libvulkan_kosmickrisp.dylib",
                 "Resources/command-graphics.json", "Resources/command-graphics-notices.txt",
                 "Resources/vulkan/icd.d/kosmic.json"] {
        equal(&src.join(file), &dst.join(file));
    }
    equal(&src.join(format!("Resources/{name}.profiles")), &dst.join("Resources/Bounded.profiles"));
    let program = dst.join("MacOS/Bounded");
    for role in ["portable", "m5"] {
        equal(&src.join(format!("MacOS/{name}.{role}")), &program.with_added_extension(role));
    }
    let out = Command::new(program).current_dir("/").env("COMMAND_SHOW_RUNTIME", "1")
        .args(["--command-portable", "--headless", "--quit-after", "3"]).output().unwrap();
    assert!(out.status.success() && String::from_utf8_lossy(&out.stderr).contains("Bounded.portable"));
    for stream in [out.stdout, out.stderr] {
        assert!(!String::from_utf8_lossy(&stream).contains("ERROR:"));
    }
}
