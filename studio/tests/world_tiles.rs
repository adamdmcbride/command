//! Exercise the actual exporter runtime, including camera changes and a live terrain replacement.
use serde_json::{json, Value};
use std::{env, fs, path::PathBuf, process::Command};

struct Session {
    studio: PathBuf,
    project: PathBuf,
}

impl Session {
    fn run(&self, tool: &str, mut args: Value) -> String {
        args["project"] = json!(self.project);
        let result = Command::new(&self.studio)
            .env("WORLD", self.project.join("worlds/live"))
            .arg(tool)
            .arg(args.to_string())
            .output()
            .unwrap();
        let report = String::from_utf8(result.stdout).unwrap();
        println!("{report}");
        assert!(result.status.success() && !report.contains("ERROR:"), "{tool}: {}", String::from_utf8_lossy(&result.stderr));
        report
    }
}

impl Drop for Session {
    fn drop(&mut self) {
        let _ = Command::new(&self.studio).arg("stop").arg(json!({"project":self.project}).to_string()).output();
        if !std::thread::panicking() {
            fs::remove_dir_all(&self.project).unwrap();
        }
    }
}

#[test]
#[ignore = "needs a signed Studio with Cesium and a GPU turn"]
fn live_map_uses_one_surface() {
    let studio = PathBuf::from(env::var_os("COMMAND_TEST_STUDIO").expect("set COMMAND_TEST_STUDIO to the Studio launcher"));
    let project = env::temp_dir().canonicalize().unwrap().join(format!("world-tiles-{}", std::process::id()));
    fs::create_dir(&project).unwrap();
    let session = Session { studio, project };
    for name in ["main.gd", "main.tscn", "project.godot"] {
        fs::copy(PathBuf::from("examples/worlds").join(name), session.project.join(name)).unwrap();
    }
    let make = |words| session.run("make", json!({"what":"world","name":"live","words":words,"seed":7,"models":0}));
    let inspect = |camera: &str, sentence: &str| {
        let report = session.run("play", json!({"steps":[
            {"wait":25}, {"eval":camera}, {"wait":30},
            {"expect":"map.get_ground().get_cost().backend == 'tiles3d'"},
            {"expect":"map.get_ground().get_cost().tiles.shown > 1"},
            {"expect":"map.get_ground().get_cost().patches == 0"},
            {"expect":"map.get_ground().get_cost().triangles > 0"},
            {"expect":format!("map.get_about().sentence == '{sentence}'")},
            {"expect":"abs(2 * map.height(Vector2(0.25,0.25)) - map.height(Vector2(0,0)) - map.height(Vector2(0.5,0.5))) < 0.0001"}
        ]}));
        let results: Vec<Value> = report.lines().filter_map(|s| serde_json::from_str::<Value>(s).ok()).filter(|v| v.get("expect").is_some()).collect();
        assert_eq!(results.len(), 6);
        assert!(results.iter().all(|row| row["ok"] == true));
        report
    };
    let coast = "An island settlement with a harbour, trees and a beach";
    let snow = "A snow-covered mountain village by a frozen river";
    make(coast);
    inspect("look(1)", coast);
    let heights = session.project.join("worlds/live/heights.f32");
    let first = fs::read(&heights).unwrap();
    make(snow);
    assert!(first != fs::read(heights).unwrap());
    assert!(inspect("look(0)", snow).contains("went on from frame"));
    inspect("camera.set_orthogonal(340,0.1,4000)", snow);
}

#[test]
#[ignore = "needs signed Cesium Studio, llama.cpp, weights-only COMMAND_MAKERS and a GPU turn"]
fn native_landmarks_survive_regeneration_without_kits() {
    let studio = PathBuf::from(env::var_os("COMMAND_TEST_STUDIO").expect("set COMMAND_TEST_STUDIO"));
    let project = env::temp_dir().canonicalize().unwrap().join(format!("world-landmarks-{}", std::process::id()));
    fs::create_dir(&project).unwrap();
    let session = Session { studio, project };
    for name in ["main.gd", "main.tscn", "project.godot"] {
        fs::copy(PathBuf::from("examples/worlds").join(name), session.project.join(name)).unwrap();
    }
    let home = PathBuf::from(env::var_os("COMMAND_MAKERS").expect("set COMMAND_MAKERS to a weights-only installation"));
    assert!(!home.join("kits").exists());
    let args = json!({"what":"world","name":"live","seed":u64::MAX,"models":5,
        "words":"A coastal lighthouse, pagoda, hall, observatory and watchtower"});
    let folder = session.project.join("worlds/live");
    let snapshot = || {
        let bytes = fs::read(folder.join("world.json")).unwrap();
        let world: Value = serde_json::from_slice(&bytes).unwrap();
        assert_eq!(world["stage"], "ready");
        assert_eq!(world["models"].as_object().unwrap().len(), 5);
        let mut files = vec![bytes];
        for (i,kind) in ["lighthouse","pagoda","hall","observatory","watchtower"].iter().enumerate() {
            let model = &world["models"][format!("world_village_{kind}_ai_{i}")];
            assert_eq!(model["kind"], *kind);
            let glb = fs::read(folder.join(model["file"].as_str().unwrap())).unwrap();
            assert!(glb.starts_with(b"glTF"));
            files.push(glb);
        }
        files
    };
    session.run("make", args.clone());
    let first = snapshot();
    let inspect = || {
        let report = session.run("play", json!({"steps":[{"wait":80},
            {"expect":"map.get_ground().get_cost().backend == 'tiles3d'"},
            {"expect":"map.things().size() == 5"},
            {"expect":"map.things()[4] == 'world_village_lighthouse_ai_0'"},
            {"expect":"map.places('world_village_lighthouse_ai_0').size() == 1"}]}));
        let checks: Vec<Value> = report.lines().filter_map(|s| serde_json::from_str::<Value>(s).ok()).filter(|v| v.get("expect").is_some()).collect();
        assert_eq!(checks.len(), 4);
        assert!(checks.iter().all(|v| v["ok"] == true));
        report
    };
    inspect();
    session.run("make", args);
    assert!(first == snapshot(), "world changed across identical requests");
    assert!(inspect().contains("went on from frame"));

    session.run("make", json!({"what":"world","name":"district","seed":7,"models":4,
        "words":"A Japanese seaside island town with a torii gate, a market with hanging lanterns, a shrine and a stone well."}));
    let world: Value = serde_json::from_slice(&fs::read(session.project.join("worlds/district/world.json")).unwrap()).unwrap();
    for (i, kind) in ["torii", "market", "shrine", "well"].iter().enumerate() {
        let model = &world["models"][format!("world_village_{kind}_ai_{i}")];
        assert_eq!(model["kind"], *kind);
        assert_eq!(model["design"]["model"], "Qwen3-0.6B-Q8_0");
    }
    for kind in ["glb", "gltf", "tiles"] {
        session.run("build", json!({"kind":kind,"world":"district"}));
    }
    let build = session.project.join("build");
    let gltf: Value = serde_json::from_slice(&fs::read(build.join("gltf/district.gltf")).unwrap()).unwrap();
    assert_eq!(gltf["nodes"].as_array().unwrap().len(), world["places"].as_array().unwrap().len() + 2);
    let tiles = build.join("tiles/district");
    let root: Value = serde_json::from_slice(&fs::read(tiles.join("tileset.json")).unwrap()).unwrap();
    let content = tiles.join(root["root"]["content"]["uri"].as_str().unwrap());
    assert_eq!(fs::read(content).unwrap(), fs::read(build.join("glb/district.glb")).unwrap());
}
