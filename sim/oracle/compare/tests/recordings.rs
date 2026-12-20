use serde_json::{json, Value};
use std::{fs, path::PathBuf, process::Command};

struct Recording(PathBuf);
impl Recording {
    fn new(name: &str) -> Self {
        let path = std::env::temp_dir().join(format!("compare-{}-{name}", std::process::id()));
        fs::create_dir(&path).unwrap();
        Self(path)
    }
    fn write(&self, name: &str, contents: impl AsRef<[u8]>) {
        fs::write(self.0.join(name), contents).unwrap();
    }
    fn trace(&self, path: &str, rows: &[Value]) {
        self.write(
            path,
            rows.iter()
                .map(Value::to_string)
                .collect::<Vec<_>>()
                .join("\n"),
        );
    }
    fn run(&self, args: &[&str], status: i32) -> String {
        let output = Command::new(env!("CARGO_BIN_EXE_compare"))
            .args(args)
            .current_dir(&self.0)
            .output()
            .unwrap();
        assert_eq!(output.status.code(), Some(status), "{output:?}");
        String::from_utf8(output.stdout).unwrap()
    }
    fn report(&self, args: &[&str], status: i32) -> Value {
        serde_json::from_str(&self.run(args, status)).unwrap()
    }
}
impl Drop for Recording {
    fn drop(&mut self) {
        fs::remove_dir_all(&self.0).unwrap();
    }
}

#[test]
fn route_threshold_is_horizontal_and_inclusive() {
    let d = Recording::new("paths");
    let trace = |x| {
        [
            json!({"count":1}),
            json!({"i":0,"found":true,"points":[[x,99,0]]}),
        ]
    };
    d.trace(
        "n",
        &[
            json!({"count":1}),
            json!({"i":0,"found":true,"points":[[0,0,0]]}),
        ],
    );
    d.write("requests", r#"{"requests":[{"moveDef":"BOT2"}]}"#);
    let args = ["paths", "n", "o", "requests"];
    d.trace("o", &trace(0.00099));
    assert!(d.run(&args, 0).contains("BOT2:   1 of   1 identical"));
    d.trace("o", &trace(0.001));
    assert!(d
        .run(&args, 0)
        .contains("waypoints up to 0.001 elmos apart"));
    d.write("o", r#"{"count":1}"#);
    d.run(&args, 2);
    d.trace("o", &trace(0.0));
    d.write("requests", r#"{"requests":[]}"#);
    d.run(&args, 2);
}

#[test]
fn mesh_skips_only_initial_dump() {
    let d = Recording::new("mesh");
    let args = ["smooth_mesh", "."];
    d.run(&args, 2);
    d.write("oracle_smoothmesh_0.f32", 0f32.to_ne_bytes());
    d.write("oracle_smoothmesh_2.f32", 1f32.to_ne_bytes());
    d.run(&args, 2);
    d.write("native_smoothmesh_2.f32", 1f32.to_ne_bytes());
    assert!(d.run(&args, 0).contains("1 changed"));
    d.write("native_smoothmesh_2.f32", 2f32.to_ne_bytes());
    assert!(d.run(&args, 1).contains("SMOOTH_MESH_DIFFERS 1"));
    d.write("native_smoothmesh_2.f32", [0, 1, 2]);
    d.run(&args, 2);
}

#[test]
fn air_masks_enemy_fields_but_counts_repeated_differences() {
    let d = Recording::new("air");
    let mut n = [0.0; 27];
    n[2] = 900.0;
    n[6] = 0.0000000004;
    let mut o = [0.0; 27];
    o[1] = -1.0;
    let row = |f, values: [f64; 27]| {
        let mut av = json!(values);
        av[0] = json!(9);
        json!({"f":f,"av":[av]})
    };
    let args = ["air", "n", "o", "--verbose"];
    d.trace("n", &[row(0, n), row(1, n)]);
    d.trace("o", &[row(1, o), row(2, o)]);
    assert!(d.run(&args, 0).contains("AIR_EQUAL"));
    o[5] = 0.5;
    d.trace("o", &[row(1, o), row(2, o)]);
    let report = d.run(&args, 1);
    assert!(report.contains("2 differ, first on frame 0: ['x']"));
    assert!(report.contains("worst: x 0.5@0"));
    d.trace("o", &[json!({"f":1})]);
    assert!(d.run(&args, 1).contains("only native from 0"));
    d.trace("n", &[json!({"f":0})]);
    d.run(&args, 2);
}

#[test]
fn piece_shift_uses_position_and_counts_frames_once() {
    let d = Recording::new("pieces");
    let header = json!({"pieces":[{"script":"unit.cob","names":["body","hat"]}]});
    let row = |f, x, m: Vec<f64>| json!({"f":f,"u":[[0,7,1,x,0,0]],"pc":[[0,m]]});
    let same = vec![0.0; 24];
    let mut changed = same.clone();
    changed[0] = 0.001;
    changed[21] = 0.002;
    d.trace("n", &[header.clone(), row(0, 9, same.clone())]);
    d.trace("o", &[header.clone(), row(0, 8, same), row(1, 9, changed)]);
    let report = d.report(&["pieces", "n", "o", "--json"], 1);
    assert_eq!(report["shift"], 1);
    let u = &report["units"]["0"];
    assert_eq!(u["first_divergence"]["piece"], "hat");
    assert_eq!(u["worst_rot_at"], json!([0, "body"]));
    assert_eq!(u["frames_over_threshold"], 1);
    d.run(&["pieces", "n", "o", "--threshold=0.002"], 0);
    d.run(&["pieces", "n", "o", "--threshold", "NaN"], 2);
    d.trace("o", &[header, row(1, 9, vec![0.0; 11])]);
    assert!(d
        .run(&["pieces", "n", "o"], 1)
        .contains("piece counts differ"));
}

#[test]
fn los_reorders_teams_carries_grids_and_preserves_duplicate_events() {
    let d = Recording::new("los");
    let mut n =
        json!({"f":0,"la":[0,1],"lu":[[2,0,1,0,0,4,7]],"lr":[3,4],"lg":[[1,"13"]],"le":[[0,2,1]]});
    let mut o = json!({"f":1,"la":[1,0],"lu":[[2,0,1.0000001,0,0,6,4]],"lr":[4,3],"lg":[[1,"11"]]});
    d.trace(
        "n",
        &[n.clone(), {
            n["f"] = json!(1);
            n["lg"] = json!([]);
            n["le"] = json!([[0, 2, 0], [0, 2, 1]]);
            n
        }],
    );
    d.trace(
        "o",
        &[o.clone(), {
            o["f"] = json!(2);
            o["lg"] = json!([]);
            o["le"] = json!([[0, 2, -2]]);
            o
        }],
    );
    let r = d.report(
        &["los", "n", "o", "--shift", "1", "--show", "1", "--json"],
        0,
    );
    assert_eq!(r["los_states_differing"], 2);
    assert_eq!(r["pos_error_differing"], 0);
    assert_eq!(r["radar_error_differing"], 0);
    assert_eq!(r["grid_bits_differing"], json!({"2":2}));
    assert_eq!(r["examples"].as_array().unwrap().len(), 1);
    assert_eq!(r["event_examples"]["only_native"], json!([[1, 0, 2, -2]]));
    assert_eq!(r["events_native"], 2);
    d.run(&["los", "n", "o", "--shift", "7"], 2);
}

#[test]
fn weapon_tables_check_before_writing_and_preserve_files_on_bad_input() {
    let d = Recording::new("weapons");
    fs::create_dir_all(d.0.join("vfs/game/units/buildings")).unwrap();
    d.write("vfs/game/units/buildings/Gate.lua", "startingPower = 25.5,");
    d.write("combat_defs.json", r#"{"weaponDefs":[{"name":"wall","isShield":true}],"units":[{"name":"gate_scav","weapons":[{"def":"wall"}]}]}"#);
    d.write(
        "weapons.json",
        r#"[{"name":"Rocket","customParams":{"stockpilelimit":"3"}}]"#,
    );
    for (command, input, file, row) in [
        (
            "stockpile",
            "weapons.json",
            "command_stockpile_limit.inc",
            r#"{"rocket", 3}"#,
        ),
        (
            "shields",
            ".",
            "command_shield_power.inc",
            r#"{"wall", 25.5f}"#,
        ),
    ] {
        let args = [command, input, file];
        let path = d.0.join(file);
        d.write(file, "old");
        d.run(&args, 1);
        assert_eq!(fs::read_to_string(&path).unwrap(), "old");
        d.run(&[command, input, file, "--write"], 0);
        d.run(&args, 0);
        let table = fs::read_to_string(&path).unwrap();
        assert!(table.contains(row));
        d.run(&[command, "missing", file, "--write"], 2);
        assert_eq!(fs::read_to_string(path).unwrap(), table);
        d.run(&[command, input, "weapons.json", "--write"], 2);
    }
}
