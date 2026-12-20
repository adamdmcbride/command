use super::{read, significant, Frame, Result};
use serde::Deserialize;
use serde_json::Number;
use std::collections::BTreeMap;

const FIELDS: [&str; 26] = [
    "state",
    "wantedHeight",
    "bank",
    "pitch",
    "x",
    "y",
    "z",
    "vx",
    "vy",
    "vz",
    "fx",
    "fy",
    "fz",
    "ux",
    "uy",
    "uz",
    "rx",
    "ry",
    "rz",
    "midx",
    "midy",
    "midz",
    "goalx",
    "goaly",
    "goalz",
    "orders",
];
type Row = [Number; 26];
#[derive(Deserialize)]
struct Sample {
    f: Option<Frame>,
    #[serde(default)]
    av: Vec<Vec<Number>>,
}

fn load(path: &str) -> Result<BTreeMap<Frame, BTreeMap<i64, Row>>> {
    let mut frames = BTreeMap::new();
    read(path, |s: Sample| {
        let Some(f) = s.f else {
            return Ok(());
        };
        let mut rows = BTreeMap::new();
        for mut row in s.av {
            if row.len() != FIELDS.len() + 1 {
                return Err("invalid aircraft row length".into());
            }
            let id = row.remove(0).as_i64().ok_or("invalid aircraft id")?;
            let values: Row = row.try_into().unwrap();
            if values.iter().any(|v| !(value(v) as f32).is_finite()) {
                return Err("aircraft value exceeds float range".into());
            }
            rows.insert(id, values);
        }
        frames.insert(f, rows);
        Ok(())
    })?;
    Ok(frames)
}

fn value(n: &Number) -> f64 {
    n.as_f64().unwrap()
}

#[derive(Default)]
struct Report {
    compared: usize,
    differing: usize,
    only_native: Option<Frame>,
    only_oracle: Option<Frame>,
    first: Option<(Frame, Vec<usize>, Row, Row)>,
    worst: [(f64, Frame); 26],
    order: Vec<usize>,
}

impl Report {
    fn add(&mut self, f: Frame, n: &Row, o: &Row) {
        self.compared += 1;
        let mut changed = vec![];
        let mut differs = false;
        for i in 0..FIELDS.len() {
            // The widget cannot inspect enemy controls.
            if value(&o[0]) < 0.0 && matches!(i,0..=3|22..=25) {
                continue;
            }
            let a = value(&n[i]) as f32 as f64;
            let b = value(&o[i]);
            let d = (a - b as f32 as f64).abs();
            if d == 0.0 || (b.abs() < 1.0 && (d <= 5e-10 || format!("{a:.9}") == format!("{b:.9}")))
            {
                continue;
            }
            differs = true;
            if self.first.is_none() {
                changed.push(i);
            }
            if self.worst[i].0 == 0.0 {
                self.order.push(i);
            }
            if d > self.worst[i].0 {
                self.worst[i] = (d, f);
            }
        }
        if !changed.is_empty() {
            self.first = Some((f, changed, n.clone(), o.clone()));
        }
        self.differing += usize::from(differs);
    }

    fn print(&self, id: i64, verbose: bool) -> usize {
        print!(
            "aircraft {id}: {} frames, {} differ",
            self.compared, self.differing
        );
        if let Some((f, idx, _, _)) = &self.first {
            let names = idx
                .iter()
                .map(|&i| format!("'{}'", FIELDS[i]))
                .collect::<Vec<_>>()
                .join(", ");
            print!(", first on frame {f}: [{names}]");
        }
        if let Some(f) = self.only_native {
            print!("; only native from {f}");
        }
        if let Some(f) = self.only_oracle {
            print!("; only oracle from {f}");
        }
        println!();
        if let Some((_, idx, n, o)) = &self.first {
            if verbose {
                let show = |row: &Row| {
                    idx.iter()
                        .map(|&i| row[i].to_string())
                        .collect::<Vec<_>>()
                        .join(", ")
                };
                println!("   native [{}] \n   oracle [{}]", show(n), show(o));
            }
            let worst = self
                .order
                .iter()
                .map(|&i| {
                    let (d, f) = self.worst[i];
                    format!("{} {}@{f}", FIELDS[i], significant(d, 4))
                })
                .collect::<Vec<_>>();
            println!("   worst: {}", worst.join(", "));
        }
        self.differing
            + usize::from(self.only_native.is_some())
            + usize::from(self.only_oracle.is_some())
    }
}

pub fn compare(native: &str, oracle: &str, shift: Frame, verbose: bool) -> Result<bool> {
    let n = load(native)?;
    let o = load(oracle)?;
    let mut reports = BTreeMap::<_, Report>::new();
    for &id in n.values().chain(o.values()).flat_map(|rows| rows.keys()) {
        reports.entry(id).or_default();
    }
    let mut seen = false;
    for (f, rows) in n {
        let Some(other) = o.get(&f.checked_add(shift).ok_or("frame overflow")?) else {
            continue;
        };
        seen |= !rows.is_empty() || !other.is_empty();
        for (id, row) in &rows {
            let r = reports.get_mut(id).unwrap();
            if let Some(b) = other.get(id) {
                r.add(f, row, b);
            } else {
                r.only_native.get_or_insert(f);
            }
        }
        for id in other.keys() {
            if !rows.contains_key(id) {
                reports.get_mut(id).unwrap().only_oracle.get_or_insert(f);
            }
        }
    }
    if !seen {
        return Err("no aligned aircraft samples".into());
    }
    let bad: usize = reports.iter().map(|(&id, r)| r.print(id, verbose)).sum();
    if bad == 0 {
        println!("AIR_EQUAL");
    } else {
        println!("AIR_DIFFERS {bad}");
    }
    Ok(bad == 0)
}
