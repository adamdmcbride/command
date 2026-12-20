use super::{read, Frame, Result};
use serde::Deserialize;
use serde_json::json;
use std::{
    collections::{BTreeMap, BTreeSet},
    rc::Rc,
};

const EVENTS: [&str; 7] = [
    "UnitEnteredLos",
    "UnitLeftLos",
    "UnitEnteredRadar",
    "UnitLeftRadar",
    "UnitCloaked",
    "UnitDecloaked",
    "UnitSeismicPing",
];
type Event = (Frame, usize, i64, i64);
type Grid = BTreeMap<i64, Rc<str>>;

#[derive(Deserialize, Default)]
#[serde(default)]
struct Sample {
    f: Option<Frame>,
    la: Option<Vec<i64>>,
    lu: Option<Vec<Vec<f64>>>,
    lr: Vec<f64>,
    lg: Vec<(i64, String)>,
    le: Vec<[i64; 3]>,
}

struct State {
    units: Vec<Vec<f64>>,
    index: BTreeMap<i64, usize>,
    radar: Vec<f64>,
    grid: Grid,
    events: Vec<[i64; 3]>,
}
#[derive(Default)]
struct Trace {
    teams: Vec<i64>,
    frames: BTreeMap<Frame, State>,
}

fn load(path: &str) -> Result<Trace> {
    let mut trace = Trace::default();
    let mut grid = Grid::new();
    read(path, |s: Sample| {
        let (Some(f), Some(units)) = (s.f, s.lu) else {
            return Ok(());
        };
        if let Some(teams) = s.la {
            trace.teams = teams;
        }
        for (ally, digits) in s.lg {
            if !digits.bytes().all(|c| c.is_ascii_hexdigit()) {
                return Err("invalid visibility grid".into());
            }
            grid.insert(ally, digits.into());
        }
        let mut index = BTreeMap::new();
        for (i, row) in units.iter().enumerate() {
            if row.len() < 5 + trace.teams.len()
                || row[0].fract() != 0.0
                || row[5..].iter().any(|x| x.fract() != 0.0)
            {
                return Err("invalid line-of-sight unit row".into());
            }
            if index.insert(row[0] as i64, i).is_some() {
                return Err("duplicate line-of-sight unit".into());
            }
        }
        if s.le.iter().any(|e| e[0] as usize >= EVENTS.len()) {
            return Err("unknown visibility event".into());
        }
        trace.frames.insert(
            f,
            State {
                units,
                index,
                radar: s.lr,
                grid: grid.clone(),
                events: s.le,
            },
        );
        Ok(())
    })?;
    if trace.frames.is_empty() {
        return Err(format!("no line-of-sight rows in {path}").into());
    }
    Ok(trace)
}

#[derive(Default)]
struct Diff {
    count: usize,
    first: Option<Frame>,
}
impl Diff {
    fn add(&mut self, f: Frame) {
        self.count += 1;
        self.first.get_or_insert(f);
    }
    fn when(&self) -> String {
        self.first
            .map(|f| format!(", first at frame {f}"))
            .unwrap_or_default()
    }
}

#[derive(Default)]
struct Report {
    shift: Frame,
    frames: usize,
    teams: Vec<i64>,
    rows: usize,
    unit_diff: usize,
    states: usize,
    masks: Diff,
    cloaks: Diff,
    errors: Diff,
    radar: usize,
    radar_diff: usize,
    grids: usize,
    grid_diff: Diff,
    points: usize,
    point_diff: usize,
    bits: BTreeMap<u8, usize>,
    examples: Vec<(Frame, i64, i64, i64, i64)>,
    events: [Vec<Event>; 2],
}

fn measure(n: &Trace, o: &Trace, shift: Frame, show: usize) -> Result<Report> {
    let mut r = Report {
        shift,
        ..Report::default()
    };
    let mut columns = vec![];
    for (i, &team) in n.teams.iter().enumerate() {
        if let Some(j) = o.teams.iter().position(|t| *t == team) {
            columns.push((team, i, j));
            r.teams.push(team);
        }
    }
    for (&f, a) in &n.frames {
        let Some(b) = o.frames.get(&f.checked_add(shift).ok_or("frame overflow")?) else {
            continue;
        };
        r.frames += 1;
        for x in &a.units {
            let id = x[0] as i64;
            let Some(&index) = b.index.get(&id) else {
                continue;
            };
            let y = &b.units[index];
            r.rows += 1;
            let mut bad = false;
            if x[1] != y[1] {
                r.cloaks.add(f);
                bad = true;
            }
            if (2..5).any(|i| (x[i] - y[i]).abs() > 1e-8 + 2e-7 * y[i].abs()) {
                r.errors.add(f);
                bad = true;
            }
            for &(team, i, j) in &columns {
                let left = *x.get(i + 5).ok_or("missing native team column")? as i64;
                let right = *y.get(j + 5).ok_or("missing oracle team column")? as i64;
                r.states += 1;
                if left != right {
                    bad = true;
                    r.masks.add(f);
                    if r.examples.len() < show {
                        r.examples.push((f, id, team, left, right));
                    }
                }
            }
            r.unit_diff += usize::from(bad);
        }
        for &(team, i, j) in &columns {
            if let (Some(x), Some(y)) = (a.radar.get(i), b.radar.get(j)) {
                r.radar += 1;
                r.radar_diff += usize::from((x - y).abs() > 1e-6 * y.abs());
            }
            let (Some(x), Some(y)) = (a.grid.get(&team), b.grid.get(&team)) else {
                continue;
            };
            r.grids += 1;
            r.points += x.len().min(y.len());
            if x != y {
                r.grid_diff.add(f);
                r.point_diff += x.len().abs_diff(y.len());
                for (p, q) in x.bytes().zip(y.bytes()).filter(|(p, q)| p != q) {
                    let digit = |v: u8| (v as char).to_digit(16).unwrap() as u8;
                    r.point_diff += 1;
                    *r.bits.entry(digit(p) ^ digit(q)).or_default() += 1;
                }
            }
        }
        if f > 0 {
            for (events, state) in r.events.iter_mut().zip([a, b]) {
                for &[kind, id, team] in &state.events {
                    if team < 0 || r.teams.contains(&team) {
                        events.push((f, kind as usize, id, team));
                    }
                }
            }
        }
    }
    Ok(r)
}

fn counts(events: &[Event]) -> Vec<(&'static str, usize)> {
    let mut total = [0; 7];
    for e in events {
        total[e.1] += 1;
    }
    EVENTS
        .into_iter()
        .zip(total)
        .filter(|(_, n)| *n != 0)
        .collect()
}

fn dict<K: std::fmt::Display, V: std::fmt::Display>(
    entries: impl Iterator<Item = (K, V)>,
) -> String {
    format!(
        "{{{}}}",
        entries
            .map(|(k, v)| format!("'{k}': {v}"))
            .collect::<Vec<_>>()
            .join(", ")
    )
}

fn report(mut r: Report, show: usize, json: bool) {
    let [n, o] = &mut r.events;
    let teams = |events: &[Event]| {
        events
            .iter()
            .filter(|e| e.1 < 4)
            .map(|e| e.3)
            .collect::<BTreeSet<_>>()
    };
    let allies = teams(o);
    // Some widget versions report only the spectator's team for LOS events.
    let strip = allies.len() == 1 && (allies.contains(&-2) || teams(n).len() > 1);
    let mut delta = BTreeMap::<Event, i64>::new();
    for (events, sign) in [(&*n, 1), (&*o, -1)] {
        for mut e in events.iter().copied() {
            if strip && e.1 < 4 {
                e.3 = -2;
            }
            *delta.entry(e).or_default() += sign;
        }
    }
    let mut only = [0, 0];
    let mut examples = [vec![], vec![]];
    for (event, count) in delta {
        let side = usize::from(count < 0);
        let size = count.unsigned_abs() as usize;
        examples[side].extend(std::iter::repeat_n(
            event,
            size.min(show.saturating_sub(only[side])),
        ));
        only[side] += size;
    }
    let [left, right] = only;
    if json {
        let by_type = |events: &[Event]| counts(events).into_iter().collect::<BTreeMap<_, _>>();
        let mut out = json!({
            "shift":r.shift,"allyTeams":r.teams,"frames":r.frames,
            "unit_rows":r.rows,"unit_rows_differing":r.unit_diff,
            "los_states":r.states,"los_states_differing":r.masks.count,"first_los_state_difference":r.masks.first,
            "cloak_differing":r.cloaks.count,"first_cloak_difference":r.cloaks.first,
            "pos_error_differing":r.errors.count,"first_pos_error_difference":r.errors.first,
            "radar_error_rows":r.radar,"radar_error_differing":r.radar_diff,
            "grid_frames":r.grids,"grid_frames_differing":r.grid_diff.count,"first_grid_difference":r.grid_diff.first,
            "grid_points":r.points,"grid_points_differing":r.point_diff,"grid_bits_differing":r.bits,
            "events_native":n.len(),"events_oracle":o.len(),
            "events_by_type_native":by_type(n),"events_by_type_oracle":by_type(o),
            "events_only_native":left,"events_only_oracle":right,
            "examples":r.examples.iter().map(|(f,id,t,a,b)|json!({"frame":f,"unit":id,"allyTeam":t,"native":a,"oracle":b})).collect::<Vec<_>>(),
            "event_examples":{"only_native":examples[0],"only_oracle":examples[1]}
        });
        if strip {
            out["events_without_ally_team"] = true.into();
        }
        println!("{out}");
        return;
    }
    println!(
        "line of sight: shift {}, ally teams {:?}, {} frames",
        r.shift, r.teams, r.frames
    );
    for (label, d, total) in [
        ("losStatus (unit x ally team)", &r.masks, r.states),
        ("cloak state", &r.cloaks, r.rows),
        ("position error vector", &r.errors, r.rows),
    ] {
        println!("  {label}: {} / {total} differ{}", d.count, d.when());
    }
    println!("  radar error size: {} / {} differ", r.radar_diff, r.radar);
    print!(
        "  grid: {} / {} (frame x ally team) differ, {} / {} points{}",
        r.grid_diff.count,
        r.grids,
        r.point_diff,
        r.points,
        r.grid_diff.when()
    );
    if r.grid_diff.first.is_some() {
        print!(", bits {}", dict(r.bits.into_iter()));
    }
    println!();
    println!(
        "  events: native {} {}, oracle {} {}; only native {left}, only oracle {right}",
        n.len(),
        dict(counts(n).into_iter()),
        o.len(),
        dict(counts(o).into_iter())
    );
    for (f, id, t, a, b) in r.examples {
        println!("    frame {f} unit {id} ally team {t}: native {a} oracle {b}");
    }
    for (side, events) in ["only_native", "only_oracle"].into_iter().zip(examples) {
        for (f, kind, id, t) in events {
            println!(
                "    {side}: frame {f} {} unit {id} ally team {t}",
                EVENTS[kind]
            );
        }
    }
}

pub fn compare(
    native: &str,
    oracle: &str,
    shift: Option<Frame>,
    show: usize,
    json: bool,
) -> Result<bool> {
    let n = load(native)?;
    let o = load(oracle)?;
    let shifts = shift.map_or_else(|| vec![0, 1, 2], |s| vec![s]);
    let best = shifts
        .into_iter()
        .map(|s| measure(&n, &o, s, show))
        .collect::<Result<Vec<_>>>()?
        .into_iter()
        .filter(|r| r.rows + r.grids + r.radar > 0)
        .min_by_key(|r| (r.unit_diff + r.grid_diff.count, r.shift.abs_diff(1)))
        .ok_or("no aligned line-of-sight samples")?;
    report(best, show, json);
    Ok(true)
}
