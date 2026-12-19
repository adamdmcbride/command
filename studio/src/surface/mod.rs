//! Surfaces made by code: colour, bumps, shine, for a square that meets itself on every side. Each dot is worked out alone, so the
//! same bits come of any number of threads.
mod c;
mod looks;
mod noise;
mod pack;

pub use looks::NAMES;

use crate::physics::pool;

/// What one dot is like.
#[derive(Clone, Copy)]
pub struct Dot {
    pub color: [f64; 3],
    /// In thousandths of the square's side.
    pub high: f64,
    pub rough: f64,
    pub metal: f64,
    pub glow: f64,
}

pub struct Surface {
    /// Colour; which way it faces (two numbers); shade, roughness and metal; what it glows with, if it does.
    pub color: Vec<u8>,
    pub facing: Vec<u8>,
    pub shine: Vec<u8>,
    pub glow: Vec<u8>,
    pub metres: f64,
}

fn byte(x: f64) -> u8 {
    (x.clamp(0.0, 1.0) * 255.0 + 0.5) as u8
}

impl Surface {
    /// As graphics chips keep them.
    pub fn packed(self, side: usize) -> Surface {
        let pack = |dots: Vec<u8>, many| if dots.is_empty() { dots } else { pack::pack(dots, side, many) };
        Surface { color: pack(self.color, 3), facing: pack(self.facing, 2), shine: pack(self.shine, 3), glow: pack(self.glow, 3), ..self }
    }
}

/// color: instead of its own. worn: 0 new, 1 old. side: in dots.
pub fn make(name: &str, color: Option<[f64; 3]>, worn: f64, seed: u32, side: usize) -> Option<Surface> {
    let look = looks::named(name)?;
    let color = color.unwrap_or(look.color);
    let side = side.clamp(16, 2048);
    let worn = worn.clamp(0.0, 1.0);
    let dots = pool::gather(side * side, pool::threads(0), |some| {
        some.map(|i| {
            let (u, v) = (((i % side) as f64 + 0.5) / side as f64, ((i / side) as f64 + 0.5) / side as f64);
            (look.dot)(&looks::At { u, v, seed, color, worn })
        })
        .collect()
    });
    let high = |x: usize, y: usize| dots[(y % side) * side + x % side].high;
    let mut out = Surface { color: Vec::new(), facing: Vec::new(), shine: Vec::new(), glow: Vec::new(), metres: look.metres };
    let glows = dots.iter().any(|d| d.glow > 0.0);
    let far = (side / 64).max(1);
    let per = side as f64 / 1000.0;
    for y in 0..side {
        for x in 0..side {
            let dot = dots[y * side + x];
            out.color.extend(dot.color.map(byte));
            let dx = (high(x + 1, y) - high(x + side - 1, y)) * 0.5 * per;
            let dy = (high(x, y + 1) - high(x, y + side - 1)) * 0.5 * per;
            let len = (dx * dx + dy * dy + 1.0).sqrt();
            // green is up the picture
            out.facing.extend([byte(0.5 - 0.5 * dx / len), byte(0.5 + 0.5 * dy / len)]);
            let round = (high(x + far, y) + high(x + side - far, y) + high(x, y + far) + high(x, y + side - far)) * 0.25;
            let shade = 1.0 - ((round - dot.high) * 0.06).clamp(0.0, 0.7);
            out.shine.extend([byte(shade), byte(dot.rough), byte(dot.metal)]);
            if glows {
                out.glow.extend(dot.color.map(|c| byte(c * dot.glow)));
            }
        }
    }
    Some(out)
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn all_of_them() {
        for name in NAMES {
            let a = make(name, None, 0.5, 3, 128).unwrap();
            assert_eq!(a.color, make(name, None, 0.5, 3, 128).unwrap().color, "{name}");
            assert!(a.color.chunks(3).any(|c| c[..3] != a.color[..3]), "{name} is flat");
            // the sides meet: the step over the seam is about as large as the steps inside
            let step = |x: usize, y: usize, p: usize, q: usize| {
                (0..3).map(|k| (i32::from(a.color[(y * 128 + x) * 3 + k]) - i32::from(a.color[(q * 128 + p) * 3 + k])).abs()).sum::<i32>()
            };
            let across = |x: usize, p: usize| (0..128).map(|y| step(x, y, p, y)).sum::<i32>();
            let down = |y: usize, q: usize| (0..128).map(|x| step(x, y, x, q)).sum::<i32>();
            let most = |of: &dyn Fn(usize, usize) -> i32| (0..127).map(|i| of(i, i + 1)).max().unwrap();
            assert!(across(127, 0) <= most(&across) * 3 / 2 + 200 && down(127, 0) <= most(&down) * 3 / 2 + 200, "{name} has a seam");
        }
        assert!(make("glue", None, 0.0, 1, 64).is_none());
    }
}
