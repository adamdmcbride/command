//! For C. A model is a list of parts; what is done is done to the last.
use crate::vector::double::{v, V};
use crate::models::broken::{broken, Piece};
use crate::models::{Drawn, Join, Part};

pub struct Model {
    parts: Vec<Part>,
    paint: u32,
    angle: f64,
    drawn: Vec<Drawn>,
    pieces: Vec<Piece>,
}

unsafe fn read(at: *const f32) -> V {
    v(f64::from(*at), f64::from(*at.add(1)), f64::from(*at.add(2)))
}

unsafe fn row<const N: usize>(from: *const f32, count: usize) -> Vec<[f64; N]> {
    (0..count).map(|i| std::array::from_fn(|k| f64::from(*from.add(i * N + k)))).collect()
}

impl Model {
    fn start(&mut self, mut part: Part) {
        part.faces.iter_mut().for_each(|face| face.paint = self.paint);
        self.parts.push(part);
    }
}

#[no_mangle]
pub extern "C" fn cm_new() -> *mut Model {
    Box::into_raw(Box::new(Model { parts: Vec::new(), paint: 0, angle: 30.0, drawn: Vec::new(), pieces: Vec::new() }))
}
#[no_mangle]
pub unsafe extern "C" fn cm_free(model: *mut Model) {
    drop(Box::from_raw(model));
}
/// kind: 0 block (size), 1 ball (radius, sides), 2 cone (low, high, height, sides), 3 ring (radius, thick, sides),
/// 4 sheet (wide, deep, across, along).
#[no_mangle]
pub unsafe extern "C" fn cm_shape(model: *mut Model, kind: u32, a: f32, b: f32, c: f32, d: f32) {
    let (x, y, z, w) = (f64::from(a), f64::from(b), f64::from(c), f64::from(d));
    (*model).start(match kind {
        0 => Part::block(v(x, y, z)),
        1 => Part::ball(x, b.clamp(3.0, 512.0) as usize),
        2 => Part::cone(x, y, z, d.clamp(3.0, 512.0) as usize),
        3 => Part::ring(x, y, c.clamp(3.0, 512.0) as usize),
        _ => Part::sheet(x, y, z.clamp(1.0, 1024.0) as usize, w.clamp(1.0, 1024.0) as usize),
    });
}
/// Outlines: pairs of numbers.
#[no_mangle]
pub unsafe extern "C" fn cm_prism(model: *mut Model, outline: *const f32, count: usize, height: f32) {
    (*model).start(Part::prism(&row::<2>(outline, count), f64::from(height)));
}
#[no_mangle]
pub unsafe extern "C" fn cm_lathe(model: *mut Model, outline: *const f32, count: usize, sides: u32) {
    (*model).start(Part::lathe(&row::<2>(outline, count), sides.clamp(3, 512) as usize));
}
/// Four numbers a place: where, and how thick.
#[no_mangle]
pub unsafe extern "C" fn cm_pipe(model: *mut Model, path: *const f32, count: usize, sides: u32) {
    let path: Vec<(V, f64)> = row::<4>(path, count).into_iter().map(|p| (v(p[0], p[1], p[2]), p[3])).collect();
    (*model).start(Part::pipe(&path, sides.clamp(3, 512) as usize, false));
}
#[no_mangle]
pub unsafe extern "C" fn cm_paint(model: *mut Model, paint: u32) {
    (*model).paint = paint;
}
#[no_mangle]
pub unsafe extern "C" fn cm_angle(model: *mut Model, angle: f32) {
    (*model).angle = f64::from(angle);
}
#[no_mangle]
pub unsafe extern "C" fn cm_parts(model: *const Model) -> usize {
    (*model).parts.len()
}
/// Done to the last part. kind: 0 move by, 1 turn about (x, y, z) by w radians, 2 scale, 3 mirrored copy across the plane facing,
/// 5 bevel (width, steps), 6 smooth (times), 7 bumps (far, size, seed), 8 taper (top's
/// size), 9 twist (radians a metre).
#[no_mangle]
pub unsafe extern "C" fn cm_do(model: *mut Model, kind: u32, x: f32, y: f32, z: f32, w: f32) {
    let Some(part) = (*model).parts.last_mut() else { return };
    let clean = part.clean && kind < 3;
    let (p, s) = (v(f64::from(x), f64::from(y), f64::from(z)), f64::from(w));
    match kind {
        0 if part.has_picked() => part.map_picked(|q| q + p),
        1 if part.has_picked() => part.map_picked(|q| crate::vector::turned(q, p, s)),
        2 if part.has_picked() => part.map_picked(|q| v(q.x * p.x, q.y * p.y, q.z * p.z)),
        10 => part.slice(p, s),
        0 => part.map(|q| q + p),
        1 => part.map(|q| crate::vector::turned(q, p, s)),
        2 => part.map(|q| v(q.x * p.x, q.y * p.y, q.z * p.z)),
        3 => {
            let n = p.unit();
            let mut copy = part.clone();
            copy.map(|q| q - n * (2.0 * q.dot(n)));
            part.append(&copy);
            part.weld(1e-6);
        }
        5 => part.bevel(p.x, y.clamp(1.0, 4.0) as usize),
        6 => part.smooth(x.clamp(0.0, 5.0) as usize),
        7 => part.bumps(p.x, p.y, z as u64),
        8 => {
            let (low, high) = part.bounds();
            let tall = (high.y - low.y).max(1e-9);
            part.map(|q| {
                let size = 1.0 + (p.x - 1.0) * (q.y - low.y) / tall;
                v(q.x * size, q.y, q.z * size)
            });
        }
        9 => part.map(|q| crate::vector::turned(q, v(0.0, 1.0, 0.0), p.x * q.y)),
        _ => {}
    }
    part.clean |= clean;
}
/// Picks the last part's faces with their middle in a box, that look a way; a null box: all again. Gives how many.
#[no_mangle]
pub unsafe extern "C" fn cm_pick(model: *mut Model, low: *const f32, high: *const f32, way: *const f32) -> usize {
    let Some(part) = (*model).parts.last_mut() else { return 0 };
    if low.is_null() {
        part.unpick();
        return 0;
    }
    part.pick(read(low), read(high), read(way))
}
/// What is picked, or all of the last part, in the paint set last.
#[no_mangle]
pub unsafe extern "C" fn cm_dye(model: *mut Model) {
    let paint = (*model).paint;
    if let Some(part) = (*model).parts.last_mut() {
        part.dye(paint);
    }
}
#[no_mangle]
pub unsafe extern "C" fn cm_pull(model: *mut Model, way: *const f32, far: f32, size: f32) {
    if let Some(part) = (*model).parts.last_mut() {
        part.pull(read(way), f64::from(far), f64::from(size));
    }
}
/// So many in all, each moved by `step` and turned about `axis` by `angle` from the one before.
#[no_mangle]
pub unsafe extern "C" fn cm_repeat(model: *mut Model, count: u32, step: *const f32, axis: *const f32, angle: f32) {
    if let Some(part) = (*model).parts.last_mut() {
        let (step, axis, angle) = (read(step), read(axis), f64::from(angle));
        part.repeat(count.clamp(1, 4096) as usize, |p, i| if angle == 0.0 { p } else { crate::vector::turned(p, axis, angle * i as f64) } + step * i as f64);
    }
}
/// The last part joined to the one before it. how: 0 cut out of it, 1 add, 2 keep where both are, 3 only held together. Gives 0, or what went wrong:
/// 1 one has no inside, so nothing was done, 2 the result has cracks.
#[no_mangle]
pub unsafe extern "C" fn cm_join(model: *mut Model, how: u32) -> u32 {
    let parts = &mut (*model).parts;
    if parts.len() < 2 {
        return 0;
    }
    let last = parts.pop().unwrap_or_default();
    let Some(part) = parts.last_mut() else { return 0 };
    let how = match how {
        0 => Join::Cut,
        1 => Join::Add,
        2 => Join::Keep,
        _ => {
            part.append(&last);
            return 0;
        }
    };
    part.join(&last, how).map_or(0, |wrong| wrong as u32)
}
/// One closed skin of triangles in place of the last part, so many cells long.
#[no_mangle]
pub unsafe extern "C" fn cm_close(model: *mut Model, cells: u32) {
    if let Some(part) = (*model).parts.last_mut() {
        *part = crate::models::blend::closed(part, f64::from(cells));
    }
}
/// The last so many parts as one, as clay.
#[no_mangle]
pub unsafe extern "C" fn cm_blend(model: *mut Model, radius: f32, count: usize) {
    let parts = &mut (*model).parts;
    let from = parts.len().saturating_sub(count.max(1));
    let made = crate::models::blend::blended(&parts[from..], f64::from(radius));
    parts.truncate(from);
    parts.push(made);
}
/// Makes it ready to draw; returns how many paints it has.
#[no_mangle]
pub unsafe extern "C" fn cm_draw(model: *mut Model) -> usize {
    let mut all = Part::default();
    (*model).parts.iter().for_each(|part| all.append(part));
    (*model).drawn = all.draw((*model).angle);
    (*model).drawn.len()
}
/// Breaks it into about so many pieces; returns how many. `wrong`: as cm_join gives, of the worst cut.
#[no_mangle]
pub unsafe extern "C" fn cm_break(model: *mut Model, count: u32, seed: u32, wrong: *mut u32) -> usize {
    let (pieces, worst) = broken(&(*model).parts, count.clamp(1, 200) as usize, u64::from(seed));
    (*model).pieces = pieces;
    *wrong = worst.map_or(0, |wrong| wrong as u32);
    (*model).pieces.len()
}
/// Makes a piece ready to draw, as cm_draw does. Its middle, its size, and its volume.
#[no_mangle]
pub unsafe extern "C" fn cm_piece(model: *mut Model, i: usize, out: *mut f32) -> usize {
    let angle = (*model).angle;
    let piece = &(&(*model).pieces)[i];
    let (low, high) = piece.part.bounds();
    let drawn = piece.part.draw(angle);
    for (k, x) in piece.middle.f32().into_iter().chain((high - low).f32()).chain([piece.volume as f32]).enumerate() {
        *out.add(k) = x;
    }
    (*model).drawn = drawn;
    (*model).drawn.len()
}
/// Its paint, and how many points and corners.
#[no_mangle]
pub unsafe extern "C" fn cm_drawn(model: *const Model, i: usize, out: *mut u32) {
    let drawn = &(&(*model).drawn)[i];
    *out = drawn.paint;
    *out.add(1) = drawn.points.len() as u32;
    *out.add(2) = drawn.corners.len() as u32;
}
#[no_mangle]
pub unsafe extern "C" fn cm_read(model: *const Model, i: usize, points: *mut [f32; 3], normals: *mut [f32; 3], uvs: *mut [f32; 2], corners: *mut i32) {
    let drawn = &(&(*model).drawn)[i];
    points.copy_from_nonoverlapping(drawn.points.as_ptr(), drawn.points.len());
    normals.copy_from_nonoverlapping(drawn.normals.as_ptr(), drawn.normals.len());
    uvs.copy_from_nonoverlapping(drawn.uvs.as_ptr(), drawn.uvs.len());
    corners.copy_from_nonoverlapping(drawn.corners.as_ptr(), drawn.corners.len());
}
/// A part from triangles: three numbers a point, three corners a triangle.
#[no_mangle]
pub unsafe extern "C" fn cm_take(model: *mut Model, points: *const f32, count: usize, corners: *const u32, corner_count: usize, paint: u32) {
    let points = (0..count).map(|i| read(points.add(i * 3))).collect();
    let corners = std::slice::from_raw_parts(corners, corner_count);
    let part = Part::of_triangles(points, corners, &vec![paint; corner_count / 3]);
    (*model).parts.push(part);
}
/// The last part's points and triangles: how many, then what they are.
#[no_mangle]
pub unsafe extern "C" fn cm_last(model: *const Model, out2: *mut usize, points: *mut f64, corners: *mut u32) {
    let Some(part) = (*model).parts.last() else { return };
    let order = part.corners();
    *out2 = part.points.len();
    *out2.add(1) = order.len() / 3;
    if !points.is_null() {
        for (i, p) in part.points.iter().enumerate() {
            [p.x, p.y, p.z].iter().enumerate().for_each(|(k, n)| *points.add(i * 3 + k) = *n);
        }
        std::ptr::copy_nonoverlapping(order.as_ptr(), corners, order.len());
    }
}
/// The last part made anew of these faces: three numbers a point; where each face's corners start, one more than there are faces.
#[no_mangle]
pub unsafe extern "C" fn cm_remade(model: *mut Model, points: *const f64, count: usize, starts: *const i32, faces: usize, corners: *const i32) {
    let Some(part) = (*model).parts.last_mut() else { return };
    let points = (0..count).map(|i| v(*points.add(i * 3), *points.add(i * 3 + 1), *points.add(i * 3 + 2))).collect();
    let faces = (0..faces).map(|f| (*starts.add(f)..*starts.add(f + 1)).map(|i| *corners.add(i as usize) as u32).collect()).collect();
    *part = part.remade(points, faces);
}
