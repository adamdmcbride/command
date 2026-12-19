use super::*;
use evidence::{binding, native, reference};

fn resources(text: &str) -> (Option<f64>, Option<f64>, f64) {
    let mut rss = None;
    let mut real = None;
    let mut cpu = 0.;
    for line in text.lines() {
        let parts: Vec<_> = line.split_whitespace().collect();
        match parts.as_slice() {
            [size, "maximum", "resident", "set", "size"] => {
                rss = size.parse::<u64>().ok().map(|v| v as f64 / 1048576.)
            }
            [r, "real", u, "user", s, "sys"] => {
                if let (Ok(wall), Ok(user), Ok(system)) =
                    (r.parse::<f64>(), u.parse::<f64>(), s.parse::<f64>())
                {
                    real = Some(wall);
                    cpu = user + system;
                }
            }
            _ => (),
        }
    }
    (rss, real, cpu)
}

fn distribution(mut row: Value, mut times: Vec<f64>) -> Result<Value> {
    check(!times.is_empty(), "no frames in stats window")?;
    times.sort_unstable_by(f64::total_cmp);
    let n = times.len();
    let total: f64 = times.iter().sum();
    row["frames"] = json!(n);
    row["total_s"] = json!(total / 1000.);
    row["mean"] = json!(total / n as f64);
    for (name, q) in [("p50", 50), ("p95", 95), ("p99", 99), ("max", 100)] {
        row[name] = json!(times[q * (n - 1) / 100]);
    }
    Ok(row)
}

fn table(rows: &[Value], plan: &Plan) -> Result<String> {
    use std::fmt::Write as _;
    let mut output = String::from("| run | n | frames | sim time s (median) | mean ms | p50 | p95 | p99 | worst | peak RSS MB | process wall s | load 1-min per run (start/max/end) |\n| --- | --- | --- | --- | --- | --- | --- | --- | --- | --- | --- | --- |\n");
    for it in &plan.items {
        for label in [format!("{} (Sim block)", it.label), it.label.clone()] {
            let group: Vec<_> = rows.iter().filter(|r| r["label"] == label).collect();
            if group.is_empty() {
                continue;
            }
            let sorted = |key: &str| {
                let mut vs: Vec<_> = group.iter().filter_map(|r| r[key].as_f64()).collect();
                vs.sort_unstable_by(f64::total_cmp);
                vs
            };
            let median = |key: &str| {
                let v = sorted(key);
                if v.is_empty() {
                    return f64::NAN;
                }
                (v[v.len() / 2] + v[(v.len() - 1) / 2]) * 0.5
            };
            let mut loads = Vec::new();
            for row in &group {
                let first = row["load_start"].as_f64().ok_or("invalid load")?;
                let end = row["load_end"].as_f64().ok_or("invalid load")?;
                let max = row["loads"]
                    .as_array()
                    .ok_or("missing loads")?
                    .iter()
                    .filter_map(Value::as_f64)
                    .max_by(f64::total_cmp)
                    .ok_or("invalid loads")?;
                loads.push(format!("{first:.0}/{max:.0}/{end:.0}"));
            }
            let totals = sorted("total_s");
            writeln!(output,"| {label} | {} | {} | {:.2} ({:.2}-{:.2}) | {:.3} | {:.3} | {:.3} | {:.3} | {:.2} | {:.0} | {:.1} | {} |",
                group.len(),group[0]["frames"],median("total_s"),totals[0],totals[totals.len()-1],median("mean"),
                median("p50"),median("p95"),median("p99"),median("max"),median("rss_mb"),median("proc_real"),loads.join("; "))?;
        }
    }
    Ok(output)
}

pub fn summarize(out: &Path, from: u32) -> Result<()> {
    let out = out.canonicalize()?;
    let lock = File::open(&out)?;
    lock.try_lock()?;
    let manifest: Manifest = serde_json::from_value(json_file(&out.join("manifest.json"))?.0)?;
    check(
        manifest.format == FORMAT && manifest.out == out && manifest.root.is_absolute(),
        "wrong output or schema",
    )?;
    let plan = Plan::parse(&manifest.plan, &manifest.root)?;
    check(
        manifest.items.len() == plan.items.len()
            && json_file(&out.join("complete.json"))?.0 == completion(&out, &manifest)?,
        "incomplete or modified series",
    )?;
    verify(&out, &manifest, &plan, false)?;
    let mut rows = Vec::new();
    for (pos, line) in fs::read_to_string(out.join("results.jsonl"))?
        .lines()
        .enumerate()
    {
        let mut rec: Value = serde_json::from_str(line)?;
        let i = pos % plan.items.len();
        let it = &plan.items[i];
        let frames = manifest.items[i].frames;
        let d = it.directory(&out, (pos / plan.items.len()) as u32);
        let battle = it.label.contains("battle");
        let mut lo = from;
        let mut stop = None;
        let (samples, log) = match it.job {
            Job::Native { .. } => {
                if battle {
                    stop = Some(990);
                }
                (native(&d, frames)?, "run.log")
            }
            Job::Godot { .. } => (binding(&d, frames)?.2, "run.log"),
            Job::Recoil { .. } => {
                // Scenario frame zero follows 121 engine setup frames.
                if battle {
                    lo = lo.checked_add(121).ok_or("invalid first frame")?;
                }
                (reference(&d, frames)?, "time.txt")
            }
        };
        let mut times = Vec::new();
        let mut sim = Vec::new();
        let mut cpu = 0.;
        for sample in samples {
            if sample.frame < lo || stop.is_some_and(|end| sample.frame >= end) {
                continue;
            }
            times.push(sample.ms);
            if let Some((process, block)) = sample.reference {
                cpu += process;
                sim.push(block);
            }
        }
        if !sim.is_empty() {
            let block = json!({"label":format!("{} (Sim block)",it.label),"round":rec["round"],
                "load_start":rec["load_start"],"loads":rec["loads"],"load_end":rec["load_end"],
                "rss_mb":null,"proc_real":null,"proc_cpu":null});
            rows.push(distribution(block, sim)?);
            rec["cpu_ms_total"] = json!(cpu);
        }
        let (rss, real, process) = resources(&fs::read_to_string(d.join(log))?);
        rec["rss_mb"] = json!(rss);
        rec["proc_real"] = json!(real);
        rec["proc_cpu"] = json!(process);
        rows.push(distribution(rec, times)?);
    }
    let text = table(&rows, &plan)?;
    let result = out.join(format!("stats-from{from}.json"));
    if regular(&result)? {
        check(
            json_file(&result)?.0 == Value::Array(rows),
            "preserve conflicting prior statistics",
        )?;
    } else {
        write_new(&result, &rows)?;
    }
    print!("{text}");
    Ok(())
}
