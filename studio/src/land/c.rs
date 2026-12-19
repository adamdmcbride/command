//! For C.
use super::Land;

unsafe fn places(from: *const f32, count: usize) -> Vec<[f64; 2]> {
    (0..count).map(|i| [f64::from(*from.add(i * 2)), f64::from(*from.add(i * 2 + 1))]).collect()
}

/// Below 0: none.
fn kind(kind: i32) -> Option<u8> {
    u8::try_from(kind).ok()
}

fn pair(a: f32, b: f32) -> [f64; 2] {
    [f64::from(a), f64::from(b)]
}

#[no_mangle]
pub extern "C" fn cl_new(wide: f32, deep: f32, cell: f32) -> *mut Land {
    Box::into_raw(Box::new(Land::new(pair(wide, deep), f64::from(cell))))
}
#[no_mangle]
pub unsafe extern "C" fn cl_free(land: *mut Land) {
    drop(Box::from_raw(land));
}
#[no_mangle]
pub unsafe extern "C" fn cl_size(land: *const Land, out: *mut usize) {
    *out = (*land).wide;
    *out.add(1) = (*land).deep;
}
/// 0 hills (height, size, seed), 1 ridges (the same), 2 island (beach, depth), 3 terrace (step), 4 erode (rain, seed).
#[no_mangle]
pub unsafe extern "C" fn cl_shape(land: *mut Land, what: u32, a: f32, b: f32, seed: u32) {
    let (land, a, b, seed) = (&mut *land, f64::from(a), f64::from(b), u64::from(seed));
    match what {
        0 => land.hills(a, b, seed),
        1 => land.ridges(a, b, seed),
        2 => land.island(a, b),
        3 => land.terrace(a),
        _ => land.erode(a, seed),
    }
}
/// 0 raise (by), 1 flatten, 2 smooth (times), 3 paint (kind). Returns the height there.
#[no_mangle]
pub unsafe extern "C" fn cl_touch(land: *mut Land, what: u32, x: f32, z: f32, radius: f32, by: f32) -> f32 {
    let (land, at, radius) = (&mut *land, pair(x, z), f64::from(radius).max(0.001));
    match what {
        0 => land.raise(at, radius, f64::from(by)),
        1 => {
            land.flatten(at, radius);
        }
        2 => land.smooth(at, radius, by.clamp(0.0, 100.0) as usize),
        _ => land.paint(at, radius, by.clamp(0.0, 255.0) as u8),
    }
    land.height(at) as f32
}
/// A road, or a river if it has a depth.
#[no_mangle]
pub unsafe extern "C" fn cl_path(land: *mut Land, path: *const f32, count: usize, width: f32, depth: f32, paint: i32) {
    let path = places(path, count);
    if depth > 0.0 {
        (*land).river(&path, f64::from(width), f64::from(depth), kind(paint));
    } else {
        (*land).road(&path, f64::from(width), kind(paint));
    }
}
#[no_mangle]
pub unsafe extern "C" fn cl_paint_where(land: *mut Land, kind: u32, slope: *const f32, height: *const f32) {
    (*land).paint_where(kind.min(255) as u8, places(slope, 1)[0], places(height, 1)[0]);
}
#[no_mangle]
pub unsafe extern "C" fn cl_height(land: *const Land, x: f32, z: f32) -> f32 {
    (*land).height(pair(x, z)) as f32
}
/// Every point of it: its height, which way is up, and its kind. Null skips an output.
#[no_mangle]
pub unsafe extern "C" fn cl_read(land: *const Land, heights: *mut f32, normals: *mut [f32; 3], kinds: *mut u8) {
    let land = &*land;
    if !heights.is_null() {
        heights.copy_from_nonoverlapping(land.heights.as_ptr(), land.heights.len());
    }
    if !normals.is_null() {
        for i in 0..land.heights.len() {
            *normals.add(i) = land.normal(i);
        }
    }
    if !kinds.is_null() {
        kinds.copy_from_nonoverlapping(land.paint.as_ptr(), land.paint.len());
    }
}
/// Writes the places, and returns how many.
#[no_mangle]
pub unsafe extern "C" fn cl_scatter(land: *const Land, count: usize, apart: f32, paint: i32, steepest: f32, height: *const f32, seed: u32, out: *mut [f32; 3]) -> usize {
    let found = (*land).scatter(count, f64::from(apart), kind(paint), f64::from(steepest), places(height, 1)[0], u64::from(seed));
    out.copy_from_nonoverlapping(found.as_ptr(), found.len());
    found.len()
}
