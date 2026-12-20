//! Replay compact, ordered brush strokes on the immutable generator output.
//! The editor, a reopened CommandMap and the GLB writer share this path.
use crate::land::Land;
use serde_json::Value;
use std::ffi::{c_char, CStr};

pub const PIXELS: usize = 1025;
const N: usize = 257;
const CELLS: usize = N * N;
const AREA: usize = PIXELS * PIXELS;
const ROAD: u8 = 5;

pub fn apply(land: &mut Land, strokes: &Value, rgb: &mut [u8], mask: &mut [u8]) -> Option<()> {
    let strokes = strokes.as_array()?;
    if strokes.len() > 1024 || rgb.len() != AREA * 3 || (!mask.is_empty() && mask.len() != AREA * 4)
    {
        return None;
    }
    let mut budget = 2_000_000usize;
    land.paint.fill(0);
    for stroke in strokes {
        let kind = stroke[0].as_str()?;
        let radius = stroke[1].as_f64()?;
        let strength = stroke[2].as_f64()?;
        let points = stroke[3].as_array()?;
        if !(1.0..=32.0).contains(&radius)
            || !(0.1..=8.0).contains(&strength)
            || !(1..=512).contains(&points.len())
        {
            return None;
        }
        let mut path: Vec<[f64; 2]> = Vec::new();
        let mut length = 0.0;
        for point in points {
            let p = [point[0].as_f64()?, point[1].as_f64()?];
            if p.iter().any(|v| v.abs() > 128.) {
                return None;
            }
            if let Some(&[x, z]) = path.last() {
                length += crate::numbers::length(p[0] - x, p[1] - z);
            }
            path.push(p);
        }
        let cost = (radius * radius * (points.len() as f64 + length.ceil())) as usize;
        budget = budget.checked_sub(cost)?;
        if kind == "road" {
            if path.len() < 2 || length < 1. {
                return None;
            }
            land.road(&path, radius * 2., Some(ROAD));
            continue;
        }
        // Resample in metres so rapid mouse motion leaves no holes.
        let mut dab = |p| {
            match kind {
                "raise" | "lower" => land.raise(
                    p,
                    radius,
                    if kind == "raise" { strength } else { -strength },
                ),
                "level" => {
                    land.flatten(p, radius);
                }
                "smooth" => land.smooth(p, radius, 4),
                "meadow" => land.paint(p, radius, 1),
                "sand" => land.paint(p, radius, 2),
                "rock" => land.paint(p, radius, 3),
                "snow" => land.paint(p, radius, 4),
                _ => return None,
            }
            Some(())
        };
        dab(path[0])?;
        for pair in path.windows(2) {
            let [x, z] = pair[0];
            let (dx, dz) = (pair[1][0] - x, pair[1][1] - z);
            let count = (crate::numbers::length(dx, dz) / (radius * 0.55)).ceil() as usize;
            for i in 1..=count {
                let t = i as f64 / count as f64;
                dab([x + t * dx, z + t * dz])?;
            }
        }
    }
    if land
        .heights
        .iter()
        .any(|h| !h.is_finite() || h.abs() > 1000.)
    {
        return None;
    }
    // Four quarter-metre samples per cell. Blend both diffuse and material
    // weights at the stroke edge. Leave unpainted source pixels bit exact.
    let colours = [
        [0, 0, 0],
        [93, 150, 66],
        [221, 184, 124],
        [114, 114, 122],
        [226, 236, 245],
        [159, 115, 77],
    ];
    for j in 0..N - 1 {
        for i in 0..N - 1 {
            let k = j * N + i;
            let kinds = [k, k + 1, k + N, k + N + 1].map(|p| land.paint[p] as usize);
            if kinds == [0; 4] {
                continue;
            }
            for y in 0..if j == N - 2 { 5 } else { 4 } {
                for x in 0..if i == N - 2 { 5 } else { 4 } {
                    let px = (j * 4 + y) * PIXELS + i * 4 + x;
                    let weights = [(4 - x) * (4 - y), x * (4 - y), (4 - x) * y, x * y];
                    let mut amount = [0i32; 6];
                    for (idx, w) in kinds.into_iter().zip(weights) {
                        amount[idx] += w as i32;
                    }
                    if amount[0] == 16 {
                        continue;
                    }
                    let grain = (((px as u32).wrapping_mul(2654435761) >> 28) as i32) - 8;
                    for c in 0..3 {
                        let v = amount[0] * rgb[px * 3 + c] as i32
                            + (1..6)
                                .map(|q| amount[q] * (colours[q][c] + grain))
                                .sum::<i32>();
                        rgb[px * 3 + c] = (v / 16) as u8;
                    }
                    if !mask.is_empty() {
                        amount[2] += amount[5];
                        for c in 0..4 {
                            let b = &mut mask[4 * px + c];
                            *b = ((amount[0] * i32::from(*b) + amount[c + 1] * 255) / 16) as u8;
                        }
                    }
                }
            }
        }
    }
    Some(())
}

// Caller checks the 257-square float and 1025-square RGB8/RGBA8 buffers
// and grants exclusive access for this call only.
#[unsafe(no_mangle)]
unsafe extern "C" fn command_world_land(
    text: *const c_char,
    height: *mut f32,
    rgb: *mut u8,
    mask: *mut u8,
) -> bool {
    let Ok(strokes) = serde_json::from_slice(unsafe { CStr::from_ptr(text) }.to_bytes()) else {
        return false;
    };
    let mut land = Land::new([256.; 2], 1.);
    let (h, r, m) = unsafe {
        (
            std::slice::from_raw_parts_mut(height, CELLS),
            std::slice::from_raw_parts_mut(rgb, AREA * 3),
            std::slice::from_raw_parts_mut(mask, AREA * 4),
        )
    };
    land.heights.copy_from_slice(h);
    if apply(&mut land, &strokes, r, m).is_none() {
        return false;
    }
    h.copy_from_slice(&land.heights);
    true
}

#[cfg(test)]
mod tests {
    use super::*;
    use serde_json::json;
    #[test]
    fn road_grade_biome_and_brush_bounds() {
        let mut terrain = Land::new([256.; 2], 1.);
        terrain.heights.fill(5.);
        let mut rgb = vec![40; AREA * 3];
        let mut m = vec![0; AREA * 4];
        let strokes = json!([
            ["raise", 10, 3, [[0, 0]]],
            ["snow", 8, 1, [[0, 0]]],
            ["road", 2, 1, [[-24, 0], [24, 0]]]
        ]);
        apply(&mut terrain, &strokes, &mut rgb, &mut m).unwrap();
        assert!((5.0..8.0).contains(&terrain.height([0., 0.])));
        assert_eq!(m[AREA / 2 * 4 + 1], 255);
        assert_eq!(m[(AREA / 2 + 20 * PIXELS) * 4 + 3], 255);
        assert_eq!(rgb[0], 40);
        assert!(apply(
            &mut terrain,
            &json!([["raise", 5, 1, [[129, 20]]]]),
            &mut rgb,
            &mut m
        )
        .is_none());
    }
}

// A route on a 4 m lattice, verified against the metre grid used for battle.
// A 2 m shoulder clears the tank footprint. Bases need a full 7 m apron.
pub fn route(h: &[f32]) -> Option<Vec<[i32; 2]>> {
    use std::collections::VecDeque;
    const W: usize = 65;
    let xy = |i: usize| ((i % W) * 4, (i / W) * 4);
    let dry = |i, r| {
        let (x, z) = xy(i);
        if x < r || z < r || x + r >= N - 1 || z + r >= N - 1 {
            return false;
        }
        (z - r..=z + r).all(|j| {
            (x - r..=x + r).all(|k| {
                let a = j * N + k;
                h[a] > 0.5 && (h[a] - h[a + 1]).abs() <= 0.55 && (h[a] - h[a + N]).abs() <= 0.55
            })
        })
    };
    let open: Vec<_> = (0..W * W).map(|i| dry(i, 2)).collect();
    let bases: Vec<_> = (0..W * W).map(|i| open[i] && dry(i, 7)).collect();
    let mut seen = vec![false; W * W];
    let mut prev = vec![0; W * W];
    let mut best = Vec::new();
    let mut span = 0;
    for start in 0..W * W {
        if !bases[start] || seen[start] {
            continue;
        }
        let mut root = start;
        for _ in 0..2 {
            let mut queue = VecDeque::from([root]);
            let mut distance = vec![usize::MAX; W * W];
            distance[root] = 0;
            let mut end = root;
            while let Some(i) = queue.pop_front() {
                seen[i] = true;
                if bases[i] && distance[i] > distance[end] {
                    end = i;
                }
                // Border points are never open.
                for n in [i - 1, i + 1, i - W, i + W] {
                    if open[n] && distance[n] == usize::MAX {
                        prev[n] = i;
                        distance[n] = distance[i] + 1;
                        queue.push_back(n);
                    }
                }
            }
            let (x, z) = xy(root);
            let (u, v) = xy(end);
            let separation = x.abs_diff(u).pow(2) + z.abs_diff(v).pow(2);
            if separation >= 64 * 64 && separation > span {
                best.clear();
                span = separation;
                let mut i = end;
                loop {
                    let (x, z) = xy(i);
                    best.push([x as i32 - 128, z as i32 - 128]);
                    if i == root {
                        break;
                    }
                    i = prev[i];
                }
            }
            root = end;
        }
    }
    if best.first()?[0] > best.last()?[0] {
        best.reverse();
    }
    Some(best)
}

// 257 square metre grid in, space for the full 65 by 65 lattice out.
#[unsafe(no_mangle)]
unsafe extern "C" fn command_world_route(h: *const f32, out: *mut i32) -> usize {
    let Some(path) = route(unsafe { std::slice::from_raw_parts(h, CELLS) }) else {
        return 0;
    };
    unsafe {
        std::ptr::copy_nonoverlapping(path.as_ptr().cast::<i32>(), out, path.len() * 2);
    }
    path.len()
}

#[test]
fn islands_need_a_connected_dry_corridor() {
    let mut land = Land::new([256.; 2], 1.);
    for x in [-50., 50.] {
        land.raise([x, 0.], 28., 5.);
    }
    assert!(route(&land.heights).is_none());
    for r in land.heights.chunks_exact_mut(N).skip(124).take(9) {
        r[78..179].fill(2.);
    }
    // An abrupt cliff remains unpassable. Grade the crossing before playing.
    assert!(route(&land.heights).is_none());
    land.heights.fill(3.);
    let a = route(&land.heights).unwrap();
    assert_eq!(a, route(&land.heights).unwrap());
    assert!(a.len() > 50);
}
