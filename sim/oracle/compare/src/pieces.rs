use super::{read, significant, Frame, Result};
use serde::{Deserialize, Serialize};
use std::collections::{BTreeMap, BTreeSet};

#[derive(Deserialize, Default)]
struct Info {
    script: Option<String>,
    #[serde(default)]
    names: Vec<String>,
}

#[derive(Deserialize)]
struct Sample {
    f: Option<Frame>,
    pieces: Option<Vec<Info>>,
    #[serde(default)]
    u: Vec<Vec<f64>>,
    #[serde(default)]
    pc: Vec<(usize, Vec<f64>)>,
}

struct Pose {
    positions: BTreeMap<usize, [f64; 3]>,
    matrices: BTreeMap<usize, Vec<f64>>,
}

type Frames = BTreeMap<Frame, Pose>;

fn load(path: &str) -> Result<(Vec<Info>, Frames)> {
    let mut info = vec![];
    let mut frames = Frames::new();
    read(path, |s: Sample| {
        let Some(f) = s.f else {
            info = s.pieces.unwrap_or_default();
            return Ok(());
        };
        let mut positions = BTreeMap::new();
        for u in s.u {
            if u.len() < 6 || u[0] < 0.0 || u[0].fract() != 0.0 {
                return Err("invalid unit position".into());
            }
            positions.insert(u[0] as usize, [u[3], u[4], u[5]]);
        }
        frames.insert(
            f,
            Pose {
                positions,
                matrices: s.pc.into_iter().collect(),
            },
        );
        Ok(())
    })?;
    Ok((info, frames))
}

fn error(a: &[f64], b: &[f64]) -> f64 {
    a.iter()
        .zip(b)
        .map(|(x, y)| (x - y).abs())
        .fold(0.0, f64::max)
}

// Choose a clock before looking at the matrices being tested.
fn alignment(n: &Frames, o: &Frames, shift: Frame) -> f64 {
    let mut worst = None;
    for (f, a) in n {
        let Some(b) = f.checked_add(shift).and_then(|at| o.get(&at)) else {
            continue;
        };
        for (id, p) in &a.positions {
            if let Some(q) = b.positions.get(id) {
                worst = Some(error(p, q).max(worst.unwrap_or(0.0)));
            }
        }
    }
    worst.unwrap_or(f64::INFINITY)
}

#[derive(Serialize)]
struct Divergence {
    frame: Frame,
    piece: String,
    rot: f64,
    pos: f64,
}

type Location = Option<(Frame, String)>;

#[derive(Default, Serialize)]
struct Unit {
    script: Option<String>,
    pieces: Option<usize>,
    frames: usize,
    worst_rot: f64,
    worst_rot_at: Location,
    worst_pos: f64,
    worst_pos_at: Location,
    first_divergence: Option<Divergence>,
    frames_over_threshold: usize,
    problem: Option<String>,
}

impl Unit {
    fn add(&mut self, f: Frame, a: &[f64], b: &[f64], info: &Info, threshold: f64) {
        if a.is_empty() || a.len() != b.len() || !a.len().is_multiple_of(12) {
            self.problem = Some(format!(
                "piece counts differ: native {}, oracle {}",
                a.len() / 12,
                b.len() / 12
            ));
            return;
        }
        self.pieces = Some(a.len() / 12);
        self.frames += 1;
        let mut over = false;
        for (index, (p, q)) in a.chunks_exact(12).zip(b.chunks_exact(12)).enumerate() {
            let name = || {
                info.names
                    .get(index)
                    .cloned()
                    .unwrap_or_else(|| index.to_string())
            };
            let rot = error(&p[..9], &q[..9]);
            let pos = error(&p[9..], &q[9..]);
            if rot > self.worst_rot {
                self.worst_rot = rot;
                self.worst_rot_at = Some((f, name()));
            }
            if pos > self.worst_pos {
                self.worst_pos = pos;
                self.worst_pos_at = Some((f, name()));
            }
            if rot > threshold || pos > threshold {
                over = true;
                self.first_divergence.get_or_insert_with(|| Divergence {
                    frame: f,
                    piece: name(),
                    rot,
                    pos,
                });
            }
        }
        self.frames_over_threshold += usize::from(over);
    }

    fn print(&self, id: usize) {
        let loc = |at: &Location| {
            at.as_ref()
                .map(|(f, name)| format!("[{f}, '{name}']"))
                .unwrap_or_else(|| "None".into())
        };
        let small = |x| significant(x, 3);
        print!("unit {id} ({}): ", self.script.as_deref().unwrap_or("None"));
        if let Some(problem) = &self.problem {
            println!("{problem}");
            return;
        }
        print!(
            "{} pieces, {} frames, worst rotation entry {} at {}, worst position {} elmos at {}",
            self.pieces.unwrap(),
            self.frames,
            small(self.worst_rot),
            loc(&self.worst_rot_at),
            small(self.worst_pos),
            loc(&self.worst_pos_at)
        );
        if let Some(d) = &self.first_divergence {
            println!("; FIRST DIVERGENCE frame {} piece {} (rot {}, pos {}), {} frames over the threshold",d.frame,d.piece,small(d.rot),small(d.pos),self.frames_over_threshold);
        } else {
            println!("; no divergence");
        }
    }
}

pub fn compare(
    native: &str,
    oracle: &str,
    shift: Option<Frame>,
    threshold: f64,
    json: bool,
) -> Result<bool> {
    let (_, n) = load(native)?;
    let (info, o) = load(oracle)?;
    let shift = shift.unwrap_or_else(|| {
        (0..=2)
            .map(|s| (s, alignment(&n, &o, s)))
            .min_by(|a, b| a.1.total_cmp(&b.1))
            .unwrap()
            .0
    });
    let mut units = BTreeMap::new();
    let unknown = Info::default();
    for (f, a) in n {
        let Some(b) = o.get(&f.checked_add(shift).ok_or("frame overflow")?) else {
            continue;
        };
        for id in a
            .matrices
            .keys()
            .chain(b.matrices.keys())
            .copied()
            .collect::<BTreeSet<_>>()
        {
            let model = info.get(id).unwrap_or(&unknown);
            let unit = units.entry(id).or_insert_with(|| Unit {
                script: model.script.clone(),
                ..Unit::default()
            });
            match (a.matrices.get(&id), b.matrices.get(&id)) {
                (Some(x), Some(y)) => unit.add(f, x, y, model, threshold),
                (None, _) => unit.problem = Some("missing in the native trace".into()),
                (_, None) => unit.problem = Some("missing in the oracle trace".into()),
            }
        }
    }
    let pass = !units.is_empty()
        && units
            .values()
            .all(|u| u.problem.is_none() && u.first_divergence.is_none() && u.frames > 0);
    if json {
        println!(
            "{}",
            serde_json::json!({"shift":shift,"threshold":threshold,"units":units})
        );
    } else {
        println!(
            "shift {shift} (oracle frame = native frame + shift), threshold {}",
            significant(threshold, 6)
        );
        if units.is_empty() {
            println!(
                "no piece records in common: was the scenario recorded with \"pieces\": true?"
            );
        }
        for (id, u) in units {
            u.print(id);
        }
        println!("{}", if pass { "PIECES_PASS" } else { "PIECES_FAIL" });
    }
    Ok(pass)
}
