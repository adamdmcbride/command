//! The external protocol must work identically for unrelated, operator-installed games.
#![cfg(target_os = "macos")]
use serde_json::{json, Value};
use std::{
    fs,
    io::Write,
    os::unix::fs::{symlink, PermissionsExt},
    path::Path,
    process::{Command, Stdio},
};

fn invoke(registry: &Path, args: &[&str], ok: bool) -> Value {
    let result = Command::new(env!("CARGO_BIN_EXE_command-tools"))
        .env("CES_GAMEPLAY_ADDONS", registry)
        .args(args)
        .output()
        .unwrap();
    assert_eq!(
        result.status.success(),
        ok,
        "{} {}",
        String::from_utf8_lossy(&result.stdout),
        String::from_utf8_lossy(&result.stderr)
    );
    serde_json::from_slice(&result.stdout).unwrap_or(Value::Null)
}

#[test]
fn installed_game_survives_new_processes_and_uses_the_same_mcp_contract() {
    let root = std::env::temp_dir().join(format!("ces-addon-contract-{}", std::process::id()));
    let real = root.join("space in name");
    fs::create_dir_all(&real).unwrap();
    let alias = root.join("alias");
    symlink(&real, &alias).unwrap();
    let registry = alias.join("new registry");
    let package = real.join("Example game");
    fs::create_dir(&package).unwrap();
    let config = real.join("settings.json");
    fs::write(&config, r#"{"map":"field"}"#).unwrap();
    let description =
        json!({"schema":1,"id":"example-game","name":"Example Game","actions":["play"]});
    fs::write(package.join("addon.json"), description.to_string()).unwrap();
    let runner = package.join("runner");
    fs::write(&runner, "#!/bin/sh\nread -r body || :\nprintf '{\"ok\":true,\"verb\":\"%s\",\"options\":%s,\"config\":%s}' \"$1\" \"$body\" \"$(cat \"$CES_ADDON_CONFIG\")\"\n").unwrap();
    fs::set_permissions(&runner, fs::Permissions::from_mode(0o755)).unwrap();
    let install = [
        "addon",
        "install",
        package.to_str().unwrap(),
        config.to_str().unwrap(),
    ];
    invoke(&registry, &install, true);
    let listed = invoke(&registry, &["gameplay"], true);
    assert!(listed["addons"]
        .as_array()
        .unwrap()
        .iter()
        .any(|a| a["id"] == "example-game" && a["installed"] == true));
    let args = json!({"action":"play","addon":"example-game","options":{"name":"player one"}});
    let expected =
        json!({"ok":true,"verb":"play","options":{"name":"player one"},"config":{"map":"field"}});
    assert_eq!(
        invoke(&registry, &["gameplay", &args.to_string()], true),
        expected
    );

    let mut child = Command::new(env!("CARGO_BIN_EXE_command-tools"))
        .env("CES_GAMEPLAY_ADDONS", &registry)
        .arg("mcp")
        .stdin(Stdio::piped())
        .stdout(Stdio::piped())
        .spawn()
        .unwrap();
    let rpc = json!({"jsonrpc":"2.0","id":2,"method":"tools/call","params":{"name":"gameplay","arguments":args}});
    writeln!(child.stdin.take().unwrap(), "{rpc}").unwrap();
    let result: Value = serde_json::from_slice(&child.wait_with_output().unwrap().stdout).unwrap();
    assert_eq!(result["result"]["isError"], false);
    assert_eq!(
        serde_json::from_str::<Value>(result["result"]["content"][0]["text"].as_str().unwrap())
            .unwrap(),
        expected
    );
    for bad in [
        json!({"action":null,"options":4}),
        json!({"addon":"example-game","options":{"map":"field"}}),
        json!({"action":"list","options":{}}),
        json!({"addon":"example-game","action":"install"}),
        json!({"addon":"example-game","action":"play","options":[]}),
        json!({"addon":"../example-game","action":"play"}),
    ] {
        invoke(&registry, &["gameplay", &bad.to_string()], false);
    }
    fs::write(
        package.join("addon.json"),
        r#"{"schema":1,"id":"example-game","name":"Bad","actions":["play","play"]}"#,
    )
    .unwrap();
    invoke(&registry, &install, false);
    invoke(&registry, &["gameplay", &args.to_string()], false);
    invoke(&registry, &["addon", "remove", "example-game"], true);
    invoke(&registry, &["gameplay", &args.to_string()], false);
    fs::remove_dir_all(root).unwrap();
}
