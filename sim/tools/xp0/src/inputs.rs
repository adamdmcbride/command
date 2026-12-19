//! Mirror sim/tools/barsim_run.cpp's file resolution. Unknown switches are not
//! safe to resume: they can cause the runner to read additional inputs.
use crate::{check, digest, file_hash, json_file, Result, HERE};
use serde::{Deserialize, Serialize};
use serde_json::Value;
use std::{
    collections::{BTreeMap, BTreeSet},
    env, io,
    os::unix::fs::PermissionsExt,
    path::{Path, PathBuf},
    time::Duration,
};

pub const RUNNER: &str = "sim/build.nosync/barsim_run";
const DESCRIPTOR: &str = "fe7156e0e32b52af1e5e2b7a4878d32b2f286c4b2a674add841f19fb82b5e62c";

#[derive(Deserialize)]
#[serde(deny_unknown_fields)]
pub struct Plan {
    pub rounds: u32,
    pub deadline_hours: Option<f64>,
    pub items: Vec<Item>,
}

#[derive(Deserialize)]
pub struct Item {
    pub label: String,
    #[serde(flatten)]
    pub job: Job,
}

#[derive(Deserialize)]
#[serde(tag = "kind", rename_all = "lowercase", deny_unknown_fields)]
pub enum Job {
    Native {
        runner: PathBuf,
        scenario: PathBuf,
        #[serde(default)]
        args: Vec<String>,
        expect_sha: Option<String>,
    },
    Godot {
        godot: String,
        frames: u32,
        seed: Option<i64>,
    },
    Recoil {
        mode: String,
        src: PathBuf,
        frames: u32,
        threads: String,
        #[serde(default)]
        demo: bool,
    },
}

impl Item {
    pub fn kind(&self) -> &'static str {
        match self.job {
            Job::Native { .. } => "native",
            Job::Godot { .. } => "godot",
            Job::Recoil { .. } => "recoil",
        }
    }
    pub fn directory(&self, out: &Path, round: u32) -> PathBuf {
        out.join(format!("{}-r{round}", self.label))
    }
}

pub fn hex(s: &str, width: usize) -> bool {
    s.len() == width
        && s.bytes()
            .all(|c| c.is_ascii_digit() || (b'a'..=b'f').contains(&c))
}

impl Plan {
    pub fn parse(raw: &Value, root: &Path) -> Result<Self> {
        let mut plan: Plan = serde_json::from_value(raw.clone())?;
        check(
            plan.rounds > 0 && !plan.items.is_empty(),
            "empty plan or rounds",
        )?;
        plan.deadline()?;
        let mut labels = BTreeSet::new();
        let root_str = root.to_str().ok_or("non-UTF-8 checkout")?;
        let expand = |s: &mut String| {
            *s = s
                .replace("{DATA}", "{ROOT}/tmp/sim-oracle/xp0")
                .replace("{ROOT}", root_str);
        };
        let expand_path = |p: &mut PathBuf| -> Result<()> {
            let mut s = p.to_str().ok_or("invalid path")?.to_string();
            check(!s.is_empty() && !s.contains('\0'), "empty or invalid path")?;
            expand(&mut s);
            *p = root.join(s);
            Ok(())
        };
        for it in &mut plan.items {
            check(
                !it.label.is_empty()
                    && it
                        .label
                        .bytes()
                        .all(|c| c.is_ascii_alphanumeric() || b"_.-".contains(&c))
                    && labels.insert(it.label.to_ascii_lowercase()),
                "invalid or colliding labels",
            )?;
            match &mut it.job {
                Job::Native {
                    runner,
                    scenario,
                    args,
                    expect_sha,
                } => {
                    expand_path(runner)?;
                    expand_path(scenario)?;
                    check(*runner == root.join(RUNNER), "expected checkout barsim_run")?;
                    for arg in args {
                        expand(arg);
                        check(
                            !arg.contains('\0')
                                && (arg == "--recoil-exact"
                                    || arg.starts_with("--scripts=")
                                    || arg.starts_with("--lua=")
                                    || arg.strip_prefix("--threads=").is_some_and(|n| {
                                        !n.is_empty()
                                            && n.bytes().all(|b| b.is_ascii_digit())
                                            && n.parse::<i32>().is_ok()
                                    })),
                            "unsupported native argument",
                        )?;
                    }
                    check(
                        expect_sha.as_ref().is_none_or(|s| hex(s, 64)),
                        "invalid trace SHA-256",
                    )?;
                }
                Job::Godot { godot, frames, .. } => {
                    expand(godot);
                    check(
                        *frames > 0 && (godot == "{GODOT}" || Path::new(godot).is_absolute()),
                        "invalid binding plan",
                    )?;
                }
                Job::Recoil {
                    mode,
                    src,
                    frames,
                    threads,
                    ..
                } => {
                    expand_path(src)?;
                    check(
                        *frames > 0
                            && matches!(mode.as_str(), "live" | "demo")
                            && matches!(threads.as_str(), "1" | "default"),
                        "invalid reference mode, frame count or thread setting",
                    )?;
                }
            }
        }
        Ok(plan)
    }

    pub fn deadline(&self) -> Result<Duration> {
        let d = Duration::try_from_secs_f64(self.deadline_hours.unwrap_or(6.) * 3600.)?;
        check(!d.is_zero(), "invalid load deadline")?;
        Ok(d)
    }
}

#[derive(Default)]
struct Files(BTreeMap<PathBuf, Option<String>>);

impl Files {
    fn add(&mut self, p: &Path) -> Result<String> {
        let hash = file_hash(p)?;
        self.0.insert(p.to_owned(), Some(hash.clone()));
        Ok(hash)
    }

    // Hash the same bytes that determined the remaining input set.
    fn document(&mut self, p: &Path) -> Result<Value> {
        let (data, hash) = json_file(p)?;
        self.0.insert(p.to_owned(), Some(hash));
        Ok(data)
    }

    fn optional(&mut self, p: &Path) -> Result<()> {
        match p.symlink_metadata() {
            Err(e) if e.kind() == io::ErrorKind::NotFound => {
                self.0.insert(p.to_owned(), None);
            }
            Err(e) => return Err(e.into()),
            Ok(_) => {
                self.add(p)?;
            }
        }
        Ok(())
    }

    fn lua_defs(&mut self, base: &Path) -> Result<()> {
        for key in ["constants", "unitdefs", "featuredefs", "weapondefs"] {
            self.add(&base.join(format!("lua_{key}.json")))?;
        }
        Ok(())
    }

    fn scripts(&mut self, folder: &Path, defs: &Path) -> Result<()> {
        self.add(&folder.join("model_pieces.json"))?;
        self.optional(&folder.join("scripts_index.json"))?;
        let data = self.document(defs)?;
        check(
            data["schema"] == "barsim.defs.v1",
            "unsupported script definitions",
        )?;
        let mut keys = BTreeSet::new();
        for unit in data["unitDefs"].as_array().ok_or("expected unitDefs")? {
            check(unit.is_object(), "invalid unit definition")?;
            let Some(value) = unit.get("scriptName") else {
                continue;
            };
            let key = value
                .as_str()
                .ok_or("invalid script key")?
                .replace('\\', "/")
                .to_ascii_lowercase();
            check(key.is_ascii() && !key.contains('\0'), "invalid script key")?;
            if key.ends_with(".cob") {
                check(
                    !key.split('/').any(|s| matches!(s, "" | "." | "..")),
                    "ambiguous COB path",
                )?;
                keys.insert(key);
            }
        }
        for key in keys {
            self.optional(&folder.join(key))?;
        }
        Ok(())
    }

    fn native(&mut self, root: &Path, scenario: &Path, args: &[String]) -> Result<(u32, bool)> {
        let spec = self.document(scenario)?;
        check(
            spec["schema"] == "barsim.scenario.v1",
            "unsupported scenario",
        )?;
        let count: u32 = spec["frames"]
            .as_u64()
            .ok_or("missing frame count")?
            .try_into()?;
        check(
            count > 0 && i32::try_from(count).is_ok(),
            "invalid frame count",
        )?;
        let base = scenario.parent().ok_or("missing scenario parent")?;
        let resolve = |v: &Value| -> Result<PathBuf> {
            let s = v.as_str().ok_or("invalid scenario path")?;
            check(
                !s.is_empty() && !s.contains('\0'),
                "empty or invalid scenario path",
            )?;
            Ok(base.join(s))
        };
        let defs = resolve(&spec["defs"])?;
        // The last CLI occurrence wins. An empty last value restores the scenario.
        let flag = |prefix: &str| {
            args.iter()
                .rev()
                .find_map(|s| s.strip_prefix(prefix))
                .filter(|s| !s.is_empty())
        };
        if let Some(dir) = flag("--scripts=") {
            self.scripts(&root.join(dir), &defs)?;
        } else if let Some(dir) = spec.get("scripts") {
            self.scripts(&resolve(dir)?, &defs)?;
        } else {
            self.add(&defs)?;
        }
        for key in ["combatDefs", "featureDefs", "sensorDefs"] {
            if let Some(v) = spec.get(key) {
                self.add(&resolve(v)?)?;
            }
        }
        let map = spec["map"].as_object().ok_or("invalid terrain")?;
        if !map.contains_key("flat") {
            let source = map
                .get("smf")
                .or_else(|| map.get("heights"))
                .ok_or("missing terrain")?;
            self.add(&resolve(source)?)?;
        }
        for key in ["types", "metal"] {
            if let Some(v) = map.get(key) {
                self.add(&resolve(v)?)?;
            }
        }
        let own = map.contains_key("hardness")
            || map
                .get("terrainTypes")
                .and_then(Value::as_array)
                .is_some_and(|ts| ts.iter().any(|t| t.get("hardness").is_some()));
        if !own {
            if let Some(heights) = map.get("heights") {
                self.optional(&resolve(heights)?.with_file_name("map.json"))?;
            }
        }
        let lua = flag("--lua=").map_or(spec["lua"].is_object(), |s| s != "none");
        if lua {
            let folder = match spec["lua"].get("defs") {
                Some(p) => resolve(p)?,
                None => defs.parent().ok_or("missing defs parent")?.join("lua"),
            };
            self.lua_defs(&folder)?;
        }
        Ok((count, lua))
    }
}

pub fn executable(p: &Path) -> Result<()> {
    check(
        p.is_absolute()
            && p.canonicalize()? == p
            && p.is_file()
            && p.metadata()?.permissions().mode() & 0o111 != 0,
        "expected canonical executable",
    )
}

#[derive(Serialize, Deserialize, Debug, PartialEq)]
#[serde(deny_unknown_fields)]
pub struct Contract {
    pub id: String,
    pub frames: u32,
    pub lua: bool,
    pub player: Option<PathBuf>,
    pub player_sha256: Option<String>,
}

pub fn snapshot(
    root: &Path,
    it: &Item,
    selector: impl FnOnce() -> Result<PathBuf>,
) -> Result<Contract> {
    let mut files = Files::default();
    let mut player = None;
    let mut player_sha256 = None;
    files.add(Path::new("/usr/bin/time"))?;
    let (frames, lua) = match &it.job {
        Job::Native {
            runner,
            scenario,
            args,
            ..
        } => {
            executable(runner)?;
            files.add(runner)?;
            files.native(root, scenario, args)?
        }
        Job::Godot { godot, frames, .. } => {
            let path = selector()?;
            executable(&path)?;
            check(
                godot == "{GODOT}" || path.as_os_str() == godot.as_str(),
                "player differs from Studio selector",
            )?;
            player_sha256 = Some(files.add(&path)?);
            player = Some(path);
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
            ] {
                files.add(&root.join(name))?;
            }
            check(
                files.add(&root.join("godot/barsim.gdextension"))? == DESCRIPTOR,
                "unverified binding library mapping",
            )?;
            let data = root.join("sim/data.nosync");
            files.scripts(&data, &data.join("defs.json"))?;
            files.lua_defs(&data.join("lua"))?;
            for name in [
                "combat_defs.json",
                "feature_defs.json",
                "sensor_defs.json",
                "maps/angel_crossing_1_4/map.json",
                "maps/angel_crossing_1_4/heights.f32",
                "maps/angel_crossing_1_4/metal.f32",
                "maps/angel_crossing_1_4/types.u8",
                "vfs/game/luarules/main.lua",
                "vfs/game/luarules/gadgets.lua",
            ] {
                files.add(&data.join(name))?;
            }
            (*frames, true)
        }
        Job::Recoil { src, frames, .. } => {
            files.add(src)?;
            files.add(&root.join(HERE).join("oracle_run.py"))?;
            files.add(&root.join(HERE).join("xp0_timer.lua"))?;
            files.add(&root.join("sim/oracle/run_oracle.py"))?;
            files.add(
                &root.join("godot/bridge/command_engine_luaui/godot_bridge_widget_config_v1.lua"),
            )?;
            files.add(Path::new("/usr/bin/python3"))?;
            let engine = env::var_os("BARSIM_ORACLE_ENGINE")
                .filter(|s| !s.is_empty())
                .map(PathBuf::from)
                .unwrap_or_else(|| {
                    root.join("tmp/command-engine-2026.06.08-arm64-headless/spring-headless")
                });
            check(engine.is_absolute(), "reference engine must be absolute")?;
            files.add(&engine)?;
            (*frames, false)
        }
    };
    // Never store environment values. Native timing always starts from env_clear().
    let switches: BTreeMap<_, _> = if matches!(it.job, Job::Native { .. }) {
        BTreeMap::new()
    } else {
        env::vars_os()
            .filter_map(|(k, v)| {
                let k = k.to_str()?;
                ["BARSIM_", "GODOT", "COMMAND_", "XP0_"]
                    .iter()
                    .any(|s| k.starts_with(s))
                    .then(|| (k.to_string(), v.as_encoded_bytes().to_vec()))
            })
            .collect()
    };
    Ok(Contract {
        id: digest(&(files.0, switches))?,
        frames,
        lua,
        player,
        player_sha256,
    })
}
