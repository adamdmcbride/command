use super::{read, Result};
use serde::Deserialize;
use std::{collections::BTreeMap, fs::File, io::BufReader};

#[derive(Deserialize)]
#[serde(untagged)]
enum Record {
    Header { count: usize },
    Route(Route),
}
#[derive(Deserialize)]
struct Route {
    i: usize,
    found: bool,
    points: Vec<[f64; 3]>,
}
#[derive(Deserialize)]
struct Requests {
    requests: Vec<Request>,
}
#[derive(Deserialize)]
struct Request {
    #[serde(rename = "moveDef")]
    name: Option<String>,
}

fn load(path: &str) -> Result<Vec<Route>> {
    let mut count = None;
    let mut routes = vec![];
    read(path, |record| {
        match record {
            Record::Header { count: n } if count.is_none() => count = Some(n),
            Record::Route(r) if count.is_some() && r.i == routes.len() => routes.push(r),
            _ => return Err("expected a header then consecutive route indices".into()),
        }
        Ok(())
    })?;
    if count != Some(routes.len()) || routes.is_empty() {
        return Err(format!("{path}: missing routes or count mismatch").into());
    }
    Ok(routes)
}

fn difference(n: &Route, o: &Route) -> Option<String> {
    if n.found != o.found {
        return Some(format!(
            "found native {} / engine {}",
            if n.found { "True" } else { "False" },
            if o.found { "True" } else { "False" }
        ));
    }
    if n.points.len() != o.points.len() {
        return Some(format!(
            "{} waypoints / engine {}",
            n.points.len(),
            o.points.len()
        ));
    }
    let error = n
        .points
        .iter()
        .zip(&o.points)
        .map(|(p, q)| (p[0] - q[0]).hypot(p[2] - q[2]))
        .fold(0.0, f64::max);
    (error >= 1e-3).then(|| format!("waypoints up to {error:.3} elmos apart"))
}

pub fn compare(native: &str, oracle: &str, requests: Option<&str>) -> Result<bool> {
    let n = load(native)?;
    let o = load(oracle)?;
    let names = match requests {
        Some(path) => {
            serde_json::from_reader::<_, Requests>(BufReader::new(File::open(path)?))?.requests
        }
        None => Vec::new(),
    };
    if n.len() != o.len() || (requests.is_some() && names.len() != n.len()) {
        return Err("route and request counts disagree".into());
    }
    let mut counts = BTreeMap::new();
    let mut examples = vec![];
    let mut bad = 0;
    for (a, b) in n.iter().zip(&o) {
        let name = names
            .get(a.i)
            .and_then(|r| r.name.as_deref())
            .unwrap_or("?");
        let (same, total) = counts.entry(name).or_insert((0, 0));
        *total += 1;
        if let Some(reason) = difference(a, b) {
            bad += 1;
            if examples.len() < 12 {
                examples.push((a.i, name, reason));
            }
        } else {
            *same += 1;
        }
    }
    println!(
        "requests {}, engine found {}; identical {}, different {bad}",
        o.len(),
        o.iter().filter(|r| r.found).count(),
        o.len() - bad
    );
    for (name, (same, total)) in counts {
        println!("  {name:>14}: {same:>3} of {total:>3} identical");
    }
    for (i, name, reason) in examples {
        println!("  differs: ({i}, '{name}', '{reason}')");
    }
    Ok(true)
}
