use std::{fs, process::Command};

#[test]
fn options_cannot_consume_a_dry_run() {
    let dir = std::env::temp_dir().join(format!("host-cli-{}", std::process::id()));
    fs::create_dir(&dir).unwrap();
    let run = |args: &[&str]| {
        Command::new(env!("CARGO_BIN_EXE_studio-host"))
            .env("KIT", dir.join("missing"))
            .env("PATH", &dir)
            .current_dir(&dir)
            .args(args)
            .output()
            .unwrap()
    };
    for args in [
        &["--output", "--dry-run"][..],
        &["--project", "--dry-run"],
        &["--inputs", "--dry-run"],
        &["--output", "--inputs-only"],
        &["--output", "first", "--output", "second"],
        &["--inputs-only", "--dry-run"],
    ] {
        assert!(!run(args).status.success(), "{args:?}");
        assert_eq!(fs::read_dir(&dir).unwrap().count(), 0);
    }
    let result = run(&["--project", ".", "--output", "./--dry-run", "--dry-run"]);
    assert!(result.status.success());
    let rows: serde_json::Value = serde_json::from_slice(&result.stdout).unwrap();
    assert_eq!(rows.as_object().unwrap().len(), 11);
    for row in rows.as_object().unwrap().values() {
        assert_eq!(row["physical"], "unverified");
        assert_ne!(row["state"], "planned");
    }
    fs::remove_dir(dir).unwrap();
}
