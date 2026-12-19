//! For C.
use super::{make, Surface, NAMES};

/// side: a power of two. None if there is no surface of that name. color: three numbers, or null for its own.
#[no_mangle]
pub unsafe extern "C" fn cf_make(name: *const u8, many: usize, color: *const f64, worn: f64, seed: u32, side: usize) -> *mut Surface {
    let name = if many == 0 { "" } else { std::str::from_utf8(std::slice::from_raw_parts(name, many)).unwrap_or("") };
    let color = if color.is_null() { None } else { Some([*color, *color.add(1), *color.add(2)]) };
    make(name, color, worn, seed, side).map_or(std::ptr::null_mut(), |made| {
        // not every phone's graphics chip can read packed pictures
        Box::into_raw(Box::new(if cfg!(target_family = "wasm") { made } else { made.packed(side) }))
    })
}
/// The same, with its pictures as plain bytes (colour, shine and glow three a dot, facing two a dot; the largest size only), for a graphics chip
/// that reads no BC7 or BC5 (a Raspberry Pi's): the caller makes what it likes of them.
#[no_mangle]
pub unsafe extern "C" fn cf_make_plain(name: *const u8, many: usize, color: *const f64, worn: f64, seed: u32, side: usize) -> *mut Surface {
    let name = if many == 0 { "" } else { std::str::from_utf8(std::slice::from_raw_parts(name, many)).unwrap_or("") };
    let color = if color.is_null() { None } else { Some([*color, *color.add(1), *color.add(2)]) };
    make(name, color, worn, seed, side).map_or(std::ptr::null_mut(), |made| Box::into_raw(Box::new(made)))
}
#[no_mangle]
pub unsafe extern "C" fn cf_free(made: *mut Surface) {
    drop(Box::from_raw(made));
}
#[no_mangle]
pub unsafe extern "C" fn cf_metres(made: *const Surface) -> f64 {
    (*made).metres
}
/// which: 0 colour, 1 facing (BC5), 2 shine, 3 glow (the others BC7), each with its smaller sizes. How many bytes; copied to out if it is not null.
#[no_mangle]
pub unsafe extern "C" fn cf_read(made: *const Surface, which: u32, out: *mut u8) -> usize {
    let made = &*made;
    let from = match which {
        0 => &made.color,
        1 => &made.facing,
        2 => &made.shine,
        _ => &made.glow,
    };
    if !out.is_null() {
        std::ptr::copy_nonoverlapping(from.as_ptr(), out, from.len());
    }
    from.len()
}
/// The names there are, one at a time.
#[no_mangle]
pub unsafe extern "C" fn cf_name(at: usize, many: *mut usize) -> *const u8 {
    let name = NAMES.get(at).copied().unwrap_or("");
    *many = name.len();
    name.as_ptr()
}
