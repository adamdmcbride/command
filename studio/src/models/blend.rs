//! Shapes run together as clay: each as how far every place is from it, those blended (Inigo Quilez's smooth minimum), and a new
//! skin laid over what comes of it (surface nets: Gibson, 1998).
use crate::models::{Face, Part};
use crate::physics::pool;
use crate::vector::double::{v, V};

const MOST: f64 = 64.0; // cells along the longest side

struct Grid {
    low: V,
    cell: f64,
    many: [usize; 3],
}

impl Grid {
    fn at(&self, x: usize, y: usize, z: usize) -> usize {
        (y * self.many[2] + z) * self.many[0] + x
    }
    fn place(&self, x: usize, y: usize, z: usize) -> V {
        self.low + v(x as f64, y as f64, z as f64) * self.cell
    }
}

fn nearest(p: V, [a, b, c]: [V; 3]) -> f64 {
    let (u, w, q) = (b - a, c - a, p - a);
    let n = u.cross(w);
    let under = n.dot(n);
    if under > 1e-30 {
        let (y, z) = (q.cross(w).dot(n) / under, u.cross(q).dot(n) / under);
        if y >= 0.0 && z >= 0.0 && y + z <= 1.0 {
            return q.dot(n).abs() / under.sqrt();
        }
    }
    [(a, b), (b, c), (c, a)].into_iter().map(|(from, to)| {
        let way = to - from;
        let long = way.dot(way);
        let much = if long > 0.0 { ((p - from).dot(way) / long).clamp(0.0, 1.0) } else { 0.0 };
        let off = p - from - way * much;
        off.dot(off)
    }).fold(f64::INFINITY, f64::min).sqrt()
}

/// How far each place of the grid is from the part, under 0 inside, no further than `band`; and the paint of what is nearest.
fn field(part: &Part, grid: &Grid, band: f64) -> (Vec<f64>, Vec<u32>) {
    let threes: Vec<([V; 3], u32)> = part.faces.iter().flat_map(|face| {
        (1..face.at.len() - 1).map(move |i| ([0, i, i + 1].map(|k| part.points[face.at[k] as usize]), face.paint))
    }).collect();
    let [wide, high, deep] = grid.many;
    let rows = pool::gather(high, pool::threads(0), |some| {
        some.map(|y| {
            let mut far = vec![band; wide * deep];
            let mut paint = vec![u32::MAX; wide * deep];
            let level = grid.low.y + y as f64 * grid.cell;
            for (at, own) in &threes {
                let (low, top) = (at[0].min(at[1]).min(at[2]) - v(band, band, band), at[0].max(at[1]).max(at[2]) + v(band, band, band));
                if level < low.y || level > top.y {
                    continue;
                }
                let range = |low: f64, top: f64, from: f64, many: usize| {
                    let first = ((low - from) / grid.cell).ceil().max(0.0) as usize;
                    first..(((top - from) / grid.cell).floor() + 1.0).clamp(0.0, many as f64) as usize
                };
                for z in range(low.z, top.z, grid.low.z, deep) {
                    for x in range(low.x, top.x, grid.low.x, wide) {
                        let d = nearest(grid.place(x, y, z), *at);
                        if d < far[z * wide + x] {
                            far[z * wide + x] = d;
                            paint[z * wide + x] = *own;
                        }
                    }
                }
            }
            // inside: a line along x from far off goes in once more than out. (A hair aside, so that it never runs along an edge.)
            for z in 0..deep {
                let (py, pz) = (level + grid.cell * 1.234e-4, grid.low.z + z as f64 * grid.cell + grid.cell * 2.718e-4);
                let mut crossings: Vec<(f64, i32)> = threes.iter().filter_map(|([a, b, c], _)| {
                    let side = |p: &V, q: &V| (p.y - py) * (q.z - pz) - (p.z - pz) * (q.y - py);
                    let (i, j, k) = (side(a, b), side(b, c), side(c, a));
                    let all = i + j + k;
                    ((i > 0.0 && j > 0.0 && k > 0.0) || (i < 0.0 && j < 0.0 && k < 0.0)).then(|| ((c.x * i + a.x * j + b.x * k) / all, if all > 0.0 { 1 } else { -1 }))
                }).collect();
                crossings.sort_by(|p, q| p.0.total_cmp(&q.0));
                let (mut next, mut depth) = (0, 0);
                for x in 0..wide {
                    while next < crossings.len() && crossings[next].0 < grid.low.x + x as f64 * grid.cell {
                        depth += crossings[next].1;
                        next += 1;
                    }
                    if depth != 0 {
                        far[z * wide + x] = -far[z * wide + x];
                    }
                }
            }
            (far, paint)
        }).collect()
    });
    let mut far = Vec::with_capacity(wide * high * deep);
    let mut paint = Vec::with_capacity(wide * high * deep);
    for (some, of) in rows {
        far.extend(some);
        paint.extend(of);
    }
    (far, paint)
}

/// These as one, rounded where they meet, that far about.
pub fn blended(parts: &[Part], radius: f64) -> Part {
    let (mut low, mut high) = (v(1e30, 1e30, 1e30), v(-1e30, -1e30, -1e30));
    for part in parts {
        let (a, b) = part.bounds();
        low = low.min(a);
        high = high.max(b);
    }
    let size = high - low;
    let long = size.x.max(size.y).max(size.z);
    if !(long > 0.0 && long < 1e29) {
        return Part::default();
    }
    let radius = radius.clamp(long * 1e-3, long);
    let cell = long / MOST;
    let room = radius * 0.5 + cell * 3.0;
    let grid = Grid { low: low - v(room, room, room), cell, many: [size.x, size.y, size.z].map(|s| ((s + 2.0 * room) / cell).ceil() as usize + 1) };
    let band = radius * 1.25 + cell * 2.0;
    let (mut far, mut paint) = (Vec::new(), Vec::new());
    let mut close: Vec<f64> = Vec::new();
    for part in parts {
        let (next, own) = field(part, &grid, band);
        if far.is_empty() {
            close = next.clone();
            (far, paint) = (next, own);
            continue;
        }
        for i in 0..far.len() {
            let (a, b): (f64, f64) = (far[i], next[i]);
            let near = (radius - (a - b).abs()).max(0.0) / radius;
            far[i] = a.min(b) - near * near * radius * 0.25;
            if next[i] < close[i] {
                close[i] = next[i];
                paint[i] = own[i];
            }
        }
    }
    // how far any place is, between eight of the grid's
    let value = |p: V| {
        let q = (p - grid.low) * (1.0 / cell);
        let at = |t: f64, many: usize| t.floor().clamp(0.0, (many - 2) as f64);
        let (x, y, z) = (at(q.x, grid.many[0]), at(q.y, grid.many[1]), at(q.z, grid.many[2]));
        let (u, w, t) = (q.x - x, q.y - y, q.z - z);
        let (x, y, z) = (x as usize, y as usize, z as usize);
        let mut sum = 0.0;
        for k in 0..8 {
            let (i, j, l) = (k & 1, k >> 1 & 1, k >> 2);
            let much = if i == 1 { u } else { 1.0 - u } * if j == 1 { w } else { 1.0 - w } * if l == 1 { t } else { 1.0 - t };
            sum += far[grid.at(x + i, y + j, z + l)] * much;
        }
        sum
    };
    let [wide, tall, deep] = grid.many;
    let mut part = Part::default();
    let mut points = vec![u32::MAX; far.len()]; // each cell's
    for y in 0..tall - 1 {
        for z in 0..deep - 1 {
            for x in 0..wide - 1 {
                let spot = |k: usize| (x + (k & 1), y + (k >> 1 & 1), z + (k >> 2));
                let of = |k: usize| { let (i, j, l) = spot(k); far[grid.at(i, j, l)] };
                let (mut sum, mut many) = (V::ZERO, 0.0);
                for (a, b) in [(0, 1), (2, 3), (4, 5), (6, 7), (0, 2), (1, 3), (4, 6), (5, 7), (0, 4), (1, 5), (2, 6), (3, 7)] {
                    let (p, q) = (of(a), of(b));
                    if (p < 0.0) != (q < 0.0) {
                        let place = |k: usize| { let (i, j, l) = spot(k); grid.place(i, j, l) };
                        sum += place(a) + (place(b) - place(a)) * (p / (p - q));
                        many += 1.0;
                    }
                }
                if many > 0.0 {
                    points[grid.at(x, y, z)] = part.points.len() as u32;
                    part.points.push(sum * (1.0 / many));
                }
            }
        }
    }
    // evened out, and each time put back on the skin
    for y in 0..tall - 1 {
        for z in 0..deep - 1 {
            for x in 0..wide - 1 {
                let inside = far[grid.at(x, y, z)] < 0.0;
                for (axis, (dx, dy, dz)) in [(1, 0, 0), (0, 1, 0), (0, 0, 1)].into_iter().enumerate() {
                    if inside == (far[grid.at(x + dx, y + dy, z + dz)] < 0.0) {
                        continue;
                    }
                    // the four cells round that edge (its room is wide enough that they are all there)
                    let round = match axis {
                        0 => [(0, 0, 0), (0, 1, 0), (0, 1, 1), (0, 0, 1)],
                        1 => [(0, 0, 0), (0, 0, 1), (1, 0, 1), (1, 0, 0)],
                        _ => [(0, 0, 0), (1, 0, 0), (1, 1, 0), (0, 1, 0)],
                    };
                    let mut at: Vec<u32> = round.iter().map(|(i, j, l)| points[grid.at(x - i, y - j, z - l)]).collect();
                    if !inside {
                        at.reverse();
                    }
                    let near = [grid.at(x, y, z), grid.at(x + dx, y + dy, z + dz)].into_iter().min_by(|a, b| close[*a].abs().total_cmp(&close[*b].abs())).unwrap_or(0);
                    part.faces.push(Face { at, paint: if paint[near] == u32::MAX { parts[0].faces.first().map_or(0, |face| face.paint) } else { paint[near] } });
                }
            }
        }
    }
    for _ in 0..4 {
        let mut sums = vec![(V::ZERO, 0.0); part.points.len()];
        for face in &part.faces {
            for i in 0..4 {
                let (a, b) = (face.at[i] as usize, face.at[(i + 1) % 4] as usize);
                sums[a].0 += part.points[b];
                sums[a].1 += 1.0;
                sums[b].0 += part.points[a];
                sums[b].1 += 1.0;
            }
        }
        for (p, (sum, many)) in part.points.iter_mut().zip(sums) {
            let mut q = (*p + sum * (1.0 / f64::max(many, 1.0))) * 0.5;
            let h = cell * 0.5;
            let way = v(value(q + v(h, 0.0, 0.0)) - value(q - v(h, 0.0, 0.0)), value(q + v(0.0, h, 0.0)) - value(q - v(0.0, h, 0.0)), value(q + v(0.0, 0.0, h)) - value(q - v(0.0, 0.0, h)));
            let steep = way.dot(way);
            if steep > 1e-12 * h * h {
                let back = way * (value(q) * 2.0 * h / steep);
                if back.dot(back) < cell * cell {
                    q -= back;
                }
            }
            *p = q;
        }
    }
    if part.volume() < 0.0 {
        part.faces.iter_mut().for_each(|face| face.at.reverse());
    }
    part
}

/// One closed skin, of triangles, round all of a part, whatever it is made of: what a fill from outside does not come into, the
/// largest piece of it.
pub fn closed(part: &Part, cells: f64) -> Part {
    let (low, high) = part.bounds();
    let size = high - low;
    let long = size.x.max(size.y).max(size.z);
    if !(long > 0.0 && long < 1e29) {
        return Part::default();
    }
    let cell = long / cells;
    let room = cell * 3.0;
    let grid = Grid { low: low - v(room, room, room), cell, many: [size.x, size.y, size.z].map(|s| ((s + 2.0 * room) / cell).ceil() as usize + 1) };
    let mut far: Vec<f64> = field(part, &grid, cell * 2.0).0.into_iter().map(|d| d.abs() - cell * 0.6).collect();
    let [wide, tall, deep] = grid.many;
    let (row, level) = (wide as isize, (wide * deep) as isize);
    // the numbers of those round a place; all there are, as what is filled never comes to the rim but from outside
    let spread = |from: usize, ways: &[isize], ok: &dyn Fn(usize) -> bool, seen: &mut [u32], mark: u32| {
        let mut todo = vec![from];
        let mut many = 0;
        seen[from] = mark;
        while let Some(at) = todo.pop() {
            many += 1;
            let x = at % wide;
            for way in ways {
                let Some(to) = at.checked_add_signed(*way).filter(|to| *to < seen.len() && (to % wide).abs_diff(x) <= 1) else { continue };
                if seen[to] != mark && ok(to) {
                    seen[to] = mark;
                    todo.push(to);
                }
            }
        }
        many
    };
    let mut seen = vec![0; far.len()];
    let open = far.clone();
    spread(0, &[1, -1, row, -row, level, -level], &|to| open[to] >= 0.0, &mut seen, 1);
    far.iter_mut().zip(&seen).for_each(|(d, seen)| if *seen != 1 { *d = -d.abs() - cell * 1e-6 });
    // as the edges of the tetrahedra below go
    let ways: Vec<isize> = [1, row, level, 1 + row, 1 + level, row + level, 1 + row + level].into_iter().flat_map(|way| [way, -way]).collect();
    let mut best = (0, 0);
    let solid = far.clone();
    for at in 0..far.len() {
        if solid[at] < 0.0 && seen[at] < 2 {
            let mark = at as u32 + 2;
            let many = spread(at, &ways, &|to| solid[to] < 0.0, &mut seen, mark);
            if many > best.0 {
                best = (many, mark);
            }
        }
    }
    far.iter_mut().zip(&seen).for_each(|(d, seen)| if *seen != best.1 { *d = d.abs() });
    let mut part = Part::default();
    let mut points = std::collections::HashMap::new();
    for y in 0..tall - 1 {
        for z in 0..deep - 1 {
            for x in 0..wide - 1 {
                let spots: [usize; 8] = std::array::from_fn(|k| grid.at(x + (k & 1), y + (k >> 1 & 1), z + (k >> 2)));
                let inside = spots.iter().filter(|spot| far[**spot] < 0.0).count();
                if inside == 0 || inside == 8 {
                    continue;
                }
                for (a, b) in [(1, 3), (3, 2), (2, 6), (6, 4), (4, 5), (5, 1)] {
                    let four = [0, a, b, 7].map(|k| spots[k]);
                    let (ins, outs): (Vec<usize>, Vec<usize>) = four.into_iter().partition(|spot| far[*spot] < 0.0);
                    let place = |spot: usize| grid.place(spot % wide, spot / (wide * deep), spot / wide % deep);
                    let mut on = |p: usize, q: usize| *points.entry((p, q)).or_insert_with(|| {
                        let much = (far[p] / (far[p] - far[q])).clamp(0.02, 0.98);
                        part.points.push(place(p) + (place(q) - place(p)) * much);
                        part.points.len() as u32 - 1
                    });
                    let loops: Vec<[u32; 3]> = match (&ins[..], &outs[..]) {
                        ([p], [q, r, s]) => vec![[on(*p, *q), on(*p, *r), on(*p, *s)]],
                        ([q, r, s], [p]) => vec![[on(*q, *p), on(*r, *p), on(*s, *p)]],
                        ([p, q], [r, s]) => {
                            let four = [on(*p, *r), on(*p, *s), on(*q, *s), on(*q, *r)];
                            vec![[four[0], four[1], four[2]], [four[0], four[2], four[3]]]
                        }
                        _ => continue,
                    };
                    let out = place(outs[0]) - place(ins[0]);
                    for mut at in loops {
                        let [i, j, k] = at.map(|i| part.points[i as usize]);
                        if (j - i).cross(k - i).dot(out) < 0.0 {
                            at.swap(1, 2);
                        }
                        part.faces.push(Face { at: at.to_vec(), paint: 0 });
                    }
                }
            }
        }
    }
    part
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn a_skin_round_a_mess_is_whole() {
        let mut mess = Part::ball(1.0, 16);
        mess.faces.truncate(mess.faces.len() - 3); // no hole this small lets it in
        let mut other = Part::ball(0.6, 16);
        other.map(|p| p + v(1.2, 0.3, 0.0));
        mess.append(&other);
        let skin = closed(&mess, 20.0);
        let mut edges = std::collections::HashMap::new();
        for face in &skin.faces {
            for i in 0..3 {
                *edges.entry((face.at[i], face.at[(i + 1) % 3])).or_insert(0) += 1;
            }
        }
        assert!(!edges.is_empty() && edges.iter().all(|((a, b), many)| *many == 1 && edges.get(&(*b, *a)) == Some(&1)));
        assert!(skin.volume() > 4.0, "{}", skin.volume());
    }

    #[test]
    fn two_balls_run_together() {
        let ball = |x: f64, paint: u32| {
            let mut part = Part::ball(1.0, 24);
            part.map(|p| p + v(x, 0.0, 0.0));
            part.faces.iter_mut().for_each(|face| face.paint = paint);
            part
        };
        let one = 4.0 / 3.0 * std::f64::consts::PI;
        let apart = blended(&[ball(-2.0, 1), ball(2.0, 2)], 0.1);
        assert!((apart.volume() - 2.0 * one).abs() < 0.15 * one, "{}", apart.volume());
        let met = blended(&[ball(-0.9, 1), ball(0.9, 2)], 0.8);
        let plain = blended(&[ball(-0.9, 1), ball(0.9, 2)], 0.0);
        assert!(met.volume() > plain.volume() + 0.02 * one, "{} {}", met.volume(), plain.volume());
        // whole: each edge is of two faces, that go along it opposite ways
        let mut edges = std::collections::HashMap::new();
        for face in &met.faces {
            for i in 0..4 {
                *edges.entry((face.at[i], face.at[(i + 1) % 4])).or_insert(0) += 1;
            }
        }
        assert!(edges.iter().all(|((a, b), many)| *many == 1 && edges.get(&(*b, *a)) == Some(&1)));
        for face in &met.faces {
            assert_eq!(face.paint, if met.points[face.at[0] as usize].x < -0.2 { 1 } else if met.points[face.at[0] as usize].x > 0.2 { 2 } else { face.paint });
        }
        assert_eq!(met.points, blended(&[ball(-0.9, 1), ball(0.9, 2)], 0.8).points);
    }
}
