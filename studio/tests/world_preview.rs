//! Run during an exclusive graphics turn with the signed Mac Vulkan app.
//! A forced stop leaves Godot's .trial marker on a short cache hit. The next
//! launch then rejects the cache as if the game had crashed at startup.
#![cfg(target_os = "macos")]

use serde_json::json;
use std::{env, fs, process::Command, time::Instant};

#[test]
#[ignore = "requires COMMAND_TEST_STUDIO with app-local Vulkan and an exclusive GPU turn"]
fn short_previews_keep_valid_pipelines() {
    let studio = env::var_os("COMMAND_TEST_STUDIO").unwrap();
    let root = env::temp_dir()
        .canonicalize()
        .unwrap()
        .join(format!("studio-preview-{}", std::process::id()));
    fs::create_dir(&root).unwrap();
    let project = root.join("highwater");
    fs::create_dir(&project).unwrap();
    fs::write(project.join("main.tscn"), include_bytes!("../examples/highwater/main.tscn")).unwrap();
    fs::write(project.join("project.godot"), include_bytes!("../examples/highwater/project.godot")).unwrap();
    let cache = project.join(
        ".command/home/Library/Application Support/Godot/app_userdata/Highwater/vulkan",
    );
    let call = |tool: &str, args: serde_json::Value| {
        Command::new(&studio)
            .args([tool, &args.to_string()])
            .output()
            .unwrap()
    };
    for pass in 1..=3 {
        let start = Instant::now();
        let play = call(
            "play",
            json!({"project": project, "look": false, "steps": [{"wait": 60}]}),
        );
        let elapsed = start.elapsed();
        let stop = call("stop", json!({"project": project}));
        let out = String::from_utf8_lossy(&play.stdout);
        assert!(play.status.success() && !out.contains("ERROR:"), "{play:?}");
        assert!(stop.status.success() && String::from_utf8_lossy(&stop.stdout).contains("stopped"), "{stop:?}");
        assert!(!out.contains("cache is thrown away"), "{out}");
        assert!(!out.lines().any(|l| l.contains("sandbox_extension_issue_file failed")
            && (l.contains("com.apple.metalfe") || l.contains("com.apple.gpuarchiver"))), "{out}");
        let mut bytes = 0;
        for file in fs::read_dir(&cache).unwrap() {
            let entry = file.unwrap();
            let path = entry.path();
            assert!(!path.to_string_lossy().ends_with(".cache.trial"), "{path:?}");
            if path.extension().is_some_and(|ext| ext == "cache") {
                bytes += entry.metadata().unwrap().len();
            }
        }
        assert!(bytes > 0, "preview {pass} produced no Vulkan cache");
        println!("preview={pass} play_ms={} cache_bytes={bytes}", elapsed.as_millis());
    }
    fs::remove_dir_all(root).unwrap();
}
