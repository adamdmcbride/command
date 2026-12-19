//! The shapes, and where a ray meets one.
use crate::physics::math::V;

#[derive(Clone, Copy, Debug, PartialEq)]
pub enum Shape {
    Sphere(f32),
    /// Half sizes.
    Box(V),
    /// Radius, and half the length between the two round ends' centres, along y.
    Capsule(f32, f32),
    /// A field of heights, by its number in the world. It never turns.
    Land(u32),
    /// A lump round points, and a surface of triangles.
    Hull,
    Mesh,
}

pub struct Placed {
    pub shape: Shape,
    pub at: V,
    pub axes: [V; 3],
}

/// How far along `from + dir * t` the ray enters, and the surface's direction there.
pub fn ray(shape: &Placed, from: V, dir: V) -> Option<(f32, V)> {
    let d = from - shape.at;
    match shape.shape {
        Shape::Sphere(r) => {
            let a = dir.len2();
            let b = d.dot(dir);
            let root = b * b - a * (d.len2() - r * r);
            if a <= 0.0 || root < 0.0 {
                return None;
            }
            let t = (-b - root.sqrt()) / a;
            (t >= 0.0).then(|| (t, (d + dir * t) * (1.0 / r)))
        }
        Shape::Land(_) | Shape::Hull | Shape::Mesh => None,
        Shape::Capsule(r, half) => ray_capsule(shape, r, half, d, dir),
        Shape::Box(h) => {
            let (mut near, mut far, mut normal) = (f32::MIN, f32::MAX, V::ZERO);
            for i in 0..3 {
                let (o, s, h) = (d.dot(shape.axes[i]), dir.dot(shape.axes[i]), h.get(i));
                if s.abs() < 1e-9 {
                    if o.abs() > h {
                        return None;
                    }
                    continue;
                }
                let side = if s > 0.0 { -1.0 } else { 1.0 };
                let t = (side * h - o) / s;
                if t > near {
                    near = t;
                    normal = shape.axes[i] * side;
                }
                far = far.min((-side * h - o) / s);
            }
            (near >= 0.0 && near <= far).then_some((near, normal))
        }
    }
}

fn ray_capsule(shape: &Placed, r: f32, half: f32, d: V, dir: V) -> Option<(f32, V)> {
    let up = shape.axes[1];
    let mut best: Option<(f32, V)> = None;
    let mut offer = |t: f32, normal: V| {
        if t >= 0.0 && best.is_none_or(|(least, _)| t < least) {
            best = Some((t, normal));
        }
    };
    for end in [-half, half] {
        let ball = Placed { shape: Shape::Sphere(r), at: up * end, axes: shape.axes };
        if let Some((t, normal)) = ray(&ball, d, dir) {
            offer(t, normal);
        }
    }
    let (across, along) = (d - up * d.dot(up), dir - up * dir.dot(up));
    let (a, b) = (along.len2(), across.dot(along));
    let root = b * b - a * (across.len2() - r * r);
    if a > 1e-12 && root >= 0.0 {
        let t = (-b - root.sqrt()) / a;
        let p = d + dir * t;
        if p.dot(up).abs() <= half {
            offer(t, (p - up * p.dot(up)) * (1.0 / r));
        }
    }
    best
}
