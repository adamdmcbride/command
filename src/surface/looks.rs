//! What each surface looks like, dot by dot.
use super::noise::{cells, hash, mix, noise, rich, smooth};
use super::Dot;
use crate::numbers::sine;

pub struct At {
    pub u: f64,
    pub v: f64,
    pub seed: u32,
    pub color: [f64; 3],
    pub worn: f64,
}
impl At {
    fn rich(&self, wide: i64, tall: i64, times: u32, salt: u32) -> f64 {
        rich(self.u, self.v, wide, tall, times, self.seed.wrapping_mul(977).wrapping_add(salt))
    }
    fn noise(&self, wide: i64, tall: i64, salt: u32) -> f64 {
        noise(self.u, self.v, wide, tall, self.seed.wrapping_mul(977).wrapping_add(salt))
    }
    fn cells(&self, many: i64, salt: u32) -> (f64, f64, f64) {
        cells(self.u, self.v, many, many, self.seed.wrapping_mul(977).wrapping_add(salt))
    }
    /// Its colour, lighter or darker.
    fn dot(&self, light: f64, high: f64, rough: f64) -> Dot {
        Dot { color: self.color.map(|c| c * light), high, rough, metal: 0.0, glow: 0.0 }
    }
}

impl Dot {
    fn toward(mut self, color: [f64; 3], much: f64) -> Dot {
        for (c, to) in self.color.iter_mut().zip(color) {
            *c = mix(*c, to, much.clamp(0.0, 1.0));
        }
        self
    }
    /// Dirt where it is low and in patches.
    fn dirty(self, at: &At, low: f64) -> Dot {
        let patch = smooth(-0.1, 0.5, at.rich(3, 3, 5, 900));
        let much = at.worn * (0.55 * patch + 0.45 * low.clamp(0.0, 1.0)) * 0.75;
        let mut out = self.toward([0.16, 0.13, 0.09], much);
        out.rough = mix(out.rough, 0.95, much);
        out.metal *= 1.0 - much * 0.6;
        out
    }
    /// Rust instead, so much of it.
    fn rusty(self, at: &At, much: f64) -> Dot {
        let grain = at.rich(24, 24, 4, 920);
        let mut out = self.toward([0.42 + 0.16 * grain, 0.19 + 0.09 * grain, 0.07 + 0.03 * grain], much);
        out.metal *= 1.0 - 0.9 * much;
        out.rough = mix(out.rough, 0.92, much);
        out.high += much * (0.6 + 1.2 * grain);
        out
    }
}

pub struct Look {
    pub name: &'static str,
    pub color: [f64; 3],
    /// How wide one square is.
    pub metres: f64,
    pub dot: fn(&At) -> Dot,
}

pub fn named(name: &str) -> Option<&'static Look> {
    LOOKS.iter().find(|look| look.name == name)
}

pub const NAMES: [&str; 24] = {
    let mut names = [""; 24];
    let mut i = 0;
    while i < 24 {
        names[i] = LOOKS[i].name;
        i += 1;
    }
    names
};

const LOOKS: [Look; 24] = [
    Look { name: "wood", color: [0.50, 0.35, 0.22], metres: 1.0, dot: wood },
    Look { name: "planks", color: [0.50, 0.35, 0.22], metres: 1.2, dot: planks },
    Look { name: "brick", color: [0.55, 0.25, 0.18], metres: 1.0, dot: brick },
    Look { name: "tiles", color: [0.75, 0.78, 0.78], metres: 1.0, dot: tiles },
    Look { name: "stone", color: [0.46, 0.44, 0.41], metres: 2.0, dot: stone },
    Look { name: "cobbles", color: [0.44, 0.42, 0.40], metres: 1.5, dot: cobbles },
    Look { name: "concrete", color: [0.56, 0.55, 0.53], metres: 2.0, dot: concrete },
    Look { name: "metal", color: [0.66, 0.67, 0.69], metres: 1.0, dot: metal },
    Look { name: "rust", color: [0.45, 0.45, 0.46], metres: 1.5, dot: rust },
    Look { name: "plates", color: [0.50, 0.53, 0.56], metres: 2.0, dot: plates },
    Look { name: "grass", color: [0.28, 0.42, 0.13], metres: 2.0, dot: grass },
    Look { name: "dirt", color: [0.36, 0.26, 0.17], metres: 2.0, dot: dirt },
    Look { name: "sand", color: [0.78, 0.66, 0.46], metres: 2.0, dot: sand },
    Look { name: "snow", color: [0.93, 0.95, 0.98], metres: 2.0, dot: snow },
    Look { name: "marble", color: [0.90, 0.89, 0.87], metres: 1.5, dot: marble },
    Look { name: "leather", color: [0.36, 0.20, 0.12], metres: 0.4, dot: leather },
    Look { name: "cloth", color: [0.35, 0.40, 0.52], metres: 0.3, dot: cloth },
    Look { name: "lava", color: [0.14, 0.12, 0.11], metres: 2.0, dot: lava },
    Look { name: "blocks", color: [0.50, 0.48, 0.45], metres: 1.6, dot: rough_blocks },
    Look { name: "shingles", color: [0.42, 0.30, 0.20], metres: 1.2, dot: shingles },
    Look { name: "thatch", color: [0.62, 0.50, 0.28], metres: 1.2, dot: thatch },
    Look { name: "plaster", color: [0.85, 0.79, 0.68], metres: 2.0, dot: plaster },
    Look { name: "crag", color: [0.50, 0.48, 0.44], metres: 2.5, dot: crag },
    Look { name: "bark", color: [0.34, 0.25, 0.18], metres: 1.0, dot: bark },
];

/// Grain that runs down the square, the same in every board with the same salt.
fn grain(at: &At, rings: i64, salt: u32) -> (f64, f64, f64) {
    let bend = at.rich(3, 1, 2, salt);
    let x = at.u * rings as f64 + 2.2 * bend + 0.25 * at.rich(3, 3, 3, salt + 3) + hash(1, 2, salt) * 5.0;
    let t = x - x.floor();
    let ring = smooth(0.0, 0.75, t) * (1.0 - smooth(0.9, 1.0, t)); // slowly darker, then a sharp step back
    (ring, at.noise(150, 5, salt + 1), at.rich(40, 2, 2, salt + 2))
}
fn wood(at: &At) -> Dot {
    let (ring, fibre, streak) = grain(at, 9, 10);
    let pore = smooth(0.35, 0.7, fibre);
    let light = 1.08 - 0.24 * ring - 0.14 * pore + 0.14 * streak;
    at.dot(light, -0.5 * ring - 0.9 * pore, 0.52 + 0.15 * ring + 0.12 * pore).dirty(at, pore)
}
fn planks(at: &At) -> Dot {
    let x = at.u * 8.0;
    let board = x.floor();
    let start = hash(board as i64, 0, at.seed ^ 31);
    let y = at.v * 2.0 + start * 2.0;
    let piece = y.floor().rem_euclid(2.0);
    let id = (board * 2.0 + piece) as u32;
    let edge = (x - board).min(board + 1.0 - x) * 0.125; // in squares
    let end = (y - y.floor()).min(y.floor() + 1.0 - y) * 0.5;
    let rag = 0.0012 * at.noise(30, 30, 41);
    let gap = 1.0 - smooth(0.002, 0.0055, edge.min(end) + rag);
    let (ring, fibre, streak) = grain(at, 14, 50 + id * 7);
    let pore = smooth(0.35, 0.7, fibre);
    let tint = 0.82 + 0.36 * hash(i64::from(id), 5, at.seed);
    let nail_x = ((x - board) - 0.5).abs() - 0.27;
    let nail = 1.0 - smooth(0.0028, 0.0042, ((nail_x * 0.125) * (nail_x * 0.125) + (end - 0.02) * (end - 0.02)).sqrt());
    let mut out = at.dot(tint * (1.1 - 0.3 * ring - 0.14 * pore + 0.16 * streak), -0.5 * ring - 0.8 * pore - 7.0 * gap, 0.62 + 0.12 * ring);
    out = out.toward([0.05, 0.04, 0.03], gap).toward([0.2, 0.19, 0.18], nail);
    out.metal = nail * 0.8;
    out.high -= nail * 1.5;
    out.dirty(at, gap + 0.4 * pore)
}
/// Rows of blocks, every other one moved half: how far in from the nearest edge (in squares), and the block's number.
fn blocks(at: &At, wide: f64, tall: f64, moved: f64) -> (f64, i64) {
    let y = at.v * tall;
    let row = y.floor();
    let x = at.u * wide + if row % 2.0 == 1.0 { moved } else { 0.0 };
    let column = x.floor();
    let in_x = (x - column).min(column + 1.0 - x) / wide;
    let in_y = (y - row).min(row + 1.0 - y) / tall;
    let id = (row * wide + column.rem_euclid(wide)) as i64;
    // round corners
    let r = 0.012;
    let (a, b) = ((r - in_x).max(0.0), (r - in_y).max(0.0));
    (if a > 0.0 && b > 0.0 { r - (a * a + b * b).sqrt() } else { in_x.min(in_y) }, id)
}
fn brick(at: &At) -> Dot {
    let (inside, id) = blocks(at, 4.0, 12.0, 0.5);
    let chip = at.rich(16, 16, 4, 60);
    let face = smooth(0.003, 0.0095, inside + 0.004 * chip * (0.5 + at.worn));
    let tint = hash(id, 1, at.seed);
    let spots = at.rich(40, 40, 3, 61);
    let light = 0.8 + 0.4 * tint + 0.2 * spots;
    let mut out = at.dot(light, face * (9.0 + 1.5 * hash(id, 2, at.seed)) + 1.4 * spots, 0.86);
    if hash(id, 3, at.seed) > 0.85 {
        out = out.toward([0.2, 0.15, 0.14], 0.45); // some are burnt
    }
    let lime = 0.56 + 0.1 * at.rich(60, 60, 2, 62);
    out.toward([lime, lime * 0.97, lime * 0.91], 1.0 - face).dirty(at, 1.0 - face)
}
fn tiles(at: &At) -> Dot {
    let (inside, id) = blocks(at, 4.0, 4.0, 0.0);
    let face = smooth(0.003, 0.007, inside);
    let glaze = at.rich(6, 6, 3, 70);
    let light = 0.94 + 0.1 * hash(id, 1, at.seed) + 0.04 * glaze;
    let mut out = at.dot(light, face * 4.0 + 0.25 * glaze, 0.14 + 0.06 * glaze);
    out.rough = mix(0.9, out.rough, face);
    let grout = 0.42 + 0.06 * at.rich(50, 50, 2, 71);
    out.toward([grout; 3], 1.0 - face).dirty(at, 1.0 - face)
}
fn stone(at: &At) -> Dot {
    let big = at.rich(3, 3, 7, 80);
    let warped = At { u: at.u + 0.06 * at.rich(4, 4, 3, 81), v: at.v + 0.06 * at.rich(4, 4, 3, 82), ..*at };
    let crack = 1.0 - smooth(0.0, 0.045, warped.rich(4, 4, 5, 83).abs());
    let fine = at.rich(48, 48, 3, 84);
    let light = 0.96 + 0.38 * big + 0.22 * fine - 0.3 * crack;
    let out = at.dot(light, 14.0 * big + 2.2 * fine - 4.0 * crack, 0.86);
    out.toward([0.40, 0.36, 0.28], 0.4 * smooth(0.0, 0.6, at.rich(4, 4, 4, 85))).dirty(at, crack)
}
fn cobbles(at: &At) -> Dot {
    let warped = At { u: at.u + 0.008 * at.rich(12, 12, 2, 90), v: at.v + 0.008 * at.rich(12, 12, 2, 91), ..*at };
    let (near, next, id) = warped.cells(9, 92);
    let gap = next - near;
    let face = smooth(0.04, 0.16, gap);
    let dome = smooth(0.0, 0.6, gap);
    let fine = at.rich(50, 50, 3, 93);
    let out = at.dot(0.72 + 0.46 * id + 0.18 * fine, face * 5.0 + dome * 11.0 + 1.2 * fine, 0.74 - 0.12 * dome);
    let soil = 0.2 + 0.08 * at.rich(60, 60, 2, 94);
    out.toward([soil, soil * 0.85, soil * 0.66], 1.0 - face).dirty(at, 1.0 - face)
}
fn concrete(at: &At) -> Dot {
    let stain = at.rich(2, 2, 6, 100);
    let fine = at.rich(80, 80, 2, 101);
    let (near, _, id) = at.cells(40, 102);
    let pit = if id > 0.86 { 1.0 - smooth(0.06, 0.16, near) } else { 0.0 };
    let out = at.dot(1.0 + 0.16 * stain + 0.1 * fine - 0.35 * pit, 0.6 * fine + 1.0 * stain - 2.5 * pit, 0.84);
    let crack = (1.0 - smooth(0.0, 0.012, at.rich(2, 2, 6, 103).abs())) * smooth(0.0, 0.4, at.noise(2, 2, 104) + at.worn - 0.5);
    let mut out = out.toward([0.1, 0.1, 0.1], crack * 0.8);
    out.high -= crack * 3.0;
    out.dirty(at, pit)
}
fn metal(at: &At) -> Dot {
    let brush = at.noise(6, 260, 110) * 0.6 + at.noise(14, 420, 111) * 0.4;
    let smudge = at.rich(3, 3, 4, 112);
    let mut out = at.dot(1.0 + 0.05 * brush, 0.1 * brush, 0.34 + 0.06 * brush + 0.1 * smudge);
    out.metal = 1.0;
    out.rusty(at, at.worn * smooth(0.45 - 0.5 * at.worn, 0.75 - 0.5 * at.worn, at.rich(4, 4, 6, 113)))
}
fn rust(at: &At) -> Dot {
    let patch = at.rich(3, 3, 7, 120);
    let much = smooth(-0.22, 0.12, patch + 0.3 * (at.worn - 0.5));
    let edge = smooth(-0.3, -0.16, patch) * (1.0 - much);
    let mut out = at.dot(0.95 + 0.12 * at.rich(30, 30, 3, 121), 0.0, 0.5);
    out.metal = 0.9;
    out = out.rusty(at, much);
    let streak = smooth(0.1, 0.6, at.rich(26, 2, 3, 122)) * smooth(-0.4, 0.3, patch);
    out.toward([0.22, 0.1, 0.05], 0.5 * streak + 0.35 * edge)
}
fn plates(at: &At) -> Dot {
    // a square in four; some of those in four again, or in two
    let (mut x, mut y, mut wide, mut tall) = (at.u * 2.0, at.v * 2.0, 0.5, 0.5);
    let (mut a, mut b) = (x.floor(), y.floor());
    let mut id = (a + 2.0 * b) as i64;
    let split = hash(id, 8, at.seed);
    if split > 0.3 {
        (x, wide) = (x * 2.0, wide / 2.0);
        a = x.floor();
    }
    if split < 0.75 {
        (y, tall) = (y * 2.0, tall / 2.0);
        b = y.floor();
    }
    id = id * 64 + (a + 8.0 * b) as i64;
    let in_x = (x - a).min(a + 1.0 - x) * wide;
    let in_y = (y - b).min(b + 1.0 - y) * tall;
    let face = smooth(0.0015, 0.005, in_x.min(in_y));
    let (rx, ry) = (in_x - 0.02, in_y - 0.02);
    let rivet = 1.0 - smooth(0.004, 0.0065, (rx * rx + ry * ry).sqrt());
    let fine = at.rich(5, 5, 5, 130);
    let mut out = at.dot((0.88 + 0.2 * hash(id, 4, at.seed)) * (1.0 + 0.06 * fine), face * 4.0 + rivet * 2.5 + 0.3 * fine, 0.42 + 0.12 * fine);
    out.metal = 0.85;
    out = out.toward([0.06, 0.06, 0.07], (1.0 - face) * 0.8);
    // bare where the paint wore off, at the edges first
    let bare = at.worn * smooth(0.25, 0.6, at.rich(20, 20, 4, 131) + 0.5 * (1.0 - smooth(0.004, 0.014, in_x.min(in_y))) + 0.25 * rivet);
    out = out.toward([0.62, 0.62, 0.62], bare * 0.7);
    out.rusty(at, at.worn * 0.8 * smooth(0.3, 0.6, at.rich(26, 5, 4, 132) + 0.3 * (1.0 - face))).dirty(at, 1.0 - face)
}
fn grass(at: &At) -> Dot {
    // blades: thin slanting streaks, in three layers, the top ones lightest
    let mut top = 0.0;
    for (k, &(wide, tall, lean)) in [(90, 22, 1.0), (70, 26, -1.0), (110, 18, 2.0)].iter().enumerate() {
        let bend = At { u: at.u + lean * at.v + 0.02 * at.noise(8, 8, 140), ..*at };
        let blade = smooth(0.0, 0.75, bend.noise(wide, tall, 141 + k as u32)) * (0.6 + 0.2 * k as f64);
        top = f64::max(top, blade);
    }
    let patch = at.rich(3, 3, 4, 145);
    let dry = smooth(0.2, 0.7, at.rich(5, 5, 4, 146));
    let out = at.dot(0.5 + 0.75 * top + 0.2 * patch, 8.0 * top + 3.0 * patch, 0.85);
    out.toward([0.45, 0.42, 0.17], (0.15 + 0.4 * at.worn) * dry)
}
fn dirt(at: &At) -> Dot {
    let lumps = at.rich(5, 5, 6, 150);
    let (near, _, id) = at.cells(26, 151);
    let size = 0.12 + 0.3 * hash((id * 9999.0) as i64, 1, at.seed);
    let pebble = if id > 0.72 { 1.0 - smooth(size * 0.7, size, near) } else { 0.0 };
    let out = at.dot(0.95 + 0.45 * lumps, 8.0 * lumps + 5.0 * pebble, 0.93);
    let grey = 0.36 + 0.2 * hash((id * 9999.0) as i64, 2, at.seed);
    out.toward([grey, grey * 0.96, grey * 0.9], 0.75 * pebble)
}
fn sand(at: &At) -> Dot {
    let bend = at.rich(3, 3, 4, 160);
    let wave = sine(at.v * 11.0 + 0.55 * bend);
    let ripple = (1.0 - wave.abs()) * 0.5 + 0.25 * wave;
    let grains = at.noise(230, 230, 161);
    at.dot(0.94 + 0.08 * ripple + 0.1 * grains + 0.08 * bend, 5.0 * ripple + 3.0 * bend + 0.5 * grains, 0.92)
}
fn snow(at: &At) -> Dot {
    let soft = at.rich(3, 3, 4, 170);
    let spark = smooth(0.45, 0.7, at.noise(200, 200, 171));
    let out = at.dot(0.97 + 0.05 * soft, 9.0 * soft + 0.5 * at.noise(120, 120, 172), 0.72 - 0.45 * spark);
    out.toward([0.75, 0.83, 0.95], 0.3 * smooth(0.0, 0.5, -soft))
}
fn marble(at: &At) -> Dot {
    let warped = At { u: at.u + 0.16 * at.rich(2, 2, 5, 180), v: at.v + 0.16 * at.rich(2, 2, 5, 181), ..*at };
    let vein = (1.0 - smooth(0.0, 0.07, warped.rich(2, 3, 4, 182).abs())) * smooth(-0.5, 0.5, at.rich(3, 3, 3, 183));
    let hair = 1.0 - smooth(0.0, 0.03, warped.rich(4, 5, 3, 184).abs());
    let cloud = warped.rich(2, 2, 4, 185);
    at.dot(0.97 + 0.07 * cloud, 0.0, 0.12 + 0.05 * vein).toward([0.36, 0.36, 0.38], 0.7 * vein + 0.22 * hair).dirty(at, hair)
}
fn leather(at: &At) -> Dot {
    let warped = At { u: at.u + 0.006 * at.noise(20, 20, 190), v: at.v + 0.006 * at.noise(20, 20, 191), ..*at };
    let (near, next, id) = warped.cells(46, 192);
    let bump = smooth(0.0, 0.35, next - near);
    let crease = 1.0 - smooth(0.0, 0.05, at.rich(4, 4, 4, 193).abs());
    let rub = smooth(0.0, 0.6, at.rich(3, 3, 4, 194)) * at.worn;
    let mut out = at.dot(0.78 + 0.22 * bump + 0.08 * id - 0.14 * crease + 0.35 * rub, 2.6 * bump - 2.0 * crease, 0.5 + 0.1 * (1.0 - bump));
    out.rough += 0.2 * rub;
    out
}
fn cloth(at: &At) -> Dot {
    let many = 48.0;
    let (x, y) = (at.u * many, at.v * many);
    let over = (x.floor() + y.floor()) % 2.0 == 0.0;
    let (fx, fy) = (x - x.floor() - 0.5, y - y.floor() - 0.5);
    let (along, across) = if over { (fx, fy) } else { (fy, fx) };
    let round = 1.0 - 4.0 * across * across;
    let hump = 1.0 - 2.0 * along * along;
    let id = if over { hash(y as i64, 1, at.seed) } else { hash(x as i64, 2, at.seed) };
    let hair = at.noise(300, 300, 200);
    at.dot(0.66 + 0.3 * round * hump + 0.14 * id + 0.1 * hair, 5.0 * round * hump, 0.93).dirty(at, 1.0 - round)
}
fn lava(at: &At) -> Dot {
    let warped = At { u: at.u + 0.05 * at.rich(5, 5, 4, 210), v: at.v + 0.05 * at.rich(5, 5, 4, 211), ..*at };
    let (near, next, id) = warped.cells(5, 212);
    let crust = smooth(0.03, 0.3, next - near + 0.1 * at.rich(12, 12, 4, 213));
    let hot = 1.0 - crust;
    let fine = at.rich(20, 20, 4, 214);
    let out = at.dot(0.8 + 0.4 * id + 0.5 * fine, crust * 22.0 + 4.0 * fine, 0.9);
    let mut out = out.toward([1.0, 0.16 + 0.6 * hot * hot, 0.02 + 0.2 * hot * hot * hot], smooth(0.15, 0.6, hot));
    out.glow = smooth(0.15, 0.8, hot);
    out
}
/// Stones laid in rows, no two alike.
fn rough_blocks(at: &At) -> Dot {
    let tall = 5.0;
    let row = (at.v * tall).floor();
    // no row is as high as the next, and no stone as wide
    let shift = |k: f64| 0.05 * (hash(k.rem_euclid(tall) as i64, 7, at.seed) - 0.5);
    let v = at.v + shift(row) * smooth(0.0, 0.5, (at.v * tall - row).min(row + 1.0 - at.v * tall));
    let warped = At { u: at.u + 0.012 * at.rich(7, 7, 3, 220), v: v + 0.012 * at.rich(7, 7, 3, 221), ..*at };
    let wide = 3.0 + (hash(row as i64, 9, at.seed) * 2.0).floor();
    let x = warped.u * wide + hash(row as i64, 8, at.seed);
    let column = x.floor();
    let y = (warped.v * tall).clamp(row, row + 1.0);
    let in_x = (x - column).min(column + 1.0 - x) / wide;
    let in_y = (y - row).min(row + 1.0 - y) / tall;
    let r = 0.03;
    let (a, b) = ((r - in_x).max(0.0), (r - in_y).max(0.0));
    let inside = if a > 0.0 && b > 0.0 { r - (a * a + b * b).sqrt() } else { in_x.min(in_y) };
    let id = (row * 16.0 + column.rem_euclid(wide)) as i64;
    let face = smooth(0.004, 0.02, inside + 0.006 * at.rich(14, 14, 4, 222));
    let dome = smooth(0.0, 0.07, inside);
    let fine = at.rich(34, 34, 4, 223);
    let tint = 0.74 + 0.46 * hash(id, 1, at.seed);
    let out = at.dot(tint * (0.9 + 0.2 * dome) + 0.16 * fine, face * 9.0 + dome * 7.0 + 2.0 * fine + 4.0 * hash(id, 2, at.seed), 0.88);
    let warm = hash(id, 3, at.seed);
    let out = out.toward([0.46, 0.36, 0.25], 0.28 * warm);
    out.toward([0.2, 0.17, 0.14], (1.0 - face) * 0.75).dirty(at, 1.0 - face)
}
/// Boards or slates over each other, down the picture.
fn shingles(at: &At) -> Dot {
    let (wide, tall) = (6.0, 5.0);
    let y = at.v * tall;
    let row = y.floor();
    let x = at.u * wide + if row % 2.0 == 1.0 { 0.5 } else { 0.0 } + 0.1 * hash(row as i64, 1, at.seed);
    let column = x.floor();
    let id = (row * 16.0 + column.rem_euclid(wide)) as i64;
    // each ends a little lower or higher, and what hangs over the next row is bright
    let end = 0.9 - 0.2 * hash(id, 2, at.seed) + 0.02 * at.noise(40, 40, 230);
    let down = y - row;
    let gap = 1.0 - smooth(0.015, 0.05, (x - column).min(column + 1.0 - x));
    let over = smooth(end, end - 0.04, down);
    let under = 1.0 - over;
    let grain = at.rich(50, 5, 3, 231 + (id % 7) as u32);
    let light = (0.7 + 0.5 * hash(id, 3, at.seed)) * (0.86 + 0.22 * down) + 0.2 * grain;
    let high = 14.0 * down * over + 3.0 * hash(id, 4, at.seed) - 4.0 * gap + grain;
    let lip = over * smooth(end - 0.14, end - 0.03, down);
    let out = at.dot(light * (1.0 + 0.28 * lip), high, 0.8);
    out.toward([0.05, 0.04, 0.035], (under * 0.75).max(gap * 0.7)).dirty(at, 0.5 * gap + 0.4 * under)
}
/// Straw, hanging down the picture.
fn thatch(at: &At) -> Dot {
    let bend = At { u: at.u + 0.014 * at.rich(5, 5, 3, 240), ..*at };
    let straw = bend.noise(110, 7, 241) * 0.6 + bend.noise(60, 4, 242) * 0.5;
    let y = at.v * 3.0 + 0.16 * at.rich(9, 2, 3, 243);
    let down = y - y.floor();
    let lip = smooth(0.8, 0.96, down);
    let patch = at.rich(3, 3, 4, 244);
    let light = 0.86 + 0.34 * straw + 0.14 * patch + 0.2 * lip - 0.42 * (1.0 - smooth(0.0, 0.14, down));
    let out = at.dot(light, 5.0 * straw + 13.0 * down * (1.0 - 0.4 * lip), 0.95);
    out.toward([0.36, 0.33, 0.24], at.worn * 0.5 * smooth(0.0, 0.6, patch))
}
fn plaster(at: &At) -> Dot {
    let broad = at.rich(3, 3, 5, 250);
    let trowel = at.rich(9, 16, 4, 251);
    let crack = (1.0 - smooth(0.0, 0.02, at.rich(3, 3, 5, 252).abs())) * smooth(0.1, 0.5, at.noise(3, 3, 253));
    let mut out = at.dot(0.96 + 0.12 * broad + 0.06 * trowel - 0.2 * crack, 3.0 * broad + 2.0 * trowel - 3.0 * crack, 0.92);
    out.rough -= 0.04 * trowel;
    out.dirty(at, crack)
}
fn bark(at: &At) -> Dot {
    let bend = At { u: at.u + 0.05 * at.rich(3, 3, 3, 260), ..*at };
    let ridge = 1.0 - (bend.rich(11, 3, 4, 261) * 1.6).abs().min(1.0);
    let fine = at.rich(40, 20, 3, 262);
    let light = 0.62 + 0.5 * (1.0 - ridge) + 0.16 * fine;
    at.dot(light, 11.0 * (1.0 - ridge) + 2.0 * fine, 0.94).dirty(at, ridge * 0.5)
}
/// Rock that has weathered, in beds.
fn crag(at: &At) -> Dot {
    let beds = At { v: at.v + 0.05 * at.rich(3, 3, 3, 271), ..*at }.rich(3, 12, 4, 270);
    let fine = at.rich(24, 24, 4, 272);
    let chip = at.rich(7, 7, 4, 273).abs();
    let out = at.dot(0.86 + 0.26 * beds + 0.2 * fine + 0.14 * chip, 8.0 * beds + 4.0 * fine + 7.0 * chip, 0.9);
    out.toward([0.42, 0.36, 0.27], 0.25 * smooth(0.0, 0.5, at.rich(3, 3, 3, 274)))
}
