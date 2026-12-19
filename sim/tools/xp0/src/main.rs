//! macOS XP-0 measurement and offline summaries. One private output per plan.
mod evidence;
#[path = "../../../../studio/engine/host/src/input.rs"]
mod input;
mod inputs;
mod stats;
#[cfg(test)]
mod tests;

use inputs::{Contract, Item, Job, Plan};
use serde::{Deserialize, Serialize};
use serde_json::{json, Value};
use sha2::{Digest, Sha256};
use std::{
    env,
    fs::{self, File, OpenOptions},
    io::{self, Write},
    path::{Path, PathBuf},
    process::{Command, Stdio},
    thread,
    time::{Duration, Instant, SystemTime, UNIX_EPOCH},
};

type Result<T> = std::result::Result<T, Box<dyn std::error::Error>>;
const HERE: &str = "sim/tools/xp0";
const FORMAT: &str = "command.xp0.1";

fn check(ok: bool, message: &str) -> Result<()> {
    if ok {
        Ok(())
    } else {
        Err(message.into())
    }
}

fn digest(value: &impl Serialize) -> Result<String> {
    Ok(format!("{:x}", Sha256::digest(serde_json::to_vec(value)?)))
}

fn json_file(path: &Path) -> Result<(Value, String)> {
    let data = fs::read(path).map_err(|e| format!("{}: {e}", path.display()))?;
    Ok((
        serde_json::from_slice::<input::Unique>(&data)?.0,
        format!("{:x}", Sha256::digest(data)),
    ))
}

fn file_hash(path: &Path) -> Result<String> {
    let mut file = File::open(path).map_err(|e| format!("{}: {e}", path.display()))?;
    check(file.metadata()?.is_file(), "non-file input")?;
    let mut sum = Sha256::new();
    io::copy(&mut file, &mut sum)?;
    Ok(format!("{:x}", sum.finalize()))
}

fn clock() -> String {
    let t = SystemTime::now()
        .duration_since(UNIX_EPOCH)
        .unwrap_or_default()
        .as_secs();
    format!("{:02}:{:02}:{:02}", t / 3600 % 24, t / 60 % 60, t % 60)
}

fn write_new(path: &Path, value: &impl Serialize) -> Result<()> {
    let mut f = File::create_new(path)?;
    serde_json::to_writer(&mut f, value)?;
    writeln!(f)?;
    f.sync_all()?;
    Ok(())
}

fn regular(path: &Path) -> Result<bool> {
    match path.symlink_metadata() {
        Ok(meta) if meta.is_file() => Ok(true),
        Ok(_) => Err(format!("expected regular file {}", path.display()).into()),
        Err(e) if e.kind() == io::ErrorKind::NotFound => Ok(false),
        Err(e) => Err(e.into()),
    }
}

fn selected_path(success: bool, stdout: &[u8]) -> Result<PathBuf> {
    let output = std::str::from_utf8(stdout)?;
    let path = output.strip_suffix('\n').unwrap_or(output);
    check(
        success && !path.contains(['\n', '\r', '\0']) && Path::new(path).is_absolute(),
        "verified Studio selector failed",
    )?;
    Ok(PathBuf::from(path))
}

fn native_environment(cmd: &mut Command, d: &Path) {
    cmd.env_clear()
        .env("PATH", "/usr/bin:/bin")
        .env("LC_ALL", "C")
        .env("TZ", "UTC")
        .env("HOME", d)
        .env("BARSIM_PERF_BLOCK", "1");
}

fn command(root: &Path, d: &Path, item: &Item, identity: &Contract) -> Result<Command> {
    let here = root.join(HERE);
    let mut cmd = Command::new("/usr/bin/time");
    cmd.arg("-l");
    match &item.job {
        Job::Native {
            runner,
            scenario,
            args,
            ..
        } => {
            native_environment(&mut cmd, d);
            cmd.arg(runner)
                .arg(scenario)
                .arg(d.join("trace.jsonl"))
                .arg("--perf")
                .args(args);
        }
        Job::Godot { seed, frames, .. } => {
            cmd.env("HOME", d.join("home"))
                .arg(identity.player.as_ref().ok_or("missing player")?)
                .args(["--headless", "--path"])
                .arg(root.join("godot"))
                .arg("--script")
                .arg(here.join("binding_bench.gd"))
                .args(["--", "--frames"])
                .arg(frames.to_string())
                .arg("--seed")
                .arg(seed.unwrap_or(2).to_string())
                .arg("--out")
                .arg(d.join("frames.txt"));
        }
        Job::Recoil {
            mode,
            src,
            frames,
            threads,
            demo,
        } => {
            // The existing oracle helper owns the shared engine lock and /usr/bin/time.
            cmd = Command::new("/usr/bin/python3");
            cmd.arg(here.join("oracle_run.py"))
                .arg(d)
                .arg(mode)
                .arg(src)
                .arg(frames.to_string())
                .arg(threads);
            if *demo {
                cmd.arg("--demo");
            }
        }
    }
    cmd.current_dir(root).stdin(Stdio::null());
    Ok(cmd)
}

trait Host {
    fn identify(&self, root: &Path, item: &Item) -> Result<Contract>;
    fn load(&self) -> Result<f64>;
    fn execute(&self, cmd: Command, d: &Path, item: &Item) -> Result<i32>;
}

struct Darwin;
impl Host for Darwin {
    fn identify(&self, root: &Path, item: &Item) -> Result<Contract> {
        let mut contract = inputs::snapshot(root, item, || {
            let result = Command::new(root.join("scripts/godot-bin.sh"))
                .current_dir(root)
                .stderr(Stdio::inherit())
                .output()?;
            selected_path(result.status.success(), &result.stdout)
        })?;
        if contract.player.is_some() {
            // The selected launcher may delegate to another approved profile.
            // Rebinding the inventory must invalidate a same-path comparison.
            let home = env::var_os("HOME").ok_or("missing HOME for Studio receipt")?;
            let receipt = PathBuf::from(home).join(".local/share/command/studio48/active.json");
            contract.id = digest(&(&contract.id, file_hash(&receipt)?))?;
        }
        Ok(contract)
    }
    fn load(&self) -> Result<f64> {
        let out = Command::new("/usr/bin/uptime")
            .env("LC_ALL", "C")
            .output()?;
        check(out.status.success(), "uptime failed")?;
        let s = std::str::from_utf8(&out.stdout)?;
        let (_, tail) = s
            .rsplit_once("load averages:")
            .or_else(|| s.rsplit_once("load average:"))
            .ok_or("missing load averages")?;
        let load = tail
            .split_whitespace()
            .next()
            .ok_or("empty uptime")?
            .trim_end_matches(',')
            .parse::<f64>()?;
        check(load.is_finite() && load >= 0., "invalid load")?;
        Ok(load)
    }
    fn execute(&self, mut cmd: Command, d: &Path, item: &Item) -> Result<i32> {
        if matches!(item.job, Job::Recoil { .. }) {
            let output = cmd.stderr(Stdio::inherit()).output()?;
            fs::write(d.join("driver.log"), output.stdout)?;
            return output
                .status
                .code()
                .ok_or_else(|| "oracle driver terminated".into());
        }
        fs::create_dir(d)?;
        if matches!(item.job, Job::Godot { .. }) {
            fs::create_dir_all(d.join("home/Library/Caches"))?;
        }
        let log = File::create_new(d.join("run.log"))?;
        let status = cmd.stdout(log.try_clone()?).stderr(log).status()?;
        if matches!(item.job, Job::Godot { .. }) && status.success() {
            fs::remove_dir_all(d.join("home"))?;
        }
        status.code().ok_or_else(|| "timer terminated".into())
    }
}

#[derive(Serialize, Deserialize, PartialEq)]
#[serde(deny_unknown_fields)]
struct Manifest {
    format: String,
    root: PathBuf,
    out: PathBuf,
    tool: String,
    plan: Value,
    items: Vec<Contract>,
}

impl Manifest {
    fn prepare(
        host: &impl Host,
        root: &Path,
        out: &Path,
        raw: &Value,
        plan: &Plan,
    ) -> Result<Self> {
        Ok(Self {
            format: FORMAT.to_owned(),
            root: root.to_owned(),
            out: out.to_owned(),
            tool: file_hash(&env::current_exe()?)?,
            plan: raw.clone(),
            items: plan
                .items
                .iter()
                .map(|it| host.identify(root, it))
                .collect::<Result<_>>()?,
        })
    }
    fn check_job(&self, host: &impl Host, plan: &Plan, index: usize) -> Result<()> {
        check(
            host.identify(&self.root, &plan.items[index])? == self.items[index],
            "benchmark input changed",
        )
    }
}

// Match every existing result to exactly one position. Completion is a separate
// read-only check so stats can inspect a successful Lua run without reusing it.
fn verify(out: &Path, manifest: &Manifest, plan: &Plan, resume: bool) -> Result<usize> {
    let plan_id = digest(manifest)?;
    let path = out.join("results.jsonl");
    let rows = if regular(&path)? {
        fs::read_to_string(&path)?
    } else {
        String::new()
    };
    check(rows.is_empty() || rows.ends_with('\n'), "truncated result")?;
    let count = rows.lines().count();
    let total = plan
        .items
        .len()
        .checked_mul(plan.rounds as usize)
        .ok_or("oversized plan")?;
    check(
        count <= total && (resume || count == total),
        "unexpected result count",
    )?;
    let mut expected = std::collections::BTreeSet::new();
    for (position, line) in rows.lines().enumerate() {
        let i = position % plan.items.len();
        let item = &plan.items[i];
        let round = (position / plan.items.len()) as u32;
        let directory = item.directory(out, round);
        check(directory.symlink_metadata()?.is_dir(), "missing job output")?;
        expected.insert(directory.clone());
        let record = serde_json::from_str::<input::Unique>(line)?.0;
        check(
            record["plan_id"] == plan_id
                && record["round"].as_u64() == Some(round as u64)
                && record["label"] == item.label
                && record["kind"] == item.kind()
                && record["item_id"] == manifest.items[i].id
                && record["exit"].as_i64() == Some(0),
            "failed or out-of-order result",
        )?;
        let proof = evidence::inspect(&directory, item, &manifest.items[i], &record, resume)?;
        check(record["evidence"] == proof, "changed evidence")?;
    }
    for e in fs::read_dir(out)? {
        let e = e?;
        let name = e
            .file_name()
            .into_string()
            .map_err(|_| "invalid filename")?;
        if !expected.contains(&e.path()) {
            check(
                e.file_type()?.is_file()
                    && (matches!(
                        name.as_str(),
                        "manifest.json" | "measure.log" | "results.jsonl" | "complete.json"
                    ) || (name.starts_with("stats-from") && name.ends_with(".json"))),
                "unclaimed job output",
            )?;
        }
    }
    Ok(count)
}

fn log(out: &Path, msg: &str) -> Result<()> {
    let mut f = OpenOptions::new()
        .create(true)
        .append(true)
        .open(out.join("measure.log"))?;
    writeln!(f, "{} {msg}", clock())?;
    Ok(())
}

fn completion(out: &Path, manifest: &Manifest) -> Result<Value> {
    Ok(json!({"plan_id":digest(manifest)?,"results_sha256":file_hash(&out.join("results.jsonl"))?}))
}

fn measure(host: &impl Host, root: &Path, path: &Path, destination: &Path) -> Result<()> {
    let (raw, _) = json_file(path)?;
    let plan = Plan::parse(&raw, root)?;
    fs::create_dir_all(destination)?;
    let out = destination.canonicalize()?;
    let lock = File::open(&out)?;
    lock.try_lock()?;
    let manifest = Manifest::prepare(host, root, &out, &raw, &plan)?;
    let index = out.join("manifest.json");
    if regular(&index)? {
        check(
            serde_json::from_value::<Manifest>(json_file(&index)?.0)? == manifest,
            "plan or input drift",
        )?;
    } else {
        check(
            fs::read_dir(&out)?.next().is_none(),
            "expected fresh output, preserve historical runs",
        )?;
        write_new(&index, &manifest)?;
    }
    let plan_id = digest(&manifest)?;
    let count = verify(&out, &manifest, &plan, true)?;
    let end = out.join("complete.json");
    if regular(&end)? {
        check(
            count == plan.items.len() * plan.rounds as usize
                && json_file(&end)?.0 == completion(&out, &manifest)?,
            "completion does not match results",
        )?;
        return Ok(());
    }
    let start = Instant::now();
    let deadline = plan.deadline()?;
    let results = out.join("results.jsonl");
    for position in count..plan.items.len() * plan.rounds as usize {
        let i = position % plan.items.len();
        let it = &plan.items[i];
        let id = &manifest.items[i];
        let round = (position / plan.items.len()) as u32;
        let d = it.directory(&out, round);
        let load = loop {
            let load = host.load()?;
            if load < 40.0 {
                break load;
            }
            if start.elapsed() >= deadline {
                log(&out, "DEADLINE")?;
                return Err(
                    io::Error::new(io::ErrorKind::TimedOut, "load deadline exceeded").into(),
                );
            }
            thread::sleep(Duration::from_secs(10));
        };
        manifest.check_job(host, &plan, i)?;
        check(
            matches!(d.symlink_metadata(), Err(e) if e.kind() == io::ErrorKind::NotFound),
            "unclaimed job output",
        )?;
        log(&out, &format!("start {} r{round} load={load}", it.label))?;
        // A helper that fails before even creating a job directory must also
        // leave an unambiguous incomplete attempt on disk.
        let pending = out.join("incomplete");
        write_new(&pending, &position)?;
        let mut row = json!({"label":it.label,"kind":it.kind(),"round":round,"plan_id":plan_id,
            "item_id":id.id,"load_start":load,"t":clock()});
        let cmd = command(root, &d, it, id)?;
        let t0 = Instant::now();
        let exit = host.execute(cmd, &d, it)?;
        row["wall"] = json!(t0.elapsed().as_secs_f64());
        row["exit"] = json!(exit);
        log(&out, &format!("exit {} r{round} {exit}", it.label))?;
        check(exit == 0, "failed benchmark process")?;
        let finish = host.load()?;
        row["loads"] = json!([load, finish]);
        row["load_end"] = json!(host.load()?);
        manifest.check_job(host, &plan, i)?;
        evidence::collect(&d, it, id, &mut row)?;
        row["evidence"] = json!(evidence::inspect(&d, it, id, &row, false)?);
        let mut f = OpenOptions::new()
            .create(true)
            .append(true)
            .open(&results)?;
        writeln!(f, "{row}")?;
        f.sync_all()?;
        if matches!(it.job, Job::Native { .. }) {
            fs::remove_file(d.join("trace.jsonl"))?;
        }
        fs::remove_file(pending)?;
        log(
            &out,
            &format!("done {} r{round} load_end={}", it.label, row["load_end"]),
        )?;
    }
    check(
        raw == json_file(path)?.0
            && manifest == Manifest::prepare(host, root, &out, &raw, &plan)?
            && manifest == serde_json::from_value(json_file(&index)?.0)?,
        "input changed before completion",
    )?;
    verify(&out, &manifest, &plan, false)?;
    write_new(&end, &completion(&out, &manifest)?)?;
    log(&out, "ALL_DONE")
}

fn main() {
    let args: Vec<_> = env::args().skip(1).collect();
    let result = (|| -> Result<()> {
        let root = Path::new(env!("CARGO_MANIFEST_DIR"))
            .ancestors()
            .nth(3)
            .ok_or("missing checkout")?
            .canonicalize()?;
        match args.as_slice() {
            [mode, out] if mode == "stats" => stats::summarize(Path::new(out), 30),
            [mode, out, from] if mode == "stats" => stats::summarize(Path::new(out), from.parse()?),
            [plan, out] => {
                check(
                    cfg!(target_os = "macos"),
                    "XP-0 measurement requires macOS /usr/bin/time -l",
                )?;
                measure(&Darwin, &root, Path::new(plan), Path::new(out))
            }
            _ => Err("usage: xp0 PLAN.json OUTDIR | xp0 stats OUTDIR [FROM]".into()),
        }
    })();
    if let Err(e) = result {
        eprintln!("XP0: {e}");
        let timed_out = e
            .downcast_ref::<io::Error>()
            .is_some_and(|e| e.kind() == io::ErrorKind::TimedOut);
        std::process::exit(if timed_out { 3 } else { 1 });
    }
}
