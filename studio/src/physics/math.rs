//! Turns. (Vectors: crate::vector.)
pub use crate::vector::single::{v, V};

/// A turn: a unit quaternion.
#[derive(Clone, Copy, Debug, PartialEq)]
pub struct Turn {
    pub v: V,
    pub w: f32,
}

impl Turn {
    pub const NONE: Turn = Turn { v: V::ZERO, w: 1.0 };
    pub fn unit(self) -> Turn {
        let len = (self.v.len2() + self.w * self.w).sqrt();
        if len > 1e-9 { Turn { v: self.v * (1.0 / len), w: self.w / len } } else { Turn::NONE }
    }
    /// `first`, then this.
    pub fn after(self, first: Turn) -> Turn {
        Turn { v: first.v * self.w + self.v * first.w + self.v.cross(first.v), w: self.w * first.w - self.v.dot(first.v) }
    }
    pub fn back(self) -> Turn {
        Turn { v: -self.v, w: self.w }
    }
    pub fn apply(self, p: V) -> V {
        let t = self.v.cross(p) * 2.0;
        p + t * self.w + self.v.cross(t)
    }
    pub fn undo(self, p: V) -> V {
        self.back().apply(p)
    }
    /// Turned on by the spin `w` (radians a second) for `h` seconds.
    pub fn spun(self, w: V, h: f32) -> Turn {
        let d = w * (0.5 * h);
        Turn { v: self.v + d * self.w + d.cross(self.v), w: self.w - d.dot(self.v) }.unit()
    }
    pub fn axes(self) -> [V; 3] {
        [self.apply(v(1.0, 0.0, 0.0)), self.apply(v(0.0, 1.0, 0.0)), self.apply(v(0.0, 0.0, 1.0))]
    }
}
