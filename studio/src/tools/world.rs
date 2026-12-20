//! A sentence to a CommandMap. Terrain is complete before the first frame so the
//! camera and all later additions share the same surface.
use super::own::Real;
use super::{make::Asked, own, stood::stood};
use crate::{
    land::Land,
    noise::{chance, noise},
    numbers::{length, sine, sine_cosine},
    vector::double::v,
};
use serde_json::{json, Value};
use std::{collections::BTreeMap, f64::consts::TAU, path::Path};

type Point = [f64; 2];
fn distance(a: Point, b: Point) -> f64 {
    length(a[0] - b[0], a[1] - b[1])
}
fn blend(x: f64) -> f64 {
    let x = x.clamp(0.0, 1.0);
    x * x * (3.0 - 2.0 * x)
}

struct Plan {
    sky: &'static str,
    kit: &'static str,
    island: bool,
    japan: bool,
    chain: bool,
    river: bool,
    lake: bool,
    coast: bool,
    steps: bool,
    dunes: bool,
    mixed: bool,
    dispersed: bool,
    flock: bool,
    dragons: usize,
    light: &'static str,
    seed: u64,
}

impl Plan {
    fn new(words: &str, seed: u64) -> Self {
        let text = words.to_lowercase();
        let has =
            |keys: &str| keys.split_whitespace().any(|key| text.split(|c: char| !c.is_alphabetic()).any(|word| word.starts_with(key)));
        let mixed = has("snow") && has("desert");
        let word = |key: &str| text.split(|c: char| !c.is_alphabetic()).any(|w| w == key);
        let sky = if mixed {
            "temperate"
        } else if has("volcan lava") {
            "volcanic"
        } else if has("snow frozen winter arctic") {
            "arctic"
        } else if has("desert dune sandstone") {
            "desert"
        } else if has("tropical jungle palm") {
            "jungle"
        } else if has("autumn fall") {
            "autumn"
        } else {
            "temperate"
        };
        let kit = if has("pirate") {
            "port"
        } else if has("fishing harbour harbor") {
            "fishing"
        } else if has("mine mining excavation") {
            "mine"
        } else if has("battlefield") && sky == "desert" {
            "base"
        } else if has("military futur outpost") {
            "outpost"
        } else if has("tribal primitive") {
            "tribal"
        } else if has("castle keep stronghold") || word("lair") {
            "keep"
        } else if has("camp nomad tent") {
            "camp"
        } else if word("town") || word("towns") {
            "town"
        } else if has("village settlement medieval") {
            "village"
        } else {
            ""
        };
        let chain = has("archipelago islands chain");
        let island = chain || has("island");
        let waters = text.contains("bodies of water");
        let river = has("river stream") || waters;
        let lake = has("lake oasis") || waters || text.contains("body of water");
        let coast = !island
            && (has("coast ocean beach seaside seashore seaport") || word("sea") || (matches!(kit, "fishing" | "port") && !lake && !river));
        let light = if has("sunset dusk evening") {
            "sunset"
        } else if has("night") {
            "night"
        } else {
            "day"
        };
        Self {
            sky,
            kit,
            japan: super::landmark::japanese(&text),
            dunes: has("dune"),
            mixed,
            dispersed: word("towns") || word("villages") || word("settlements") || (kit == "outpost" && has("scatter")),
            flock: word("sheep") || (kit == "village" && has("animal livestock")),
            dragons: if word("dragons") { 3 } else { usize::from(word("dragon")) },
            chain,
            island,
            river,
            coast,
            lake,
            steps: has("canyon mesa terrace stepped") || (kit == "camp" && sky == "desert"),
            light,
            seed: seed & (u64::MAX >> 1),
        }
    }

    fn terrain(&self) -> Land {
        let mut land = Land::new([256.; 2], 1.);
        land.ridges(1., 53., self.seed);
        for i in 0..land.heights.len() {
            let [x, z] = land.place(i);
            let n = |scale, offset| noise(v(x, 0.5, z) * (1. / scale), self.seed.wrapping_add(offset));
            let ridge = f64::from(land.heights[i]);
            let radius = length(x, z);
            let bend = 20. * sine(z / 150.) + 11. * n(50., 1);
            let valley = (x - bend).abs();
            let peaks = if self.island { blend((71. - radius) / 55.) } else { blend((valley - 47.) / 62.).max(blend((-z - 48.) / 72.)) };
            let mut h = 5. + 3.2 * n(48., 2) + 0.8 * n(14., 3) + peaks * (14. + 50. * ridge);
            if self.dunes {
                let wave = sine((x + z * 0.32 + 12. * n(60., 5)) / 47.);
                h += blend((radius - 18.) / 38.) * 17. * (0.5 + 0.5 * wave).powi(2);
            }
            if self.kit == "mine" {
                h = 4. + (radius + 7. * n(26., 4)).clamp(0., 82.) * 0.40;
            } else if self.sky == "volcanic" {
                h = 1. + 4. * ridge + (40. - (radius + 9. * n(38., 2) - 65.).abs()).max(0.) * (0.5 + ridge);
                if self.kit == "keep" {
                    // A raised shelf inside the rim, clear of the lava channels.
                    let shelf = blend((42. - radius) / 14.);
                    h += (6. + 0.6 * n(18., 5) - h) * shelf;
                }
            }
            if self.chain {
                let nearest =
                    [[-59., -51.], [50., -64.], [-38., 54.], [66., 47.]].into_iter().map(|p| distance([x, z], p)).fold(256., f64::min);
                h = h.min((46. - nearest + 12. * n(28., 4)) * 0.45);
            } else if self.island {
                let mut shore = 103. - radius + 14. * n(40., 4) + 4. * n(11., 5);
                if self.kit == "port" {
                    // Cut a sheltered inlet on the far shore and leave rocky islets beyond it.
                    let bay = length(x + 67., z + 63.) - 36. + 8. * n(21., 7);
                    shore = shore.min(bay);
                    for (cx, cz, r) in [(-91., -78., 17.), (-64., -100., 10.), (-106., -49., 9.)] {
                        shore = shore.max(r - length(x - cx, z - cz) + 4. * n(9., 8));
                    }
                }
                if self.japan && self.kit != "port" {
                    for (cx, cz, r) in [(-100., -87., 16.), (-81., -108., 9.), (104., -84., 13.), (95., 97., 14.), (-103., 86., 12.)] {
                        shore = shore.max(r - length(x - cx, z - cz) + 3. * n(8., 8));
                    }
                }
                h = h.min(shore * 0.29);
            } else if self.coast {
                h = h.min((65. - z + 21. * n(51., 4) + 5. * n(12., 5)) * 0.26);
            }
            if self.river {
                h = h.min((valley - 7. + 3. * n(27., 6)) * 0.48);
            }
            if self.lake {
                h = h.min((length(x + 32., (z - 33.) * 1.4) - 38. + 7. * n(26., 7)) * 0.39);
            }
            land.heights[i] = h.max(-12.) as f32;
        }
        if self.steps || self.kit == "mine" {
            for h in &mut land.heights {
                if *h > 5. {
                    let up = *h - 5.;
                    *h = 5. + (up / 4.).floor() * 4. + 4. * blend(f64::from(up % 4. - 2.5) / 1.5) as f32;
                }
            }
        }
        land.hills(0.36, 5., self.seed.wrapping_add(10));
        land.erode(0.15, self.seed.wrapping_add(11));
        land
    }
}

// System zlib is part of macOS. PNG rows use filter 0, with the layer weights
// in RGBA (alpha is the fourth weight, never premultiplied).
#[link(name = "z")]
extern "C" {
    fn compress2(dst: *mut u8, size: *mut usize, src: *const u8, len: usize, level: i32) -> i32;
    fn compressBound(len: usize) -> usize;
    fn crc32(crc: usize, buf: *const u8, len: u32) -> usize;
}
pub(super) fn checksum(bytes: &[u8]) -> usize {
    // All buffers are local image chunks or a Studio model, below 4 GiB.
    unsafe { crc32(0, bytes.as_ptr(), bytes.len() as u32) }
}
pub(super) fn png(side: usize, channels: usize, pixels: &[u8]) -> Result<Vec<u8>, String> {
    let mut out = b"\x89PNG\r\n\x1a\n".to_vec();
    let mut chunk = |kind: &[u8; 4], data: &[u8]| {
        out.extend((data.len() as u32).to_be_bytes());
        let start = out.len();
        out.extend(kind);
        out.extend(data);
        out.extend((checksum(&out[start..]) as u32).to_be_bytes());
    };
    let mut header = (side as u32).to_be_bytes().repeat(2);
    header.extend([8, if channels == 3 { 2 } else { 6 }, 0, 0, 0]);
    chunk(b"IHDR", &header);
    let mut raw = Vec::with_capacity(pixels.len() + side);
    for row in pixels.chunks(side * channels) {
        raw.push(0);
        raw.extend(row);
    }
    // zlib supplies the upper bound, and receives both live buffer lengths.
    let mut size = unsafe { compressBound(raw.len()) };
    let mut data = vec![0; size];
    if unsafe { compress2(data.as_mut_ptr(), &mut size, raw.as_ptr(), raw.len(), 1) } != 0 {
        return Err("could not compress the ground".into());
    }
    chunk(b"IDAT", &data[..size]);
    chunk(b"IEND", &[]);
    Ok(out)
}

fn desert_weight([x, z]: Point, broad: f64) -> f64 {
    blend((x + z + 10. * broad - 52.) / 28.)
}

fn paint(plan: &Plan, land: &Land, folder: &Path) -> Result<(usize, usize), String> {
    let (mut rgb, mut weights) = (Vec::new(), Vec::new());
    let soil = match plan.sky {
        "desert" => [218., 163., 102.],
        "jungle" => [87., 138., 56.],
        "volcanic" => [71., 59., 65.],
        "autumn" => [159., 138., 68.],
        _ => [119., 150., 75.],
    };
    // Sample the colours at quarter metres. The path edge blends into the
    // ground, and wet sand darkens just above the tide line.
    let side = (land.wide - 1) * 4 + 1;
    let slopes: Vec<_> = (0..land.heights.len()).map(|i| f64::from(land.normal(i)[1])).collect();
    let mut glow = Vec::new();
    rgb.reserve(side * side * 3);
    weights.reserve(side * side * 4);
    for i in 0..side * side {
        let last = (land.wide - 1) as f64 - 1e-8;
        let (u, w) = (((i % side) as f64 * 0.25).min(last), ((i / side) as f64 * 0.25).min(last));
        let (x, z) = (u - 128., w - 128.);
        let h = land.height([x, z]);
        let fine = noise(v(x, 0., z) * 3.5, plan.seed.wrapping_add(31));
        let broad = noise(v(x, 0., z) * 0.09, plan.seed.wrapping_add(32));
        let fleck = noise(v(x, 0., z) * 0.75, plan.seed.wrapping_add(33));
        let cell = (w as usize).min(land.wide - 2) * land.wide + (u as usize).min(land.wide - 2);
        let sample = |index| {
            let slope = slopes[index];
            (slope, if land.paint[index] == 1 { 1. } else { 0. })
        };
        let mut slope = 0.;
        let mut path = 0.;
        for (j, dz) in [1. - w.fract(), w.fract()].into_iter().enumerate() {
            for (k, dx) in [1. - u.fract(), u.fract()].into_iter().enumerate() {
                let (up, road) = sample(cell + j * land.wide + k);
                slope += up * dx * dz;
                path += road * dx * dz;
            }
        }
        let rock = blend((0.94 - slope + 0.05 * fleck) * 4.);
        let path = blend(path + 0.15 * fine);
        let sand = blend((2.6 - h + broad + 0.46 * fleck + 0.2 * fine) / 1.6).max(path);
        let snow = match plan.sky {
            "arctic" => 1.,
            "temperate" | "autumn" => blend((h - 40. + 4. * broad) / 9.),
            _ => 0.,
        };
        let desert = if plan.mixed { desert_weight([x, z], broad) } else { 0. };
        let mut heat = 0.;
        if plan.sky == "volcanic" {
            let flow = noise(v(x, 0., z) * 0.044, plan.seed.wrapping_add(34)) + 0.19 * fleck + 0.04 * fine;
            heat = blend((0.13 - flow.abs()) * 12.) * blend((length(x, z) - 35.) / 12.) * (1. - path);
            glow.extend([(255. * heat) as u8, 0, 0]);
        }
        let rest = (1. - rock) * (1. - sand);
        let mix = [rest * (1. - snow), (1. - rock) * sand, rock, rest * snow];
        weights.extend(mix.map(|a| (255. * a).round() as u8));
        let stone = if plan.sky == "desert" { [161., 91., 59.] } else { [119., 116., 109.] };
        for c in 0..3 {
            let beach = [221., 198., 145.][c] * (1. - path) + [159., 124., 85.][c] * path;
            let surface = soil[c] * (1. - desert) + [218., 163., 102.][c] * desert;
            let base = surface * mix[0] + beach * mix[1] + stone[c] * mix[2] + [222., 233., 242.][c] * mix[3];
            let wet = 0.74 + 0.26 * blend((h + 0.06 + 0.1 * fleck) * 1.5);
            rgb.push(((base * (1. - heat) + [255., 97., 6.][c] * heat) * wet * (1. + 0.12 * broad + 0.075 * fleck + 0.115 * fine)) as u8);
        }
    }
    if !glow.is_empty() {
        own::write(&folder.join("lava.png"), png(side, 3, &glow)?)?;
    }
    own::write(&folder.join("ground.png"), png(side, 3, &rgb)?)?;
    own::write(&folder.join("kinds.png"), png(side, 4, &weights)?)?;
    Ok((checksum(&rgb), checksum(&weights)))
}

struct Item {
    asset: &'static str,
    size: f64,
    at: Point,
    turn: f64,
    sink: f64,
    scale: f64,
}

impl Item {
    fn new(asset: &'static str, size: f64, at: Point, turn: f64) -> Self {
        Self { asset, size, at, turn, sink: 0.12, scale: 1. }
    }
    fn floating(&self) -> bool {
        matches!(self.asset, "fishing/jetty" | "village/boat" | "village/ship")
    }
    fn key(&self) -> String {
        let prefix = match self.asset {
            "nature/bush_0" => "low",
            a if a.starts_with("nature/rock") => "rock",
            a if a.starts_with("nature/") => "tree",
            _ => "village",
        };
        format!("world_{prefix}_{}", self.asset.rsplit('/').next().unwrap())
    }
}

fn clear(land: &Land, at: Point, radius: f64, low: f64, high: f64) -> bool {
    (0..8).all(|i| {
        let (s, c) = sine_cosine(f64::from(i) / 8.);
        (low..=high).contains(&land.height([at[0] + s * radius, at[1] + c * radius]))
    })
}

// Work back from a submerged boat berth, with a short overlap onto the beach.
fn harbour(land: &Land, aim: Point) -> Option<(Point, Point, f64)> {
    let mut best = None;
    let mut score = f64::MAX;
    for i in (0..land.heights.len()).step_by(2) {
        let [x, z] = land.place(i);
        if !(0.35..0.85).contains(&land.heights[i]) || x.abs() > 110. || z.abs() > 110. {
            continue;
        }
        let [dx, _, dz] = land.normal(i);
        let turn = f64::from(dx).atan2(f64::from(dz));
        let (s, c) = turn.sin_cos();
        let p = |d| [x + s * d, z + c * d];
        if !clear(land, p(13.), 3., -20., -0.65) || land.height(p(10.)) > -0.6 || land.height(p(-10.)) < 1.5 {
            continue;
        }
        let cost = distance(p(0.), aim) + 5. * (land.height(p(-14.)) - 4.).abs();
        if cost < score {
            score = cost;
            best = Some((p(-16.), p(4.5), turn));
        }
    }
    best
}

// Find a level footprint near the requested point without moving the shoreline.
fn site(land: &Land, aim: Point, radius: f64, fits: impl Fn(Point, f64) -> bool) -> Option<Point> {
    let mut best = None;
    let mut cost = f64::MAX;
    for (i, &height) in land.heights.iter().enumerate() {
        let at = land.place(i);
        let d = distance(at, aim);
        if d > 55. || d >= cost || at.iter().any(|x| x.abs() + radius > 125.) || land.paint[i] != 0 {
            continue;
        }
        if fits(at, f64::from(height)) {
            best = Some(at);
            cost = d;
        }
    }
    best
}

fn room(items: &[Item], at: Point, radius: f64) -> bool {
    items.iter().all(|o| distance(at, o.at) >= radius + o.size * 0.53 + 1.5)
}

fn streets(land: &Land) -> Vec<Point> {
    land.paint.iter().enumerate().filter(|(_, p)| **p == 1).map(|(i, _)| land.place(i)).collect()
}

// Dress the finished streets so later roads cannot cut through a stall.
fn market(land: &Land, houses: &mut Vec<Item>, towns: &[Point]) {
    let roads = streets(land);
    for &town in towns {
        for (asset, size) in [("village/stall", 3.6), ("village/cart", 2.7), ("village/crates", 1.6), ("village/lamp", 2.6)] {
            let radius = size * 0.53;
            let gap = |at| roads.iter().map(|&p| distance(at, p)).fold(f64::MAX, f64::min);
            let Some(at) = site(land, town, radius, |at, h| {
                distance(at, town) < 16.
                    && h > 1.
                    && room(houses, at, radius)
                    && clear(land, at, radius, h - 0.4, h + 0.4)
                    && (radius + 0.6..radius + 2.).contains(&gap(at))
            }) else {
                continue;
            };
            let edge = roads.iter().min_by(|a, b| distance(**a, at).total_cmp(&distance(**b, at))).unwrap();
            houses.push(Item::new(asset, size, at, (at[0] - edge[0]).atan2(at[1] - edge[1])));
        }
    }
}

fn settle(plan: &Plan, land: &mut Land, houses: &mut Vec<Item>, state: &mut u64) {
    let parts: &[(&str, f64)] = match plan.kit {
        "port" => &[("port/castlegate", 13.), ("port/palmhut", 7.), ("fishing/stilthouse", 8.), ("fishing/netshed", 6.), ("fishing/lobsterpots", 2.6)],
        "town" => &[("town/pavilion", 10.), ("town/house", 8.), ("town/tower", 12.), ("town/cottage", 7.), ("town/statue", 5.)],
        "base" => &[("base/watertower", 12.), ("base/medtent", 7.), ("base/supplydrop", 4.), ("base/truck", 6.)],
        "fishing" => &[("fishing/smokehouse", 8.), ("fishing/fishhut", 7.), ("fishing/netshed", 6.), ("fishing/stilthouse", 8.)],
        "camp" => &[("camp/firepit", 3.), ("camp/longtent", 9.), ("camp/tent", 6.), ("camp/store", 7.), ("camp/camel", 3.)],
        "mine" => &[("mine/headframe", 14.), ("mine/shack", 7.), ("mine/cart", 4.), ("mine/crane", 12.), ("mine/crystals", 3.)],
        "tribal" => &[("tribal/shrine", 9.), ("tribal/hut", 7.), ("tribal/stilthut", 7.), ("tribal/totem", 5.)],
        "keep" => &[("keep/darkhall", 16.), ("keep/darktower", 14.), ("keep/spikehut", 7.), ("keep/runestone", 4.), ("keep/portal", 9.)],
        "outpost" => &[("outpost/dishtower", 12.), ("outpost/bunker", 9.), ("outpost/habitat", 8.), ("outpost/silo", 10.)],
        "village" => &[
            ("village/church", 15.),
            ("village/windmill", 13.),
            ("village/stonehouse", 8.),
            ("village/cottage", 7.),
            ("village/barn", 9.),
            ("village/logcabin", 7.),
            ("village/house", 8.),
            ("village/well", 3.),
        ],
        _ => &[],
    };
    let mut centers = if plan.chain {
        vec![[66., 47.], [-59., -51.], [50., -64.], [-38., 54.]]
    } else if plan.river {
        vec![[30., 0.], [-32., -40.]]
    } else if plan.kit == "keep" && plan.sky == "volcanic" {
        vec![[0., 0.]]
    } else if plan.dispersed && plan.island {
        vec![[0., -62.], [-54., 32.], [54., 32.]]
    } else if plan.dispersed {
        vec![[5., -63.], [-34., 5.], [29., 59.]]
    } else {
        vec![[4., 10.]]
    };
    let trading = plan.kit == "town" && (plan.coast || plan.island);
    if matches!(plan.kit, "fishing" | "port") || trading {
        if let Some((town, jetty, turn)) = harbour(land, if trading { centers[0] } else { [69., 76.] }) {
            centers[0] = town;
            let (s, c) = turn.sin_cos();
            let along = |d, side| [jetty[0] + s * d + c * side, jetty[1] + c * d - s * side];
            let mut pier = Item::new("fishing/jetty", 11., jetty, turn);
            pier.sink = 0.66;
            let mut boat = Item::new("village/boat", 5., along(8.5, 0.), turn + TAU / 4.);
            boat.sink = 0.49;
            houses.extend([pier, boat]);
            if plan.kit == "port" {
                if let Some(at) = site(land, along(17., -19.), 8., |at, h| {
                    h < -1. && room(houses, at, 8.) && clear(land, at, 8., -20., -0.65)
                }) {
                    let mut ship = Item::new("village/ship", 16., at, turn + TAU / 4.);
                    ship.sink = 1.;
                    houses.push(ship);
                }
            }
            land.road(&[town, along(-7., 0.)], 2.6, Some(1));
            for (j, asset) in ["fishing/fishrack", "village/lamp", "fishing/nets", "fishing/lobsterpots"].into_iter().enumerate() {
                let at = along(-9. - 5. * (j / 2) as f64, if j % 2 == 0 { 3. } else { -3. });
                if land.height(at) > 0.75 {
                    land.flatten(at, 1.5);
                    houses.push(Item::new(asset, 2.6, at, turn));
                }
            }
        }
    }
    let focus = centers[0];
    let mut markets = Vec::new();
    for aim in centers {
        if parts.is_empty() {
            break;
        }
        let Some(town) = site(land, aim, 4., |at, h| h > 2. && clear(land, at, 4., 1., h + 2.)) else {
            continue;
        };
        let compact = plan.chain || plan.dispersed && !plan.river || plan.kit == "keep" && plan.sky == "volcanic";
        let mut street = vec![town];
        let before = houses.len();
        for j in 0..if compact { 9 } else { 15 } {
            let (asset, size) = parts[j % parts.len()];
            let radius = size * 0.53;
            for _ in 0..64 {
                let angle = chance(state);
                let (s, c) = sine_cosine(angle);
                let r = 10. + chance(state) * if compact { 16. } else { 26. };
                let at = [town[0] + r * s, town[1] + r * c];
                let h = land.height(at);
                if h < 1.5
                    || at.iter().any(|x| x.abs() > 115.)
                    || !clear(land, at, radius, 1.0_f64.max(h - 2.3), h + 2.3)
                    || !room(houses, at, radius)
                {
                    continue;
                }
                // Join the nearest street instead of drawing roads through adjacent houses.
                let join = *street.iter().min_by(|a, b| distance(**a, at).total_cmp(&distance(**b, at))).unwrap();
                let span = distance(at, join);
                if span < radius + 1.5 {
                    continue;
                }
                let along = |d: f64| std::array::from_fn(|k| join[k] + (at[k] - join[k]) * d / span);
                let end = span - radius;
                let route = (0..end.ceil() as usize).map(|t| along(t as f64));
                if route.clone().any(|p| land.height(p) < 1. || houses.iter().any(|o| distance(o.at, p) < o.size * 0.5 + 1.)) {
                    continue;
                }
                land.road(&[along(end), join], 2.8, Some(1));
                street.extend(route.skip(1).take_while(|p| distance(*p, at) >= radius + 1.));
                land.flatten(at, radius);
                houses.push(Item::new(asset, size, at, (at[0] - join[0]).atan2(at[1] - join[1])));
                break;
            }
        }
        if plan.kit == "town" && houses.len() > before {
            markets.push(town);
        }
    }
    if !markets.is_empty() {
        market(land, houses, &markets);
    }
    for j in 0..plan.dragons {
        let (s, c) = sine_cosine(j as f64 / plan.dragons as f64);
        let aim = [focus[0] + 54. * s, focus[1] + 54. * c];
        if let Some(at) = site(land, aim, 10., |at, h| {
            h > 2. && distance(at, focus) > 36. && room(houses, at, 11.) && clear(land, at, 10., (h - 5.).max(1.), h + 5.)
        }) {
            land.flatten(at, 10.);
            houses.push(Item::new("camp/dragon", 20., at, (at[0] - focus[0]).atan2(at[1] - focus[1])));
        }
    }
    if plan.flock {
        let pasture = houses.iter().find(|o| o.asset == "village/barn").map_or(focus, |o| o.at);
        for _ in 0..7 {
            let aim = [pasture[0] + 18. * chance(state) - 9., pasture[1] + 18. * chance(state) - 9.];
            if let Some(at) = site(land, aim, 1., |at, h| {
                h > 1. && room(houses, at, 0.8) && clear(land, at, 1., h - 0.3, h + 0.3)
            }) {
                houses.push(Item::new("village/sheep", 1.5, at, chance(state) * TAU));
            }
        }
    }
}

fn wild(plan: &Plan, land: &Land, houses: &[Item], state: &mut u64) -> Vec<Item> {
    let trees: &[&str] = match plan.sky {
        "arctic" => &["nature/snowy_0"],
        "jungle" => &["nature/palm_0", "nature/palm_0", "nature/broadleaf_1"],
        "autumn" => &["nature/autumn_0", "nature/broadleaf_0"],
        "desert" => &["nature/palm_0"],
        _ => &["nature/conifer_2", "nature/broadleaf_0", "nature/conifer_3", "nature/broadleaf_1"],
    };
    let mut items = Vec::new();
    let mut occupied = vec![false; land.heights.len()];
    for _ in 0..5500 {
        let i = (chance(state) * land.heights.len() as f64) as usize;
        let at = land.place(i);
        let h = land.heights[i];
        if occupied[i] || at.iter().any(|x| x.abs() > 124.) || h < 0.4 || land.paint[i] != 0 {
            continue;
        }
        let grove = noise(v(at[0], 0., at[1]) * 0.055, plan.seed.wrapping_add(8));
        let roll = chance(state);
        let steep = land.normal(i)[1] < 0.86;
        // Leave exposed cliffs between scree patches. A boulder on every
        // steep sample hides the terraces and the banks of the river.
        if steep && roll > 0.22 + 0.18 * grove {
            continue;
        }
        let (asset, size, sink) = if roll < 0.055 || steep {
            (["nature/rock_0", "nature/rock_1", "nature/rock_2"][i % 3], if steep && h > 6. { 4.8 } else { 1.9 }, 0.24)
        } else if grove < -0.12 || h < 1.5 || plan.sky == "volcanic" || plan.sky == "desert" && h > 3. {
            continue;
        } else if roll < 0.42 && plan.sky != "arctic" {
            ("nature/bush_0", 1.6, 0.14)
        } else {
            (trees[i % trees.len()], if plan.sky == "jungle" { 8.5 } else { 7. }, 0.22)
        };
        if plan.mixed && !asset.starts_with("nature/rock") && desert_weight(at, noise(v(at[0], 0., at[1]) * 0.09, plan.seed.wrapping_add(32))) > 0.5 {
            continue;
        }
        if houses.iter().any(|o| distance(at, o.at) < o.size * 0.54 + (size * 0.6 + 1.0_f64).max(1.8)) {
            continue;
        }
        let radius = if size >= 4. { 3 } else { 1 };
        for k in 0..=2 * radius {
            let start = i + (k * land.wide) - radius * (land.wide + 1);
            occupied[start..=start + 2 * radius].fill(true);
        }
        let mut item = Item::new(asset, if asset.starts_with("nature/rock") { 2.2 } else { size }, at, chance(state) * TAU);
        item.scale = (0.61 + chance(state) * 0.68) * size / item.size;
        item.sink = sink * item.scale;
        items.push(item);
    }
    items
}

// Reserve pads before publishing terrain. A generated roof can span 8.6 m,
// so keep its corners clear of buildings, trees, roads and water.
fn reserve(land: &mut Land, houses: &mut Vec<Item>, budget: usize) -> usize {
    if budget == 0 {
        return 0;
    }
    let start = houses.len();
    let mut roads = streets(land);
    let center = houses.iter().find(|item| !item.floating()).map_or([0., 0.], |item| item.at);
    for i in 0..budget {
        let aim = houses[..start].get(i * start / budget).map_or(center, |item| item.at);
        let Some(at) = site(land, aim, 6.2, |p, h| {
            h >= 1.5 && room(houses, p, 6.2) && clear(land, p, 6.2, (h - 2.8).max(0.8), h + 2.8)
                && roads.iter().all(|&road| distance(p, road) > 6.2)
                && (-6..=6).all(|z| (-6..=6).all(|x| land.height([p[0] + f64::from(x), p[1] + f64::from(z)]) > 0.5))
        }) else { continue };
        land.flatten(at, 6.2);
        roads.sort_by(|a, b| distance(*a, at).total_cmp(&distance(*b, at)));
        let mut face = aim;
        let open = |a: Point, b: Point| {
            let n = distance(a, b).ceil().max(1.) as usize;
            (0..=n).all(|i| {
                let p = std::array::from_fn(|k| a[k] + (b[k] - a[k]) * i as f64 / n as f64);
                land.height(p) > 1. && room(houses, p, 0.)
            })
        };
        // Prefer a straight path, then try a bend around the nearest buildings.
        let mut route = None;
        'search: for offset in [0., -4., 4., -8., 8., -12., 12.] {
            for &join in &roads {
                let span = distance(at, join);
                if span > 34. {
                    break;
                }
                let middle = [(at[0]+join[0])*0.5 + (join[1]-at[1])*offset/span,
                              (at[1]+join[1])*0.5 - (join[0]-at[0])*offset/span];
                if open(at, middle) && open(middle, join) {
                    route = Some((middle, join));
                    break 'search;
                }
            }
        }
        if let Some((middle, join)) = route {
            let start = std::array::from_fn(|k| at[k] + (middle[k] - at[k]) * 3. / distance(at, middle));
            land.road(&[start, middle, join], 2.4, Some(1));
            face = middle;
            roads = streets(land);
        }
        houses.push(Item::new("landmark", 12., at, (at[0] - face[0]).atan2(at[1] - face[1])));
    }
    houses.len() - start
}

// Staging is beside the destination so that even a regeneration replaces the
// old folder in one operation. A watcher can follow the work before that.
#[derive(Clone, Copy, Default)]
pub(super) enum Detail {
    Terrain,
    Settlement,
    #[default]
    Full,
}

#[derive(Default)]
pub(super) struct Options {
    pub models: usize,
    detail: Detail,
    triangle_limit: Option<u64>,
    skirmish: bool,
}

impl Options {
    pub fn read(args: &Value) -> Result<Self, String> {
        let detail = match args.get("detail").and_then(Value::as_str).unwrap_or("full") {
            "terrain" => Detail::Terrain,
            "settlement" => Detail::Settlement,
            "full" => Detail::Full,
            _ => return Err("choose terrain, settlement or full detail".into()),
        };
        let models = args["models"].as_u64().unwrap_or(0).min(30) as usize;
        if models > 0 && matches!(detail, Detail::Terrain) {
            return Err("landmarks require settlement or full detail".into());
        }
        let triangle_limit = args.get("triangle_limit").map(|v| v.as_u64().ok_or("triangle_limit must be nonnegative")).transpose()?;
        let skirmish = args.get("skirmish").map(|v| v.as_bool().ok_or("skirmish must be true or false")).transpose()?.unwrap_or(false);
        Ok(Self { models, detail, triangle_limit, skirmish })
    }
}

// All world meshes pass through stood::pack. Index counts describe base geometry,
// before visibility, LOD and shadow passes. Terrain has its own live cost.
fn triangles(model: &[u8]) -> Option<u64> {
    let end = 20 + super::stood::word(model, 12)?;
    let doc: Value = serde_json::from_slice(model.get(20..end)?).ok()?;
    let count = doc["accessors"][3]["count"].as_u64()?;
    (count > 0 && count % 3 == 0).then_some(count / 3)
}

fn geometry(about: &Value) -> Value {
    let models = &about["models"];
    let places = about["places"].as_array().unwrap();
    let unique: u64 = models.as_object().unwrap().values().map(|m| m["triangles"].as_u64().unwrap()).sum();
    let placed: u64 = places.iter().map(|p| models[p[0].as_str().unwrap()]["triangles"].as_u64().unwrap()).sum();
    json!({"models":models.as_object().unwrap().len(), "placements":places.len(),
        "unique_triangles":unique, "placed_triangles":placed})
}

pub(super) fn generate(
    asked: &Asked,
    home: &Path,
    options: Options,
    mut observe: impl FnMut(&Path) -> Result<(), String>,
) -> Result<(String, Vec<String>, Value), String> {
    let budget = options.models;
    let parent = asked.project.join("worlds");
    own::make_folder(&parent)?;
    let to = parent.join(asked.name);
    let mut populated = false;
    let mut unavailable = Vec::new();
    let mut adding_landscape = false;
    let old = if to.exists() {
        let bytes = own::read(&to.join("world.json")).map_err(|e| e.to_string())?;
        let previous: Value = serde_json::from_slice(&bytes).map_err(|e| e.to_string())?;
        populated = previous["models"].as_object().is_some_and(|m| !m.is_empty());
        adding_landscape = previous["detail"] == "settlement" && matches!(options.detail, Detail::Full);
        unavailable = previous["missing_kits"].as_array().cloned().unwrap_or_default();
        if previous["schema"] != "command.world.v1" {
            return Err(format!("{} is not a world", to.display()));
        }
        if previous["edited"] == true {
            return Err("saved edits in this world. Use a new name to keep both versions".into());
        }
        if populated && (matches!(options.detail, Detail::Terrain)
            || matches!(options.detail, Detail::Settlement) && previous["detail"] != "settlement") {
            return Err("use a new name for a reduced preview of a populated world".into());
        }
        Some(bytes)
    } else {
        None
    };
    let hidden = parent.join(".generating");
    own::make_folder(&hidden)?;
    let bench = own::Bench::in_folder(&hidden)?;
    let work = bench.path("");
    own::write(&work.join(".gdignore"), "")?;
    let marker = parent.join(format!(".{}.live", asked.name));
    if marker.exists() && !own::read_text(&marker).is_ok_and(|text| text.starts_with("ces-bench-")) {
        return Err(format!("{} is in use", marker.display()));
    }
    let plan = Plan::new(asked.words, asked.seed);
    let mut land = plan.terrain();
    let mut state = asked.seed;
    let mut houses = Vec::new();
    settle(&plan, &mut land, &mut houses, &mut state);
    let count = reserve(&mut land, &mut houses, budget);
    if budget > 0 && count == 0 {
        return Err("no dry ground for a landmark, kept the previous world".into());
    }
    let bytes: Vec<u8> = land.heights.iter().flat_map(|h| h.to_le_bytes()).collect();
    own::write(&work.join("heights.f32"), &bytes)?;
    let paint_hash = paint(&plan, &land, &work)?;
    let low = land.heights.iter().copied().fold(f32::MAX, f32::min);
    let high = land.heights.iter().copied().fold(f32::MIN, f32::max);
    let soil = match plan.sky {
        "desert" => "sand",
        "volcanic" => "stone",
        _ => "grass",
    };
    let mut about = json!({"schema":"command.world.v1","name":asked.name,"sentence":asked.words,"seed":asked.seed,
        "points":land.wide,"metres":256,"sky":plan.sky,"light":plan.light,"water":low<0.,"sea":plan.island||plan.coast,
        "low":low,"high":high,"lava":plan.sky=="volcanic","surfaces":[soil,"dirt","stone","snow"],"models":{},"places":[]});
    about["focus"] = json!(houses.iter().find(|h| !h.floating()).map_or([0.,0.], |h| h.at));
    about["detail"] = json!(match options.detail {
        Detail::Terrain => "terrain",
        Detail::Settlement => "settlement",
        Detail::Full => "full",
    });
    let mut steps = vec![];
    let library = match home.join("kits").real() {
        Ok(path) => Some(path),
        Err(e) if e.kind() == std::io::ErrorKind::NotFound => None,
        Err(e) => return Err(e.to_string()),
    };
    if options.skirmish {
        let route = crate::world_land::route(&land.heights).ok_or("No connected dry starts. Choose a gentler seed or edit in World Builder.")?;
        about["skirmish"] = json!(true);
        steps.push(format!("two bases joined by a {} m route", (route.len()-1)*4));
    }
    let landscape = checksum(format!("{}-{:?}-{}", checksum(&bytes), paint_hash, about).as_bytes());
    let result = (|| {
        let mut show = |about: &mut Value, stage: &str| -> Result<(), String> {
            about["stage"] = json!(stage);
            let text = about.to_string();
            own::write(&work.join("world.json"), &text)?;
            own::write(&work.join("world.rev"), format!("{:08x}-{:08x}", landscape, checksum(text.as_bytes())))?;
            if stage == "terrain" {
                own::write(&marker, work.file_name().unwrap().as_encoded_bytes())?;
            }
            observe(&work)
        };
        show(&mut about, "terrain")?;
        steps.push(format!("terrain, {} m across", land.wide - 1));
        let plants = if matches!(options.detail, Detail::Full) { wild(&plan, &land, &houses, &mut state) } else { vec![] };
        let sites = houses.split_off(houses.len() - count);
        if matches!(options.detail, Detail::Terrain) {
            houses.clear();
        }
        let mut missing = Vec::new();
        let mut lost_kit = false;
        for (stage, items) in [("settlement", houses), ("landscape", plants)] {
            if items.is_empty() {
                continue;
            }
            let mut groups: BTreeMap<_, Vec<_>> = BTreeMap::new();
            for item in items {
                groups.entry(item.key()).or_default().push(item);
            }
            for (name, group) in groups {
                let first = &group[0];
                let asset = first.asset;
                let local = format!(".world-models/{asset}.glb");
                let custom = match own::read(&asked.project.join(&local)) {
                    Ok(bytes) => Some(bytes),
                    Err(e) if e.kind() == std::io::ErrorKind::NotFound => None,
                    Err(e) => return Err(format!("{local}: {e}")),
                };
                let original = if name.contains("_tree_") || name.contains("_low_") { "plant" } else { asset.rsplit('/').next().unwrap() };
                let (kind, model) = if let Some(bytes) = &custom {
                    (original, super::stood::project(bytes, first.size).map_err(|e| format!("{local}: {e}"))?)
                } else if let Some(model) = super::landmark::regional(asset, plan.japan, plan.sky == "arctic", first.size)? {
                    model
                } else {
                    let data = library.as_ref().map(|base| own::read(&base.join(format!("{asset}.glb"))));
                    let data = match data {
                        Some(Ok(data)) => data,
                        Some(Err(e)) if e.kind() != std::io::ErrorKind::NotFound => return Err(format!("{asset}: {e}")),
                        _ => {
                            // The first landscape pass can discover missing vegetation
                            // without losing anything from the settlement preview.
                            if !(unavailable.iter().any(|v| v.as_str() == Some(asset)) || adding_landscape && stage == "landscape") {
                                lost_kit = true;
                            }
                            missing.push(asset);
                            continue;
                        }
                    };
                    (original, stood(&data, first.size).map_err(|e| format!("{asset}: {e}"))?)
                };
                let file = format!("models/{name}.glb");
                own::write(&work.join(&file), &model)?;
                let faces = triangles(&model).ok_or_else(|| format!("invalid mesh {name}"))?;
                about["models"][&name] = json!({"file":file,"kind":kind,"wide":first.size,"revision":checksum(&model),"triangles":faces,"floating":first.floating(),"sink":first.sink});
                if let Some(bytes) = custom {
                    use sha2::{Digest, Sha256};
                    about["models"][&name]["source"] = json!({"file":local,"sha256":format!("{:x}",Sha256::digest(&bytes))});
                }
                for item in group {
                    let round = |a: f64| (a * 10000.).round() / 10000.;
                    about["places"].as_array_mut().unwrap().push(json!([
                        name,
                        item.at[0],
                        item.at[1],
                        round(item.turn),
                        u8::from(item.floating()),
                        round(item.sink),
                        round(item.scale)
                    ]));
                }
                show(&mut about, stage)?;
            }
            steps.push(format!("{stage}, {} placements so far", about["places"].as_array().unwrap().len()));
        }
        if populated && lost_kit {
            return Err(format!("missing {}, kept the previous world", missing.join(", ")));
        }
        if !missing.is_empty() {
            about["missing_kits"] = json!(missing);
            steps.push(format!("unavailable local models: {}", missing.join(", ")));
        }
        // The Worlds viewer frames each new model. Leave it on the first
        // requested building, including when reopening a finished pack.
        if count > 0 {
            let revision = own::file(&work.join("world.rev")).map_err(|e| e.to_string())?;
            let designs = super::landmark::infer(home, asked, count, &revision)?;
            for (i, (item, design)) in sites.into_iter().zip(designs).enumerate().rev() {
                let model = design.glb()?;
                let name = format!("world_village_{}_ai_{i}", design.kind);
                let file = format!("models/{name}.glb");
                own::write(&work.join(&file), &model)?;
                let faces = triangles(&model).ok_or_else(|| format!("invalid mesh {name}"))?;
                about["models"][&name] = json!({"file":file,"kind":design.kind,"wide":8.6,"revision":checksum(&model),"design":design.description(),"triangles":faces,"floating":item.floating(),"sink":item.sink});
                about["places"].as_array_mut().unwrap().push(json!([name,item.at[0],item.at[1],item.turn,0,item.sink,1.0]));
                show(&mut about, "settlement")?;
            }
            steps.push(format!("{count} locally designed landmarks (budget {budget})"));
        }
        about["geometry"] = geometry(&about);
        if let Some(limit) = options.triangle_limit {
            let placed = about["geometry"]["placed_triangles"].as_u64().unwrap();
            if placed > limit {
                return Err(format!("{placed} placed model triangles exceed limit {limit}. World not published"));
            }
        }
        show(&mut about, "ready")?;
        if let Some(previous) = &old {
            if own::read(&to.join("world.json")).as_ref().ok() != Some(previous) {
                return Err("world edited during generation, kept the edit".into());
            }
        }
        bench.publish(&to, old.is_some())
    })();
    let cleanup = own::unmark(&marker, work.file_name().unwrap().as_encoded_bytes());
    result?;
    cleanup?;
    Ok((format!("worlds/{}", asked.name), steps, about))
}

#[cfg(test)]
mod tests {
    use super::*;

    fn layout(words: &str, seed: u64) -> (Land, Vec<Item>) {
        let plan = Plan::new(words, seed);
        let mut land = plan.terrain();
        let mut items = vec![];
        let mut state = seed;
        settle(&plan, &mut land, &mut items, &mut state);
        for (i, item) in items.iter().enumerate() {
            if !item.floating() {
                assert!(land.height(item.at) > 0., "{words} {seed} {}", item.asset);
            }
            for other in &items[..i] {
                assert!(distance(item.at, other.at) >= (item.size + other.size) * 0.5, "{words} {seed} {} {}", item.asset, other.asset);
            }
        }
        (land, items)
    }

    #[test]
    fn landmark_entrances_face_a_dry_connection_to_the_street() {
        let mut land = Land::new([256.; 2], 1.);
        land.heights.fill(4.);
        land.road(&[[-20., 16.], [20., 16.]], 2., Some(1));
        let mut houses = vec![];
        assert_eq!(reserve(&mut land, &mut houses, 2), 2);
        assert!(distance(houses[0].at, houses[1].at) > 13.);
        assert!(streets(&land).iter().any(|&p| distance(houses[0].at, p) < 4.));
        assert!(houses[0].turn.cos() < -0.99);
        land.heights.fill(-1.);
        assert_eq!(reserve(&mut land, &mut houses, 1), 0);
    }

    #[test]
    fn mixed_farmland_has_water_and_livestock() {
        for seed in [1, 7, 42, 2026] {
            let (land, items) = layout("snow and desert, a medieval village with bodies of water and animals", seed);
            let (valley, _) = layout("a mountain valley dotted with villages", seed);
            assert!(land.heights != valley.heights);
            assert!(land.heights.iter().filter(|&&h| h < 0.).count() > 2000);
            assert!(items.iter().filter(|o| o.asset == "village/sheep").count() >= 4);
            assert!(valley.heights.iter().all(|h| *h > 0.));
        }
    }

    #[test]
    fn separate_towns_on_one_island() {
        for seed in [1, 7, 42, 2026] {
            let (_, items) = layout("multiple Japanese-style towns on an island", seed);
            let halls: Vec<_> = items.iter().filter(|o| o.asset == "town/pavilion").collect();
            assert!(halls.len() >= 3);
            assert!(halls.iter().any(|a| halls.iter().any(|b| distance(a.at, b.at) > 85.)));
            assert!(!items.iter().any(|o| o.asset == "village/church"));
        }
    }

    #[test]
    fn coastal_towns_have_trade_and_inland_towns_keep_dry() {
        for seed in [1, 7, 42, 2026] {
            let (land, items) = layout("multiple towns on an island", seed);
            let boat = items.iter().find(|o| o.asset == "village/boat").unwrap();
            assert!(clear(&land, boat.at, 3., -20., -0.6));
            let roads: Vec<_> = land.paint.iter().enumerate().filter(|(_, p)| **p == 1).map(|(i, _)| land.place(i)).collect();
            let stalls: Vec<_> = items.iter().filter(|o| o.asset == "village/stall").collect();
            assert!(stalls.len() >= 2);
            for stall in stalls {
                let gap = roads.iter().map(|&p| distance(p, stall.at)).fold(f64::MAX, f64::min);
                assert!(gap >= stall.size * 0.5 && gap < 5.);
            }
            let (_, inland) = layout("a town on the plains", seed);
            assert!(!inland.iter().any(Item::floating));
        }
    }

    #[test]
    fn landmarks_fit_their_setting() {
        for seed in [1, 7, 42, 2026] {
            let (land, port) = layout("tropical island pirate stronghold", seed);
            assert!(land.height([-91., -78.]) > 0. && land.height([-67., -63.]) < 0.);
            assert!(!port.iter().any(|o| o.asset == "village/crates"));
            let ship = port.iter().find(|o| o.asset == "village/ship").unwrap();
            assert!(ship.floating() && clear(&land, ship.at, ship.size * 0.5, -20., -0.6));
            assert!(port.iter().any(|o| o.asset == "fishing/jetty"));
            let (_, camp) = layout("desert camp surrounded by massive dragons", seed);
            let dragons: Vec<_> = camp.iter().filter(|o| o.asset == "camp/dragon").collect();
            assert!(dragons.len() >= 3);
            assert!(dragons.iter().all(|o| o.size >= 16. && distance(o.at, [4., 10.]) > 35.));
            let (_, lair) = layout("a volcanic demon lair with lava", seed);
            assert!(lair.iter().any(|o| o.asset == "keep/portal"));
        }
    }

    #[test]
    fn distinct_landforms_from_the_gallery() {
        let camp = Plan::new("a desert nomad camp by a rocky canyon", 7);
        let dune = Plan::new("a camp among huge dunes and stepped sandstone terraces", 7);
        assert_ne!(camp.terrain(), dune.terrain());
        let rocks = wild(&camp, &camp.terrain(), &[], &mut 7);
        assert!(rocks.iter().all(|o| o.asset.starts_with("nature/rock")));
        assert!(rocks.len() < 1000);
        let grove = Plan::new("a snowy village with a frozen lake", 7);
        assert!(grove.terrain().height([-32., 33.]) < 0.);
        let green = Plan::new("medieval village in a rocky green valley", 7);
        assert!(green.terrain().heights.iter().all(|h| *h > 0.));
        assert_eq!(Plan::new("village with desert and snow-capped mountains", 7).sky, "temperate");
        assert!(Plan::new("a seaside village", 7).coast);
        assert!(Plan::new("towns on the seashore", 7).coast);
        assert!(!Plan::new("a seasonal mountain village", 7).coast);
    }

    #[test]
    fn fishing_has_a_dry_landing_and_a_clear_berth() {
        for (words, seed) in
            [("a fishing village on a jungle island", 7), ("a fishing village at sunset", 7), ("fishing village", u64::MAX)]
        {
            let plan = Plan::new(words, seed);
            let mut land = plan.terrain();
            let mut items = vec![];
            let mut state = seed;
            settle(&plan, &mut land, &mut items, &mut state);
            let pier = items.iter().find(|o| o.asset == "fishing/jetty").unwrap();
            let boat = items.iter().find(|o| o.asset == "village/boat").unwrap();
            let (s, c) = pier.turn.sin_cos();
            let h = |d| land.height([pier.at[0] + s * d, pier.at[1] + c * d]);
            assert!(h(-5.5) > 0. && h(5.5) < 0.);
            assert!(clear(&land, boat.at, 3., -20., -0.6));
            assert!(items.iter().all(|o| o.floating() || land.height(o.at) > 0.));
            assert!(land.paint.contains(&1));
        }
    }

    #[test]
    fn preview_is_complete_private_and_disposable() {
        let game = own::Bench::new().unwrap();
        let project = game.path("");
        let kits = game.path("missing");
        let ask = Asked { project: &project, name: "bay", words: "winter island", seed: 7 };
        let marker = game.path("worlds/.bay.live");
        let manifest = game.path("worlds/bay/world.json");
        let before = br#"{"schema":"command.world.v1","models":{}}"#;
        own::write(&manifest, before).unwrap();
        let mut revisions = vec![];
        let cancelled = generate(&ask, &kits, Options::default(), |p| {
            assert_eq!(own::read(&manifest).unwrap(), before);
            assert_eq!(game.path("worlds/.generating").join(own::read_text(&marker).unwrap()), p);
            assert_eq!(own::read(&p.join("heights.f32")).unwrap().len(), 257 * 257 * 4);
            for file in ["ground.png", "kinds.png"] {
                assert!(own::read(&p.join(file)).unwrap().starts_with(b"\x89PNG\r\n\x1a\n"));
            }
            assert!(super::super::game::all_files(&project).iter().all(|(f, _)| !f.starts_with(p)));
            revisions.push(own::read_text(&p.join("world.rev")).unwrap());
            if revisions.len() == 2 {
                return Err("cancelled".into());
            }
            Ok(())
        });
        assert_eq!(cancelled.unwrap_err(), "cancelled");
        assert_ne!(revisions[0], revisions[1]);
        assert_eq!(own::read(&manifest).unwrap(), before);
        assert!(!marker.exists());
        assert!(own::list(&game.path("worlds/.generating")).unwrap().is_empty());
        generate(&ask, &kits, Options::default(), |_| Ok(())).unwrap();
        assert_eq!(own::read_text(&game.path("worlds/bay/world.rev")).unwrap(), revisions[1]);
        let ready: Value = serde_json::from_slice(&own::read(&manifest).unwrap()).unwrap();
        assert_eq!(ready["stage"], "ready");
        assert_eq!(ready["sky"], "arctic");
        let populated = br#"{"schema":"command.world.v1","models":{"palm":{}}}"#;
        own::write(&manifest, populated).unwrap();
        assert!(generate(&ask, &kits, Options::default(), |_| Ok(())).unwrap_err().contains("kept the previous world"));
        assert_eq!(own::read(&manifest).unwrap(), populated);
        own::write(&marker.join("keep"), "user data").unwrap();
        assert!(generate(&ask, &kits, Options::default(), |_| Ok(())).is_err());
        assert_eq!(own::read_text(&marker.join("keep")).unwrap(), "user data");
    }

    #[test]
    fn project_art_overrides_regional_dressing_without_changing_the_shared_kit() {
        let game = own::Bench::new().unwrap();
        let project = game.path("");
        let kits = game.path("makers");
        let ask = Asked { project: &project, name: "bay", words: "Japanese seaside island town", seed: 7 };
        let path = game.path(".world-models/town/pavilion.glb");
        let shared = kits.join("kits/town/pavilion.glb");
        let (_, model) = super::super::landmark::regional("town/house", true, false, 8.).unwrap().unwrap();
        own::write(&shared, b"unchanged").unwrap();
        own::write(&path, &model).unwrap();
        generate(&ask, &kits, Options::default(), |_| Ok(())).unwrap();
        let manifest = game.path("worlds/bay/world.json");
        let before = own::read(&manifest).unwrap();
        let saved: Value = serde_json::from_slice(&before).unwrap();
        let source = &saved["models"]["world_village_pavilion"]["source"];
        assert_eq!(source["file"], ".world-models/town/pavilion.glb");
        assert_eq!(source["sha256"].as_str().unwrap().len(), 64);
        let mesh = own::read(&game.path("worlds/bay/models/world_village_pavilion.glb")).unwrap();
        let len = super::super::stood::word(&mesh, 12).unwrap();
        // The first foundation corner is at the back (+Z), opposite the steps.
        let z = 28 + len + 8;
        assert!(f32::from_le_bytes(mesh[z..z + 4].try_into().unwrap()) > 3.);
        assert_eq!(own::read(&shared).unwrap(), b"unchanged");
        assert!(!super::super::game::all_files(&project).iter().any(|(f, _)| *f == path));
        own::write(&path, b"bad model").unwrap();
        assert!(generate(&ask, &kits, Options::default(), |_| Ok(())).is_err());
        assert_eq!(own::read(&manifest).unwrap(), before);
    }

    #[test]
    fn review_stages_share_land_and_keep_the_last_accepted_version() {
        let game = own::Bench::new().unwrap();
        let project = game.path("");
        let ask = Asked { project: &project, name: "main", words: "Japanese seaside island town", seed: 7 };
        let run = |args| generate(&ask, &game.path("empty"), Options::read(&args)?, |_| Ok(())).map(|r| r.2);
        assert!(run(json!({"detail":"low"})).is_err());
        assert!(run(json!({"triangle_limit":-1})).is_err());
        let terrain = run(json!({"detail":"terrain","triangle_limit":0})).unwrap();
        let heights = game.path("worlds/main/heights.f32");
        let first = own::read(&heights).unwrap();
        assert_eq!(terrain["geometry"]["placements"], 0);
        let town = run(json!({"detail":"settlement"})).unwrap();
        assert_eq!(town["focus"], terrain["focus"]);
        assert_eq!(own::read(&heights).unwrap(), first);
        let stat = &town["geometry"];
        assert!(stat["placed_triangles"].as_u64().unwrap() > 0);
        let path = game.path("worlds/main/world.json");
        let saved = own::read(&path).unwrap();
        assert!(run(json!({"triangle_limit":0})).unwrap_err().contains("exceed"));
        assert_eq!(own::read(&path).unwrap(), saved);
        assert!(!game.path("worlds/.main.live").exists());
        let mut full = run(json!({})).unwrap();
        assert_eq!(own::read(&heights).unwrap(), first);
        assert_eq!(full, run(json!({})).unwrap());
        full["edited"] = json!(true);
        own::write(&path, full.to_string()).unwrap();
        assert!(run(json!({})).unwrap_err().contains("saved edits"));
        assert_eq!(own::read_text(&path).unwrap(), full.to_string());
        assert_eq!(geometry(&json!({"models":{"a":{"triangles":12}},"places":vec![["a"];100]})),
            json!({"models":1,"placements":100,"unique_triangles":12,"placed_triangles":1200}));
    }

    #[test]
    fn competing_writers_do_not_share_a_world() {
        let game = own::Bench::new().unwrap();
        let lock = own::lock(&game.path("worlds/.bay.lock")).unwrap();
        lock.try_lock().unwrap();
        let ask = Asked { project: &game.path(""), name: "bay", words: "island", seed: 7 };
        assert!(super::super::make::world(&ask, Options::default()).unwrap_err().contains("already"));
    }
}
