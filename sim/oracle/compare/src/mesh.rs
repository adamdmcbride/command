use super::{significant, Result};
use std::{fs, path::Path};

fn load(path: &Path) -> Result<Vec<u8>> {
    let bytes = fs::read(path)?;
    if bytes.is_empty() || !bytes.len().is_multiple_of(4) || samples(&bytes).any(|x| !x.is_finite())
    {
        return Err(format!("{}: expected finite f32 samples", path.display()).into());
    }
    Ok(bytes)
}

fn samples(bytes: &[u8]) -> impl Iterator<Item = f32> + '_ {
    bytes
        .chunks_exact(4)
        .map(|b| f32::from_ne_bytes(b.try_into().unwrap()))
}

pub fn compare(directory: &str) -> Result<bool> {
    let dir = Path::new(directory);
    let mut frames = vec![];
    for entry in fs::read_dir(dir)? {
        let name = entry?.file_name();
        if let Some(frame) = name
            .to_str()
            .and_then(|s| s.strip_prefix("oracle_smoothmesh_"))
            .and_then(|s| s.strip_suffix(".f32"))
        {
            frames.push(frame.parse::<u64>()?);
        }
    }
    frames.sort_unstable();
    let mut previous = Vec::new();
    let mut bad = 0;
    let mut compared = 0;
    for f in frames {
        let o = load(&dir.join(format!("oracle_smoothmesh_{f}.f32")))?;
        let native = dir.join(format!("native_smoothmesh_{f}.f32"));
        if f == 0 && !native.try_exists()? {
            println!("frame 0: no native dump (frame 0 has no step before it)");
        } else {
            let n = load(&native).map_err(|err| format!("frame {f}: {err}"))?;
            let mut diff = 0;
            let mut worst = 0.0_f64;
            for (x, y) in samples(&n).zip(samples(&o)) {
                if x != y {
                    diff += 1;
                    worst = worst.max((f64::from(x) - f64::from(y)).abs());
                }
            }
            let changed = samples(&previous)
                .zip(samples(&o))
                .filter(|(x, y)| x != y)
                .count();
            bad += diff + usize::from(n.len() != o.len());
            compared += 1;
            println!("frame {f}: {} samples, {diff} differ (worst {}); {changed} changed in the engine since the dump before",o.len()/4,significant(worst,9));
        }
        previous = o;
    }
    if compared == 0 {
        return Err("no paired mesh dumps".into());
    }
    if bad == 0 {
        println!("SMOOTH_MESH_EQUAL");
    } else {
        println!("SMOOTH_MESH_DIFFERS {bad}");
    }
    Ok(bad == 0)
}
