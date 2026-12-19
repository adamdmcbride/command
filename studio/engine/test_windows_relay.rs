// Run on the Unix build host. PATH is empty of tools, including git, ssh and scp.
#![cfg(unix)]
use std::fs;
use std::os::unix::fs::MetadataExt;
use std::path::PathBuf;
use std::process::Command;

struct Fixture(PathBuf);

impl Fixture {
    fn new() -> Self {
        let root = std::env::temp_dir().join(format!("windows-relay-{}", std::process::id()));
        fs::create_dir(&root).unwrap();
        fs::create_dir_all(root.join("modules/gdscript")).unwrap();
        fs::create_dir(root.join("command_module")).unwrap();
        fs::write(root.join("SConstruct"), "").unwrap();
        fs::write(root.join("command_module/marker"), "keep").unwrap();
        Self(root)
    }

    fn marker(&self) -> (u64, i64, i64, String) {
        let path = self.0.join("command_module/marker");
        let m = fs::metadata(&path).unwrap();
        (
            m.ino(),
            m.mtime(),
            m.mtime_nsec(),
            fs::read_to_string(path).unwrap(),
        )
    }
}

impl Drop for Fixture {
    fn drop(&mut self) {
        fs::remove_dir_all(&self.0).unwrap();
    }
}

#[test]
fn dispatch_before_any_external_command() {
    let fixture = Fixture::new();
    let marker = fixture.marker();
    let dir = fs::canonicalize(std::path::Path::new(file!()).parent().unwrap().join(".")).unwrap();
    let cmd = |pc: &str, send: &str| {
        let mut c = Command::new("/bin/bash");
        c.current_dir(&fixture.0)
            .env_clear()
            .env("PATH", fixture.0.join("no-tools"))
            .env("COMMAND_PC", pc)
            .env("COMMAND_PC_FOLDER", "unused")
            .env("SEND_ONLY", send);
        c
    };
    for (script, targets, pc, send) in [
        ("kit.sh", "windows", "relay", ""),
        ("kit.sh", "windows -j5", "relay", "1"),
        ("kit.sh", "all", "relay", ""),
        ("kit.sh", "mac windows pi", "relay", ""),
        ("kit.sh", "windows windows", "relay", ""),
        ("kit.sh", "windows", "", "1"),
        ("pc.sh", "", "relay", ""),
        ("pc.sh", "-j5", "relay", "1"),
        ("pc.sh", "", "", ""),
    ] {
        let out = cmd(pc, send)
            .arg(dir.join(script))
            .args(targets.split_whitespace())
            .output()
            .unwrap();
        let error = String::from_utf8(out.stderr).unwrap();
        assert_eq!(out.status.code(), Some(78), "{script} {targets}: {error}");
        assert!(
            out.stdout.is_empty()
                && error.starts_with("Windows PC relay unavailable.")
                && error.lines().count() == 1
        );
        assert_eq!(fixture.marker(), marker);
        assert!(!fixture.0.join("bin").exists());
    }
    let script = fs::read_to_string(dir.join("kit.sh")).unwrap();
    let (parse, _) = script.split_once("HERE=").unwrap();
    let probe = format!("{parse}\nprintf '%s' \"$WANTED\"");
    for (targets, pc, expected) in [
        ("windows -j5", "", " windows"),
        ("mac windows pi", "", " mac windows pi"),
        (
            "all",
            "",
            "mac ios ios-simulator tvos tvos-simulator windows pi",
        ),
        ("pi", "relay", " pi"),
        ("", "relay", " mac"),
        ("ios", "relay", " ios"),
    ] {
        let out = cmd(pc, "")
            .arg("-c")
            .arg(&probe)
            .arg("kit.sh")
            .args(targets.split_whitespace())
            .output()
            .unwrap();
        assert!(out.status.success() && out.stderr.is_empty());
        assert_eq!(out.stdout, expected.as_bytes());
    }
}
