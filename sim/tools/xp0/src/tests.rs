//! Private files and inert Host. Never launch players, the oracle or the timer.
use super::*;
use std::cell::Cell;
use std::os::unix::fs::{symlink, PermissionsExt};
use std::sync::atomic::{AtomicUsize, Ordering};
static SERIAL: AtomicUsize = AtomicUsize::new(0);
const ROW:&str="XP0_BINDING frames=1 step_ms_total=0.1 ms_per_frame=0.1000 loop_wall_ms=0.2 units=2 hash=0123456789abcdef lua=true";
const BINDING_INPUTS: [&str; 4] = [
    "maps/angel_crossing_1_4/metal.f32",
    "maps/angel_crossing_1_4/types.u8",
    "vfs/game/luarules/main.lua",
    "vfs/game/luarules/gadgets.lua",
];

struct Lab {
    root: PathBuf,
    runs: Cell<usize>,
    denied: Cell<bool>,
    fail: Cell<i32>,
    drift: Cell<bool>,
    lua: Cell<bool>,
}

fn put(p: &Path, s: impl AsRef<[u8]>) {
    fs::create_dir_all(p.parent().unwrap()).unwrap();
    fs::write(p, s).unwrap();
}
fn runner(p: &Path) {
    put(p, "inert");
    fs::set_permissions(p, fs::Permissions::from_mode(0o700)).unwrap();
}
fn native() -> Value {
    json!({"label":"native","kind":"native","runner":"{ROOT}/sim/build.nosync/barsim_run",
            "scenario":"{DATA}/s.json","args":["--threads=4","--recoil-exact"]})
}
fn binding() -> Value {
    json!({"label":"binding","kind":"godot","godot":"{GODOT}","frames":1})
}
fn recoil() -> Value {
    json!({"label":"ref","kind":"recoil","mode":"live","src":"{ROOT}/start.json","frames":2,"threads":"1","demo":true})
}
fn scenario() -> Value {
    json!({"schema":"barsim.scenario.v1","frames":2,"defs":"defs.json","combatDefs":"combat.json",
        "featureDefs":"features.json","sensorDefs":"sensors.json","map":{"heights":"land/heights","types":"land/types","metal":"land/metal"},"scripts":"scripts"})
}
fn definitions() -> Value {
    json!({"schema":"barsim.defs.v1","unitDefs":[{"scriptName":"Scripts\\Units\\MiXeD.COB"},{"scriptName":"scripts/units/mixed.cob"},{"scriptName":"unused.lua"}]})
}
impl Lab {
    fn new() -> Self {
        let root = env::temp_dir().canonicalize().unwrap().join(format!(
            "xp0-{}-{}",
            std::process::id(),
            SERIAL.fetch_add(1, Ordering::Relaxed)
        ));
        fs::create_dir(&root).unwrap();
        let lab = Self {
            root,
            runs: Cell::new(0),
            denied: Cell::new(false),
            fail: Cell::new(0),
            drift: Cell::new(false),
            lua: Cell::new(true),
        };
        let data = lab.data();
        runner(&lab.root.join(inputs::RUNNER));
        runner(&lab.root.join("Studio"));
        for name in [
            "combat.json",
            "features.json",
            "sensors.json",
            "land/heights",
            "land/types",
            "land/metal",
            "scripts/model_pieces.json",
            "lua/lua_constants.json",
            "lua/lua_unitdefs.json",
            "lua/lua_featuredefs.json",
            "lua/lua_weapondefs.json",
        ] {
            put(&data.join(name), name);
        }
        put(&data.join("s.json"), scenario().to_string());
        put(&data.join("defs.json"), definitions().to_string());
        for name in [
            "scripts/godot-bin.sh",
            "scripts/studio-runtime.py",
            "godot/project.godot",
            "godot/foundation/render_graph_v1.gd",
            "godot/bin/libbarsim_gdextension.dylib",
            "godot/sim_native/native_sim_adapter_v1.gd",
            "godot/sim_native/native_match_options_v1.gd",
            "godot/sim_native/barsim_loader.gd",
            "godot/foundation/sim_data_file_v1.gd",
            "godot/foundation/json_cache_v1.gd",
            "sim/tools/xp0/binding_bench.gd",
            "sim/data.nosync/combat_defs.json",
            "sim/data.nosync/feature_defs.json",
            "sim/data.nosync/sensor_defs.json",
            "sim/data.nosync/maps/angel_crossing_1_4/map.json",
            "sim/data.nosync/maps/angel_crossing_1_4/heights.f32",
            "sim/data.nosync/lua/lua_constants.json",
            "sim/data.nosync/lua/lua_unitdefs.json",
            "sim/data.nosync/lua/lua_featuredefs.json",
            "sim/data.nosync/lua/lua_weapondefs.json",
            "sim/data.nosync/model_pieces.json",
            "start.json",
            "sim/tools/xp0/oracle_run.py",
            "sim/tools/xp0/xp0_timer.lua",
            "sim/oracle/run_oracle.py",
            "godot/bridge/command_engine_luaui/godot_bridge_widget_config_v1.lua",
            "tmp/command-engine-2026.06.08-arm64-headless/spring-headless",
        ] {
            put(&lab.root.join(name), name);
        }
        for name in BINDING_INPUTS {
            put(&lab.root.join("sim/data.nosync").join(name), name);
        }
        put(
            &lab.root.join("sim/data.nosync/defs.json"),
            definitions().to_string(),
        );
        put(
            &lab.root.join("godot/barsim.gdextension"),
            include_bytes!("../../../../godot/barsim.gdextension"),
        );
        lab
    }
    fn data(&self) -> PathBuf {
        self.root.join("tmp/sim-oracle/xp0")
    }
    fn out(&self) -> PathBuf {
        self.root.join("out")
    }
    fn run(&self, items: Value) -> Result<()> {
        let path = self.root.join("plan");
        put(&path, json!({"rounds":1,"items":items}).to_string());
        measure(self, &self.root, &path, &self.out())
    }
    fn refuse(&self, items: Value) {
        let before = self.runs.get();
        assert!(self.run(items).is_err());
        assert_eq!(before, self.runs.get(), "refusal occurred after launch");
    }
}
impl Drop for Lab {
    fn drop(&mut self) {
        fs::remove_dir_all(&self.root).unwrap();
    }
}
impl Host for Lab {
    fn identify(&self, root: &Path, it: &Item) -> Result<Contract> {
        inputs::snapshot(root, it, || {
            check(!self.denied.get(), "selector refused")?;
            Ok(root.join("Studio"))
        })
    }
    fn load(&self) -> Result<f64> {
        Ok(3.)
    }
    fn execute(&self, cmd: Command, d: &Path, it: &Item) -> Result<i32> {
        self.runs.set(self.runs.get() + 1);
        let args: Vec<_> = cmd.get_args().collect();
        match &it.job {
            Job::Native { .. } => {
                assert_eq!(cmd.get_program(), "/usr/bin/time");
                assert_eq!(args[0], "-l");
                assert_eq!(args[1], self.root.join(inputs::RUNNER));
                let env: std::collections::BTreeMap<_, _> = cmd
                    .get_envs()
                    .map(|(k, v)| (k.to_str().unwrap(), v.unwrap().to_str().unwrap()))
                    .collect();
                assert_eq!(
                    env,
                    std::collections::BTreeMap::from([
                        ("HOME", d.to_str().unwrap()),
                        ("PATH", "/usr/bin:/bin"),
                        ("LC_ALL", "C"),
                        ("TZ", "UTC"),
                        ("BARSIM_PERF_BLOCK", "1")
                    ])
                );
                put(&d.join("trace.jsonl"), "{}\n");
                put(&d.join("run.log"),"BARSIM_PERF_BLOCK frames 0-0: 1.000 ms, worst 1.000\nBARSIM_PERF_BLOCK frames 1-1: 3.000 ms, worst 3.000\n0.50 real 0.25 user 0.05 sys\n1048576 maximum resident set size\n");
                if self.drift.get() {
                    put(&self.data().join("land/types"), "drift");
                }
            }
            Job::Godot { .. } => {
                assert_eq!(args[1], self.root.join("Studio"));
                assert_eq!(args[6], self.root.join(HERE).join("binding_bench.gd"));
                put(
                    &d.join("run.log"),
                    format!(
                        "XP0_BINDING notices []\n{}\n",
                        if self.lua.get() {
                            ROW.to_string()
                        } else {
                            ROW.replace("lua=true", "lua=false")
                        }
                    ),
                );
                put(&d.join("frames.txt"), "0 100\n");
                if self.drift.get() {
                    put(&self.root.join("Studio"), "drift");
                }
            }
            Job::Recoil { .. } => {
                assert_eq!(args[0], self.root.join(HERE).join("oracle_run.py"));
                put(&d.join("done.txt"), "ok 0 2\n");
                put(
                    &d.join("frames.txt"),
                    "1 1.0000 0.5000 0.2000\n2 2.0000 1.0000 0.7000\n",
                );
                put(
                    &d.join("result.json"),
                    r#"{"ok":true,"engine_exit":0,"loads":[[0,2],[1,3]]}"#,
                );
                for file in ["driver.log", "time.txt", "recording.sdfz"] {
                    put(&d.join(file), file);
                }
            }
        }
        Ok(self.fail.get())
    }
}
#[test]
fn real_plan_and_bad_plans() {
    let root = Path::new("/fixture");
    let raw: Value = serde_json::from_str(include_str!("../plan1.json")).unwrap();
    let plan = Plan::parse(&raw, root).unwrap();
    assert_eq!((plan.items.len(), plan.rounds), (15, 5));
    for bad in [
        json!({"kind":"godto","label":"a"}),
        json!({"kind":"godot","label":"a","godot":"{GODOT}/x","frames":1}),
        json!({"kind":"native","label":"a","runner":"/bin/raw","scenario":"x"}),
        json!({"kind":"native","label":"a","runner":"{ROOT}/sim/build.nosync/barsim_run","scenario":"x","godot":"/raw"}),
    ] {
        assert!(Plan::parse(&json!({"rounds":1,"items":[bad]}), root).is_err());
    }
    for (key, val) in [
        ("frames", json!(true)),
        ("frames", json!(0)),
        ("label", json!("../x")),
        ("label", json!("")),
        ("seed", json!(false)),
    ] {
        let mut b = binding();
        b[key] = val;
        assert!(Plan::parse(&json!({"rounds":1,"items":[b]}), root).is_err());
    }
    for rounds in [json!(0), json!(true), json!(1.5), json!(-1)] {
        assert!(Plan::parse(&json!({"rounds":rounds,"items":[native()]}), root).is_err());
    }
    let mut dup = binding();
    dup["label"] = json!("NATIVE");
    for jobs in [
        json!([]),
        json!([native(), native()]),
        json!([native(), dup]),
    ] {
        assert!(Plan::parse(&json!({"rounds":1,"items":jobs}), root).is_err());
    }
}
#[test]
fn selector_status_paths_and_direct_player() {
    for s in ["", "relative", "/x\n/y", "/x\n\n", "/x\0"] {
        assert!(selected_path(true, s.as_bytes()).is_err());
    }
    assert!(selected_path(false, b"/valid").is_err());
    let lab = Lab::new();
    let mut direct = binding();
    direct["godot"] = json!("/different");
    lab.refuse(json!([direct]));
    direct["godot"] = json!(lab.root.join("Studio"));
    let mut second = binding();
    second["label"] = json!("second");
    let items = json!([direct, second]);
    lab.run(items.clone()).unwrap();
    lab.denied.set(true);
    lab.refuse(items);
    let no = Lab::new();
    no.denied.set(true);
    no.run(json!([native()])).unwrap();
}
#[test]
fn full_mixed_stats_and_byte_preserving_refusal() {
    let lab = Lab::new();
    let items = json!([native(), binding(), recoil()]);
    lab.run(items.clone()).unwrap();
    let result = lab.out().join("results.jsonl");
    let prior = fs::read(&result).unwrap();
    lab.refuse(items.clone());
    assert_eq!(lab.runs.get(), 3);
    assert_eq!(fs::read(&result).unwrap(), prior);
    stats::summarize(&lab.out(), 0).unwrap();
    stats::summarize(&lab.out(), 0).unwrap();
    let rows = json_file(&lab.out().join("stats-from0.json")).unwrap().0;
    assert_eq!(rows[0]["mean"], 2.0);
    assert_eq!(rows[0]["p95"], 1.0);
    assert_eq!(rows[0]["rss_mb"], 1.0);
    assert_eq!(rows[0]["proc_cpu"], 0.30);
    assert_eq!(rows[1]["total_s"], 0.0001);
    assert_eq!(rows[2]["label"], "ref (Sim block)");
    assert_eq!(rows[3]["cpu_ms_total"], 1.5);
    let mut changed = binding();
    changed["seed"] = json!(44);
    let mut swapped = native();
    swapped["label"] = json!("binding");
    for next in [
        json!([binding(), native(), recoil()]),
        json!([native()]),
        json!([native(), changed, recoil()]),
        json!([swapped]),
    ] {
        lab.refuse(next);
    }
    put(&result, "");
    lab.refuse(items);
    assert!(stats::summarize(&lab.out(), 0).is_err());
}
#[test]
fn native_and_reference_can_resume_without_rewriting() {
    let lab = Lab::new();
    let jobs = json!([native(), recoil()]);
    lab.run(jobs.clone()).unwrap();
    let result = lab.out().join("results.jsonl");
    let prior = fs::read(&result).unwrap();
    lab.run(jobs).unwrap();
    assert_eq!(lab.runs.get(), 2);
    assert_eq!(fs::read(&result).unwrap(), prior);
}
#[test]
fn partial_ordered_prefix_can_resume_but_not_score() {
    let lab = Lab::new();
    let items = json!([native(), binding()]);
    lab.run(items.clone()).unwrap();
    let result = lab.out().join("results.jsonl");
    let prior = fs::read_to_string(&result).unwrap();
    fs::remove_file(lab.out().join("complete.json")).unwrap();
    let first = format!("{}\n", prior.lines().next().unwrap());
    put(&result, &first);
    lab.refuse(items.clone()); // stale unclaimed directory
    fs::remove_dir_all(lab.out().join("binding-r0")).unwrap();
    assert!(stats::summarize(&lab.out(), 0).is_err());
    let mut failed: Value = serde_json::from_str(&first).unwrap();
    failed["exit"] = json!(1);
    for bad in [
        first.trim().to_owned(),
        format!("{first}{first}"),
        format!("{failed}\n"),
        first.replace("\"round\":0", "\"round\":false"),
        first.replace("\"exit\":0", "\"exit\":0,\"exit\":0"),
        format!("{}\n", prior.lines().last().unwrap()),
    ] {
        put(&result, bad);
        lab.refuse(items.clone());
    }
    put(&result, first);
    lab.run(items).unwrap();
    assert_eq!(lab.runs.get(), 3);
}
#[test]
fn bad_marker_and_timing_precision() {
    let lab = Lab::new();
    let d = &lab.root;
    let parse = |line: &str, times: &str, n| {
        put(
            &d.join("run.log"),
            format!("XP0_BINDING notices []\n{line}\n"),
        );
        put(&d.join("frames.txt"), times);
        evidence::binding(d, n)
    };
    for bad in [
        String::new(),
        "hash=0123456789abcdef".into(),
        format!("{ROW} extra"),
        format!("{ROW}\n{ROW}"),
        format!("XP0_BINDING_FAIL session\n{ROW}"),
        ROW.replace("frames=1", "frames=2"),
        ROW.replace("0123456789abcdef", "abc"),
        ROW.replace("lua=true", "lua=false"),
        ROW.replace("total=0.1", "total=0.2"),
        ROW.replace("0.1000", "0.1001"),
        ROW.replace("wall_ms=0.2", "wall_ms=0.0"),
    ] {
        assert!(parse(&bad, "0 100\n", 1).is_err());
    }
    for bad in [
        "",
        "0 100",
        "1 100\n",
        "0 99\n",
        "0 100\n1 0\n",
        "0 -1\n",
        "0 1.0\n",
        "0 100 \n",
    ] {
        assert!(parse(ROW, bad, 1).is_err());
    }
    let rounded = ROW
        .replace("frames=1", "frames=3")
        .replace("0.1000", "0.0343");
    parse(&rounded, "0 33\n1 35\n2 35\n", 3).unwrap();
}
#[test]
fn failed_timers_and_trace_preserved() {
    for item in [native(), binding(), recoil()] {
        let lab = Lab::new();
        lab.fail.set(17);
        assert!(lab.run(json!([item])).is_err());
        lab.fail.set(0);
        lab.refuse(json!([item]));
        assert!(!lab.out().join("complete.json").exists());
        assert!(!fs::read_to_string(lab.out().join("measure.log"))
            .unwrap()
            .contains("ALL_DONE"));
    }
    let mut n = native();
    n["expect_sha"] = json!("0".repeat(64));
    let lab = Lab::new();
    assert!(lab.run(json!([n])).is_err());
    assert!(lab.out().join("native-r0/trace.jsonl").exists());
    lab.refuse(json!([n]));
}
#[test]
fn terrain_script_and_evidence_replacement() {
    let lab = Lab::new();
    let path = lab.data().join("s.json");
    let jobs = json!([native(), binding(), recoil()]);
    lab.run(jobs.clone()).unwrap();
    for rel in [
        "land/heights",
        "land/types",
        "land/metal",
        "combat.json",
        "features.json",
        "sensors.json",
        "defs.json",
        "scripts/model_pieces.json",
    ] {
        let p = lab.data().join(rel);
        let old = fs::read(&p).unwrap();
        put(&p, "2");
        lab.refuse(jobs.clone());
        put(&p, old);
    }
    for rel in [
        "land/map.json",
        "scripts/scripts_index.json",
        "scripts/scripts/units/mixed.cob",
    ] {
        let p = lab.data().join(rel);
        put(&p, "new");
        lab.refuse(jobs.clone());
        fs::remove_file(p).unwrap();
    }
    for rel in [
        inputs::RUNNER,
        "Studio",
        "sim/tools/xp0/binding_bench.gd",
        "godot/barsim.gdextension",
        "godot/bin/libbarsim_gdextension.dylib",
        "sim/data.nosync/lua/lua_weapondefs.json",
        "sim/tools/xp0/oracle_run.py",
        "sim/tools/xp0/xp0_timer.lua",
        "start.json",
        "out/binding-r0/frames.txt",
        "out/binding-r0/run.log",
        "out/native-r0/run.log",
        "out/ref-r0/done.txt",
        "out/ref-r0/result.json",
        "out/ref-r0/time.txt",
        "out/ref-r0/recording.sdfz",
    ] {
        let p = lab.root.join(rel);
        let old = fs::read(&p).unwrap();
        put(&p, "changed");
        lab.refuse(jobs.clone());
        if rel.starts_with("out/") {
            assert!(stats::summarize(&lab.out(), 0).is_err());
        }
        put(&p, old);
    }
    put(
        &path,
        scenario()
            .to_string()
            .replace("\"frames\":2", "\"frames\":2,\"frames\":2"),
    );
    lab.refuse(jobs);
}
#[test]
fn lua_is_fresh_only_even_on_success() {
    for (flags, uses) in [
        (json!([]), true),
        (json!(["--lua=none", "--lua="]), true),
        (json!(["--lua=all", "--lua=none"]), false),
    ] {
        let mut s = scenario();
        s["lua"] = json!({"vfs":"somewhere"});
        let lab = Lab::new();
        put(&lab.data().join("s.json"), s.to_string());
        let mut n = native();
        n["args"] = flags;
        let items = json!([n]);
        lab.run(items.clone()).unwrap();
        assert_eq!(lab.run(items).is_err(), uses);
        assert_eq!(lab.runs.get(), 1);
        stats::summarize(&lab.out(), 0).unwrap();
    }
}
#[test]
fn binding_refuses_fallback_even_after_a_zero_exit() {
    let lab = Lab::new();
    lab.lua.set(false);
    let jobs = json!([binding()]);
    let err = lab.run(jobs.clone()).unwrap_err();
    assert!(err.to_string().contains("lua=true"));
    assert_eq!(lab.runs.get(), 1);
    assert!(lab.out().join("incomplete").exists());
    assert!(!lab.out().join("results.jsonl").exists());
    assert!(!lab.out().join("complete.json").exists());
    lab.refuse(jobs);
}
#[test]
fn binding_requires_data_and_a_fresh_series() {
    let lab = Lab::new();
    let jobs = json!([binding(), native()]);
    let data = lab.root.join("sim/data.nosync");
    for name in BINDING_INPUTS {
        let path = data.join(name);
        fs::remove_file(&path).unwrap();
        lab.refuse(jobs.clone());
        put(&path, name);
    }
    lab.run(jobs.clone()).unwrap();
    stats::summarize(&lab.out(), 0).unwrap();
    for name in BINDING_INPUTS {
        let path = data.join(name);
        put(&path, "changed");
        let err = lab.run(jobs.clone()).unwrap_err();
        assert_eq!(err.to_string(), "plan or input drift");
        put(&path, name);
    }
    lab.refuse(jobs.clone());
    // An otherwise valid prefix that already timed the binding is fresh-only.
    fs::remove_file(lab.out().join("complete.json")).unwrap();
    fs::remove_dir_all(lab.out().join("native-r0")).unwrap();
    let results = lab.out().join("results.jsonl");
    let rows = fs::read_to_string(&results).unwrap();
    put(&results, format!("{}\n", rows.lines().next().unwrap()));
    let err = lab.run(jobs).unwrap_err();
    assert!(err.to_string().contains("binding needs a fresh"));
    assert_eq!(lab.runs.get(), 2);
}
#[test]
fn scripts_override_and_smf() {
    let lab = Lab::new();
    let mut n = native();
    n["args"] = json!(["--scripts=bad", "--scripts=override"]);
    let mut s = scenario();
    s["map"] = json!({"smf":"k.smf"});
    put(&lab.data().join("s.json"), s.to_string());
    put(&lab.data().join("k.smf"), "k");
    put(&lab.root.join("override/model_pieces.json"), "m");
    lab.run(json!([n])).unwrap();
    put(&lab.data().join("scripts/model_pieces.json"), "ignored");
    lab.run(json!([n])).unwrap();
    let cob = lab.root.join("override/scripts/units/mixed.cob");
    put(&cob, "new");
    lab.refuse(json!([n]));
    fs::remove_file(cob).unwrap();
    put(&lab.data().join("k.smf"), "drift");
    lab.refuse(json!([n]));
}
#[test]
fn refuse_legacy_links_and_locked_output() {
    let lab = Lab::new();
    put(&lab.out().join("results.jsonl"), "{}\n");
    lab.refuse(json!([native()]));
    let lab = Lab::new();
    symlink("/unused", lab.data().join("land/map.json")).unwrap();
    lab.refuse(json!([native()]));
    let lab = Lab::new();
    fs::create_dir(lab.out()).unwrap();
    let lock = File::open(lab.out()).unwrap();
    lock.try_lock().unwrap();
    lab.refuse(json!([native()]));
}
#[test]
fn post_attempt_drift_is_fatal() {
    for item in [native(), binding()] {
        let lab = Lab::new();
        lab.drift.set(true);
        assert!(lab.run(json!([item])).is_err());
        lab.refuse(json!([item]));
    }
}
#[test]
fn native_child_receives_only_bound_variables() {
    let lab = Lab::new();
    let d = lab.root.join("directory with spaces");
    let expected = std::collections::BTreeSet::from([
        String::from("PATH=/usr/bin:/bin"),
        String::from("LC_ALL=C"),
        String::from("TZ=UTC"),
        format!("HOME={}", d.display()),
        String::from("BARSIM_PERF_BLOCK=1"),
    ]);
    for hostile in [false, true] {
        let mut cmd = Command::new("/usr/bin/env");
        if hostile {
            cmd.env("BARSIM_COB", "interp")
                .env("BARSIM_PERF_SLOW", "")
                .env("BARSIM_PERF_BLOCK", "500")
                .env("BARSIM_LUA_FRAME_EVAL", "1")
                .env("BARSIM_SYNC_ANIMS", "1")
                .env("BARSIM_RNG_LOG", "1")
                .env("TZ", "local")
                .env("LC_ALL", "other")
                .env("HOME", "/tmp");
        }
        native_environment(&mut cmd, &d);
        let out = cmd.output().unwrap();
        assert!(out.status.success());
        let actual = String::from_utf8(out.stdout)
            .unwrap()
            .lines()
            .map(str::to_string)
            .collect::<std::collections::BTreeSet<_>>();
        assert_eq!(actual, expected);
    }
}
#[test]
fn multi_round_and_expected_trace() {
    let lab = Lab::new();
    let mut n = native();
    n["expect_sha"] = json!(format!("{:x}", Sha256::digest(b"{}\n")));
    let path = lab.root.join("plan");
    put(&path, json!({"rounds":2,"items":[n,binding()]}).to_string());
    measure(&lab, &lab.root, &path, &lab.out()).unwrap();
    let rows = fs::read_to_string(lab.out().join("results.jsonl")).unwrap();
    let entries: Vec<Value> = rows
        .lines()
        .map(|s| serde_json::from_str(s).unwrap())
        .collect();
    assert_eq!(entries.len(), 4);
    assert_eq!(entries[2]["sha_ok"], true);
    assert_eq!(entries[2]["round"], 1);
    assert_eq!(entries[3]["label"], "binding");
    assert!(measure(&lab, &lab.root, &path, &lab.out()).is_err());
    assert_eq!(lab.runs.get(), 4);
}
#[test]
fn oracle_marker_requires_integer_zero_status() {
    let lab = Lab::new();
    lab.run(json!([recoil()])).unwrap();
    let out = lab.out();
    let dir = out.join("ref-r0");
    let result = dir.join("result.json");
    let manifest: Manifest =
        serde_json::from_value(json_file(&out.join("manifest.json")).unwrap().0).unwrap();
    let plan = Plan::parse(&manifest.plan, &lab.root).unwrap();
    let row = json_file(&out.join("results.jsonl")).unwrap().0;
    let inspect =
        |resume| evidence::inspect(&dir, &plan.items[0], &manifest.items[0], &row, resume);
    // Keep valid done.txt and frame evidence. Verify each status independently
    // of the later checksum comparison so drift alone cannot pass this test.
    let mut receipt = json_file(&result).unwrap().0;
    for resume in [false, true] {
        receipt["engine_exit"] = json!(0);
        put(&result, receipt.to_string());
        inspect(resume).unwrap();
        receipt.as_object_mut().unwrap().remove("engine_exit");
        put(&result, receipt.to_string());
        assert!(inspect(resume).is_err());
        for bad in [
            json!(false),
            json!(true),
            json!(0.0),
            json!("0"),
            json!(null),
            json!(-15),
            json!(1),
        ] {
            receipt["engine_exit"] = bad;
            put(&result, receipt.to_string());
            assert!(inspect(resume).is_err());
        }
    }
}
#[test]
fn native_and_reference_reject_missing_frames() {
    let lab = Lab::new();
    let d = &lab.root;
    for seq in ["0-0", "1-1", "0-1"] {
        put(
            &d.join("run.log"),
            format!("BARSIM_PERF_BLOCK frames {seq}: 0.200 ms, worst 0.200\n"),
        );
        assert!(evidence::native(d, 2).is_err());
    }
    put(&d.join("done.txt"), "ok 0 2\n");
    put(&d.join("frames.txt"), "1 1.0000 1.0000 1.0000\n");
    assert!(evidence::reference(d, 2).is_err());
    put(&d.join("done.txt"), "ok 0 1\n");
    put(&d.join("frames.txt"), "2 1.0000 1.0000 1.0000\n");
    assert!(evidence::reference(d, 1).is_err());
}
