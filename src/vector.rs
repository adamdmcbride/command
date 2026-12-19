//! Vectors, as f32 for physics and as f64 for modelling: add, multiply, divide and square root only, so that every machine
//! gets the same bits.
macro_rules! vector {
    ($name:ident, $number:ty, $tiny:expr) => {
        pub mod $name {
            use std::ops::{Add, AddAssign, Mul, Neg, Sub, SubAssign};

            #[derive(Clone, Copy, Debug, Default, PartialEq)]
            pub struct V {
                pub x: $number,
                pub y: $number,
                pub z: $number,
            }

            pub const fn v(x: $number, y: $number, z: $number) -> V {
                V { x, y, z }
            }

            impl V {
                pub const ZERO: V = v(0.0, 0.0, 0.0);
                pub fn dot(self, o: V) -> $number {
                    self.x * o.x + self.y * o.y + self.z * o.z
                }
                pub fn cross(self, o: V) -> V {
                    v(self.y * o.z - self.z * o.y, self.z * o.x - self.x * o.z, self.x * o.y - self.y * o.x)
                }
                pub fn len2(self) -> $number {
                    self.dot(self)
                }
                pub fn len(self) -> $number {
                    self.len2().sqrt()
                }
                pub fn unit_or(self, other: V) -> V {
                    let len = self.len();
                    if len > $tiny { self * (1.0 / len) } else { other }
                }
                /// Of length 1, or 0 if it has no length.
                pub fn unit(self) -> V {
                    self.unit_or(V::ZERO)
                }
                pub fn get(self, i: usize) -> $number {
                    [self.x, self.y, self.z][i]
                }
                pub fn map2(self, o: V, f: impl Fn($number, $number) -> $number) -> V {
                    v(f(self.x, o.x), f(self.y, o.y), f(self.z, o.z))
                }
                pub fn min(self, o: V) -> V {
                    self.map2(o, <$number>::min)
                }
                pub fn max(self, o: V) -> V {
                    self.map2(o, <$number>::max)
                }
                pub fn mix(self, o: V, t: $number) -> V {
                    self + (o - self) * t
                }
                pub fn f32(self) -> [f32; 3] {
                    [self.x as f32, self.y as f32, self.z as f32]
                }
            }

            impl Add for V {
                type Output = V;
                fn add(self, o: V) -> V {
                    self.map2(o, |a, b| a + b)
                }
            }
            impl Sub for V {
                type Output = V;
                fn sub(self, o: V) -> V {
                    self.map2(o, |a, b| a - b)
                }
            }
            impl Mul<$number> for V {
                type Output = V;
                fn mul(self, s: $number) -> V {
                    v(self.x * s, self.y * s, self.z * s)
                }
            }
            impl Neg for V {
                type Output = V;
                fn neg(self) -> V {
                    self * -1.0
                }
            }
            impl AddAssign for V {
                fn add_assign(&mut self, o: V) {
                    *self = *self + o;
                }
            }
            impl SubAssign for V {
                fn sub_assign(&mut self, o: V) {
                    *self = *self - o;
                }
            }
        }
    };
}

vector!(single, f32, 1e-9);
vector!(double, f64, 1e-18);

/// Turned about an axis through 0, in radians.
pub fn turned(p: double::V, axis: double::V, angle: f64) -> double::V {
    let k = axis.unit();
    let (sin, cos) = crate::numbers::sin_cos(angle);
    p * cos + k.cross(p) * sin + k * (k.dot(p) * (1.0 - cos))
}
