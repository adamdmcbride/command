//! Host-installed gameplay adapters. Game projects cannot register an executable.
use super::own;
use serde_json::{json, Value};
use std::collections::{BTreeMap, BTreeSet};
use std::fs;
use std::io::{self, Write};
use std::path::{Path, PathBuf};
use std::process::{Command, Stdio};

fn identifier(value: &str) -> bool {
    !value.is_empty()
        && value.len() <= 64
        && value.as_bytes()[0].is_ascii_lowercase()
        && value
            .bytes()
            .all(|b| b.is_ascii_lowercase() || b.is_ascii_digit() || b == b'-')
}

fn registry() -> Result<PathBuf, String> {
    let root = selected_registry()?;
    let existing = root
        .ancestors()
        .find(|p| p.exists())
        .ok_or("no existing registry parent")?;
    let resolved = existing.canonicalize().map_err(|e| e.to_string())?;
    Ok(resolved.join(root.strip_prefix(existing).map_err(|e| e.to_string())?))
}

fn selected_registry() -> Result<PathBuf, String> {
    if let Some(root) = std::env::var_os("CES_GAMEPLAY_ADDONS") {
        let root = PathBuf::from(root);
        if !root.is_absolute() {
            return Err("CES_GAMEPLAY_ADDONS needs an absolute directory".into());
        }
        return Ok(root);
    }
    Ok(own::support().join("Command Engine/gameplay-addons"))
}

fn bundled() -> Option<PathBuf> {
    let exe = std::env::current_exe().ok()?;
    let parent = exe.parent()?;
    [parent.join("addons"), parent.join("../Resources/addons")]
        .into_iter()
        .find(|p| p.is_dir())
        .and_then(|p| p.canonicalize().ok())
}

fn read_json(path: &Path) -> Result<Value, String> {
    let text = own::read(path).map_err(|e| format!("{}: {e}", path.display()))?;
    serde_json::from_slice(&text).map_err(|e| format!("{}: {e}", path.display()))
}

fn manifest(package: &Path) -> Result<Value, String> {
    let data = read_json(&package.join("addon.json"))?;
    let id = data["id"].as_str().unwrap_or("");
    let name = data["name"].as_str().unwrap_or("").trim();
    let actions = data["actions"]
        .as_array()
        .ok_or("add-on manifest needs actions")?;
    let mut distinct = BTreeSet::new();
    if data["schema"].as_u64() != Some(1)
        || !identifier(id)
        || name.is_empty()
        || actions.is_empty()
        || actions
            .iter()
            .filter_map(Value::as_str)
            .any(|a| a == "list" || !identifier(a) || !distinct.insert(a))
        || distinct.len() != actions.len()
    {
        return Err(format!(
            "invalid gameplay add-on manifest in {}",
            package.display()
        ));
    }
    if let Some(parameters) = data.get("parameters") {
        let form = parameters
            .as_object()
            .ok_or("parameters must map actions to arrays of input fields")?;
        for (action, fields) in form {
            if !distinct.contains(action.as_str()) {
                return Err(format!("unknown action {action} in parameters"));
            }
            let mut keys = BTreeSet::new();
            for field in fields
                .as_array()
                .ok_or("each action needs an array of fields")?
            {
                let key = field["key"].as_str().unwrap_or("");
                if key.is_empty()
                    || !keys.insert(key)
                    || field["label"].as_str().is_none_or(|s| s.trim().is_empty())
                    || !matches!(field["type"].as_str(), Some("string" | "integer" | "file"))
                {
                    return Err(format!("invalid or duplicate input field in {action}"));
                }
            }
        }
    }
    let runner = package.join("runner");
    let file = fs::symlink_metadata(&runner).map_err(|e| format!("{}: {e}", runner.display()))?;
    if !own::runnable(&file) {
        return Err(format!("{} must be an executable file", runner.display()));
    }
    Ok(data)
}

fn registration(root: &Path, id: &str) -> Result<(PathBuf, PathBuf, Value), String> {
    if !identifier(id) {
        return Err("invalid gameplay add-on id".into());
    }
    let entry = root.join(format!("{id}.json"));
    if !entry.exists() {
        return Err(format!(
            "register {id} with ces addon install PACKAGE CONFIG.json"
        ));
    }
    let record = read_json(&entry)?;
    let path = |k: &str| {
        record[k]
            .as_str()
            .map(PathBuf::from)
            .filter(|s| s.is_absolute())
            .ok_or_else(|| format!("invalid {k} in {}", entry.display()))
    };
    let package = path("package")?;
    let data = manifest(&package)?;
    if data["id"] != id {
        return Err(format!("registered {id} no longer matches its manifest"));
    }
    Ok((package, path("config")?, data))
}

// The desktop window uses a single JSON line in each direction. In particular,
// filenames and form values never become part of a shell command.
fn window_request() -> Result<Value, String> {
    let mut line = String::new();
    io::stdin().read_line(&mut line).map_err(|e| e.to_string())?;
    let request: Value = serde_json::from_str(&line).map_err(|e| e.to_string())?;
    let fields = request.as_object().ok_or("expected a window request")?;
    if fields.len() == 1 {
        if let Some(args) = fields.get("gameplay") {
            return call(args).map(|(reply, _, _)| reply);
        }
        if let Some(values) = fields.get("install").and_then(Value::as_array) {
            if let [source, config] = values.as_slice() {
                return manage(&[
                    "install".into(),
                    source.as_str().ok_or("choose a package")?.to_owned(),
                    config.as_str().ok_or("choose a configuration")?.to_owned(),
                ]);
            }
        }
    }
    Err("choose a gameplay action or an add-on to install".into())
}

// Only an explicit local CLI or desktop action may register a package.
pub(super) fn manage(args: &[String]) -> Result<Value, String> {
    if matches!(args, [verb] if verb == "window-request") {
        return Ok(window_request().unwrap_or_else(|error| json!({"ok":false,"error":error})));
    }
    let root = registry()?;
    match args {
        [verb] if verb == "window" => {
            let ui = root.join("studio-window");
            for (name, contents) in [
                (
                    "project.godot",
                    include_str!("../../gameplay-ui/project.godot"),
                ),
                ("main.tscn", include_str!("../../gameplay-ui/main.tscn")),
                ("main.gd", include_str!("../../gameplay-ui/main.gd")),
                // The linked runtime has no editor to generate this for a loose project.
                (".godot/global_script_class_cache.cfg", "list=[]\n"),
            ] {
                own::write(&ui.join(name), contents)?;
            }
            let exe = std::env::current_exe().map_err(|e| e.to_string())?;
            let process = Command::new(exe)
                .arg("--path")
                .arg(ui)
                .stdin(Stdio::null())
                .stdout(Stdio::null())
                .stderr(Stdio::null())
                .spawn()
                .map_err(|e| e.to_string())?;
            Ok(json!({"pid": process.id()}))
        }
        [verb, source, config] if verb == "install" => {
            let source = if identifier(source) {
                bundled()
                    .map(|dir| dir.join(source))
                    .ok_or("use the full path to the add-on package")?
            } else {
                PathBuf::from(source)
            };
            let package = source
                .canonicalize()
                .map_err(|e| format!("{}: {e}", source.display()))?;
            let data = manifest(&package)?;
            let config = Path::new(config)
                .canonicalize()
                .map_err(|e| format!("{config}: {e}"))?;
            if !read_json(&config)?.is_object() {
                return Err("configuration must be a JSON object".into());
            }
            let id = data["id"].as_str().unwrap();
            own::write(
                &root.join(format!("{id}.json")),
                json!({"package":package,"config":config}).to_string(),
            )?;
            Ok(json!({"installed":id,"actions":data["actions"]}))
        }
        [verb, id] if verb == "remove" && identifier(id) => {
            own::remove(&root.join(format!("{id}.json")))?;
            Ok(json!({"removed":id}))
        }
        _ => Err(
            "usage: ces addon window | ces addon install PACKAGE CONFIG.json | ces addon remove ID"
                .into(),
        ),
    }
}

fn names(dir: &Path) -> Result<Vec<fs::DirEntry>, String> {
    match fs::read_dir(dir) {
        Ok(entries) => entries
            .collect::<io::Result<_>>()
            .map_err(|e| e.to_string()),
        Err(e) if e.kind() == io::ErrorKind::NotFound => Ok(Vec::new()),
        Err(e) => Err(format!("{}: {e}", dir.display())),
    }
}

fn discover(root: &Path) -> Result<Value, String> {
    let mut all = BTreeMap::new();
    if let Some(dir) = bundled() {
        for entry in names(&dir)? {
            if !entry.path().join("addon.json").is_file() {
                continue;
            }
            let mut data = manifest(&entry.path())?;
            data["installed"] = json!(false);
            all.insert(data["id"].as_str().unwrap().to_owned(), data);
        }
    }
    for entry in names(root)? {
        let path = entry.path();
        if path.extension().and_then(|s| s.to_str()) != Some("json") {
            continue;
        }
        let Some(id) = path
            .file_stem()
            .and_then(|s| s.to_str())
            .filter(|id| identifier(id))
        else {
            continue;
        };
        let mut data = registration(root, id)
            .map(|r| r.2)
            .unwrap_or_else(|e| json!({"id":id,"error":e}));
        data["installed"] = json!(true);
        all.insert(id.to_owned(), data);
    }
    Ok(json!({"addons":all.into_values().collect::<Vec<_>>() }))
}

pub(super) fn call(args: &Value) -> Result<(Value, Option<PathBuf>, bool), String> {
    let root = registry()?;
    let fields = args.as_object().ok_or("gameplay expects a JSON object")?;
    let action = match fields.get("action") {
        None if fields.is_empty() => "list",
        Some(value) => value.as_str().ok_or("action must be a string")?,
        None => return Err("provide an action for this add-on".into()),
    };
    if fields
        .keys()
        .any(|key| !matches!(key.as_str(), "action" | "addon" | "options"))
    {
        return Err("gameplay accepts only action, addon and options".into());
    }
    if action == "list" {
        if fields.contains_key("addon") || fields.contains_key("options") {
            return Err("list takes no add-on or options".into());
        }
        return Ok((discover(&root)?, None, false));
    }
    let id = args["addon"]
        .as_str()
        .ok_or("choose an installed gameplay add-on")?;
    let (package, config, data) = registration(&root, id)?;
    if !data["actions"]
        .as_array()
        .unwrap()
        .iter()
        .any(|a| a == action)
    {
        return Err(format!(
            "{id} does not provide {action}; available: {}",
            data["actions"]
        ));
    }
    let options = args.get("options").cloned().unwrap_or_else(|| json!({}));
    if !options.is_object() {
        return Err("options must be an object".into());
    }
    if id == "bar-recoil" && action == "play" {
        return Err("BAR Play requires verified Studio player selection".into());
    }
    let mut child = Command::new(package.join("runner"))
        .arg(action)
        .current_dir(&package)
        .env("CES_ADDON_CONFIG", config)
        .stdin(Stdio::piped())
        .stdout(Stdio::piped())
        .stderr(Stdio::piped())
        .spawn()
        .map_err(|e| format!("could not start {id}: {e}"))?;
    // Close stdin even if the adapter exits early; reap the child and report its own diagnostic.
    let written = child
        .stdin
        .take()
        .unwrap()
        .write_all(options.to_string().as_bytes());
    let output = child.wait_with_output().map_err(|e| format!("{id}: {e}"))?;
    let mut reply: Value = serde_json::from_slice(&output.stdout).map_err(|_| {
        format!(
            "{id} returned no valid JSON ({}): {}",
            output.status,
            String::from_utf8_lossy(&output.stderr).trim()
        )
    })?;
    let ok = reply["ok"]
        .as_bool()
        .ok_or("adapter reply needs a boolean ok field")?;
    if output.status.success() && ok {
        written.map_err(|e| format!("{id}: {e}"))?;
    }
    if ok && !output.status.success() {
        reply["ok"] = json!(false);
        reply["error"] = json!(format!("{id} exited with {}", output.status));
    }
    Ok((reply, None, !ok || !output.status.success()))
}

#[cfg(test)]
mod bar_play_tests {
    use super::*;
    #[cfg(unix)]
    use std::os::unix::fs::PermissionsExt;

    #[test]
    fn registered_legacy_play_stops_before_dispatch_but_replay_runs() {
        // Use a separate test process so parallel tests keep their own registry.
        let request = json!({"addon":"bar-recoil","action":"play"});
        if std::env::var_os("CES_TEST_BAR_CHILD").is_some() {
            let root = std::env::current_dir().unwrap();
            assert_eq!(registry().unwrap(), root.join("registry"));
            let marker = root.join("package/called");
            let error = "BAR Play requires verified Studio player selection";
            let play = call(&request);
            assert!(!marker.exists(), "host invoked the legacy Play runner");
            assert_eq!(play.unwrap_err(), error);
            let window = manage(&["window-request".into()]).unwrap();
            assert_eq!(window, json!({"ok":false,"error":error}));
            assert!(!marker.exists(), "window invoked the legacy Play runner");
            let replay = json!({"addon":"bar-recoil","action":"replay"});
            let (reply, _, failed) = call(&replay).unwrap();
            assert!(!failed);
            assert_eq!(reply, json!({"ok":true,"action":"replay"}));
            assert_eq!(own::read_text(&marker).unwrap(), "replay");
            return;
        }

        let bench = own::Bench::new().unwrap();
        let package = bench.path("package");
        let config = bench.path("config.json");
        let registry = bench.path("registry");
        let entry = registry.join("bar-recoil.json");
        let metadata = json!({"package":package,"config":config}).to_string();
        own::write(&entry, &metadata).unwrap();
        own::write(&config, "{}").unwrap();
        own::write(&package.join("addon.json"), include_str!("../../addons/bar-recoil/addon.json")).unwrap();
        let runner = package.join("runner");
        own::write(&runner, r#"#!/bin/sh
read -r body || :
printf %s "$1" > called
printf '{"ok":true,"action":"%s"}' "$1"
"#).unwrap();
        fs::set_permissions(&runner, fs::Permissions::from_mode(0o700)).unwrap();

        let module = module_path!().split_once("::").unwrap().1;
        let name = format!("{module}::registered_legacy_play_stops_before_dispatch_but_replay_runs");
        let mut child = Command::new(std::env::current_exe().unwrap())
            .args(["--exact", &name, "--nocapture"])
            .current_dir(bench.path(""))
            .env("CES_GAMEPLAY_ADDONS", &registry)
            .env("CES_TEST_BAR_CHILD", "1")
            .stdin(Stdio::piped())
            .spawn().unwrap();
        writeln!(child.stdin.take().unwrap(), "{}", json!({"gameplay":request})).unwrap();
        assert!(child.wait().unwrap().success());
        assert_eq!(own::read_text(&package.join("called")).unwrap(), "replay");
        assert_eq!(own::read_text(&entry).unwrap(), metadata);
        assert_eq!(own::read_text(&config).unwrap(), "{}");
    }
}
