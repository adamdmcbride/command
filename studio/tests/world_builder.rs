//! End-to-end authoring through the signed player and its normal sandbox.
use serde_json::{json, Value};
use std::{env, fs, path::PathBuf, process::Command};

#[test]
#[ignore = "set COMMAND_TEST_STUDIO to a freshly linked Studio"]
fn edit_save_reopen_export() {
    let studio = PathBuf::from(env::var_os("COMMAND_TEST_STUDIO").unwrap());
    let project = env::temp_dir()
        .canonicalize()
        .unwrap()
        .join(format!("world-builder-{}", std::process::id()));
    fs::create_dir(&project).unwrap();
    let run = |tool: &str, mut args: Value| {
        args["project"] = json!(project);
        let out = Command::new(&studio)
            .env("COMMAND_MAKERS", project.join("no-kits"))
            .args([tool, &args.to_string()])
            .output()
            .unwrap();
        let log = String::from_utf8_lossy(&out.stdout).to_string();
        assert!(
            out.status.success() && !log.contains("ERROR:"),
            "{tool}: {log} {}",
            String::from_utf8_lossy(&out.stderr)
        );
        log
    };
    run("new_game", json!({"kind":"world"}));
    let make = |name, detail| {
        run(
            "make",
            json!({"name":name,"what":"world","detail":detail,
        "words":"Japanese seaside island town","seed":7}),
        )
    };
    make("main", "settlement");
    make("other", "terrain");
    let world = project.join("worlds/main");
    let manifest =
        || serde_json::from_slice::<Value>(&fs::read(world.join("world.json")).unwrap()).unwrap();
    let before = manifest();
    let heights = fs::read(world.join("heights.f32")).unwrap();
    let centre = (257 * 257 / 2) * 4;
    let initial = f32::from_le_bytes(heights[centre..centre + 4].try_into().unwrap());
    let stamp = fs::read(world.join("world.rev")).unwrap();
    let copies = before["places"].as_array().unwrap().len();
    assert!(copies > 0);
    let play = |steps: Value| {
        let count = steps
            .as_array()
            .unwrap()
            .iter()
            .filter(|s| s.get("expect").is_some())
            .count();
        let result = run("play", json!({"headless":true,"steps":steps}));
        assert_eq!(result.matches("\"ok\":true").count(), count, "{result}");
    };
    play(json!([
        // A finished map has all its meshes before the first interactive frame.
        {"expect":"report().ready"},
        {"expect":"report().placed_triangles == $Map.get_about().geometry.placed_triangles"},
        {"expect":"not place('unknown', Vector2(0,0))"},
        {"expect":"not place($Map.things()[0], Vector2(200,0))"},
        {"expect":"place($Map.things()[0], Vector2(0,0))"},
        {"expect":"not open_world('other')"},
        {"expect":"shift(Vector2(12,13), 0.5)"},
        {"expect":"erase()"},{"expect":"undo()"},
        {"expect":"not stroke(\"raise\",PackedVector2Array([Vector2(300,0)]),10)"},
        {"expect":"stroke(\"raise\",PackedVector2Array([Vector2(0,0)]),12,3)"},
        {"expect":format!("abs($Map.height(Vector2(0,0))-({initial}+3)) < 0.01")},
        {"expect":"stroke(\"snow\",PackedVector2Array([Vector2(0,0)]),9)"},
        {"expect":"stroke(\"road\",PackedVector2Array([Vector2(-20,20),Vector2(0,24),Vector2(30,20)]),3)"},
        {"expect":"stroke(\"lower\",PackedVector2Array([Vector2(0,0)]),9,2)"},
        {"expect":"undo() and report().strokes == 3"},
        {"eval":"set_meta('original_camera',$Camera.global_transform)"},
        {"expect":"not flyover(0.0) and flyover(0.5)"},
        {"expect":"report().flying and not skirmish() and not commit() and not undo()"},
        {"expect":"not $Map.open('res://worlds/other') and not open_world('other')"},
        {"expect":"$Flight.survey().samples == 121 and $Camera.global_transform != get_meta('original_camera')"},
        {"wait":40},{"expect":"report().ready and not report().flying and report().strokes == 3"},
        {"expect":"$Camera.global_transform.is_equal_approx(get_meta('original_camera')) and abs($Camera.fov-42)<0.001"},
        {"press":"F"},{"wait":3},{"expect":"report().flying"},
        {"press":"Escape"},{"wait":3},{"expect":"not report().flying and report().ready"},
        {"expect":"flyover(1.0)"},{"eval":"$Flight.stop()"},
        {"expect":"report().ready and not report().flying and report().strokes == 3"},
        {"expect":"commit()"},{"expect":"report().unsaved == 0"}
    ]));
    run("stop", json!({}));
    let after = manifest();
    assert_eq!(after["strokes"].as_array().unwrap().len(), 3);
    assert_eq!(heights, fs::read(world.join("heights.f32")).unwrap());
    assert_eq!(after["places"].as_array().unwrap().len(), copies + 1);
    assert!(after["places"]
        .as_array()
        .unwrap()
        .iter()
        .any(|v| v[1].as_f64() == Some(12.) && v[2].as_f64() == Some(13.)));
    assert_ne!(stamp, fs::read(world.join("world.rev")).unwrap());
    let saved = fs::read_dir(world.join(".versions"))
        .unwrap()
        .next()
        .unwrap()
        .unwrap()
        .path();
    assert_eq!(
        serde_json::from_slice::<Value>(&fs::read(saved).unwrap()).unwrap(),
        before
    );
    play(json!([
        {"wait":60},{"expect":format!("report().placements == {}",copies+1)},
        {"expect":format!("abs($Map.height(Vector2(0,0))-({initial}+3)) < 0.01")},
        {"expect":"report().strokes == 3"},
        {"expect":"open_world('other')"},{"wait":10},{"expect":"report().ready and report().placements == 0"}
    ]));
    run("stop", json!({}));
    run("build", json!({"world":"main","kind":"glb"}));
    run(
        "make",
        json!({"what":"world","name":"arena","words":"green valley","seed":19,"detail":"terrain","skirmish":true}),
    );
    play(json!([
        {"wait":60},{"expect":"open_world('arena')"},{"wait":15},
        {"expect":"report().battle.active and report().battle.selected == 4"},
        {"expect":"not $Map.open('res://worlds/main')"},
        {"eval":"$Map.watch('res://worlds/main')"},{"wait":5},
        {"expect":"report().battle.active and report().placements == 0"},
        {"expect":"recruit() and report().battle.blue == 5"},
        {"expect":"not recruit() and not undo() and not open_world('main')"},
        {"expect":"orders(report().battle.depots[0])"},
        {"wait":180},{"expect":"report().battle.frame > 60"},
        {"eval":"leave_match()"},{"expect":"not report().battle.active and report().unsaved == 0"},
        {"press":"T"},{"drag":[445,255],"to":[495,269],"frames":5},{"wait":3},
        {"expect":"report().strokes == 1"},
        {"press":"B"},{"press":"Tab"},{"click":[490,265]},{"wait":3},
        {"expect":"report().strokes == 2"},
        {"press":"D"},{"drag":[437,253],"to":[525,295],"frames":8},{"wait":3},
        {"expect":"report().strokes == 3 and skirmish()"},
        {"press":"P"},{"wait":2},{"expect":"not report().battle.active and report().unsaved == 3"},
        {"press":"Z"},{"wait":2},{"expect":"report().strokes == 2"},
        {"press":"G"},{"wait":2},{"expect":"not report().play_on_open"},
        {"expect":"undo() and report().play_on_open"},
        {"expect":"commit()"},{"wait":20},{"expect":"not report().battle.active"}
    ]));
    run("stop", json!({}));
    play(json!([
        {"wait":60},{"expect":"open_world('arena')"},{"wait":20},
        {"expect":"report().strokes == 2 and report().battle.active"},
        {"eval":"leave_match()"},
        {"expect":"stroke(\"level\",PackedVector2Array([Vector2(20,0)]),7)"},
        {"press":"Escape"},{"wait":20},
        {"expect":"report().strokes == 2 and report().unsaved == 0 and not report().battle.active"}
    ]));
    run("stop", json!({}));
    fs::remove_dir_all(project).unwrap();
}
