//! For C: open a map from an archive, then copy out its mesh.
use super::{pcx_palette, read, wal_rgba, wal_size, Pack, World};
use std::ffi::CStr;
use std::os::raw::c_char;
use std::path::Path;

pub struct Map {
    pack: Pack,
    world: World,
    palette: Vec<u8>,
    /// Metres per map unit, as the mesh was turned.
    scale: f32,
}

/// Null when the archive or map cannot be read.
#[no_mangle]
pub unsafe extern "C" fn cbsp_open(pak: *const c_char, map: *const c_char, scale: f32) -> *mut Map {
    let (Ok(pak), Ok(map)) = (CStr::from_ptr(pak).to_str(), CStr::from_ptr(map).to_str()) else { return std::ptr::null_mut() };
    let Ok(mut pack) = Pack::open(Path::new(pak)) else { return std::ptr::null_mut() };
    let Some(bytes) = pack.read(map) else { return std::ptr::null_mut() };
    let palette = pack.read("pics/colormap.pcx").and_then(|p| pcx_palette(&p).map(<[u8]>::to_vec)).unwrap_or_default();
    let mut sizes = |t: &str| pack.read(&format!("textures/{t}.wal")).and_then(|w| wal_size(&w));
    let Ok(mut world) = read(&bytes, &mut sizes) else { return std::ptr::null_mut() };
    world.mesh.to_metres(scale);
    Box::into_raw(Box::new(Map { pack, world, palette, scale }))
}
#[no_mangle]
pub unsafe extern "C" fn cbsp_free(map: *mut Map) {
    drop(Box::from_raw(map));
}
/// vertices, indices, batches, lights
#[no_mangle]
pub unsafe extern "C" fn cbsp_counts(map: *const Map, out: *mut usize) {
    let m = &(*map).world;
    *out = m.mesh.positions.len();
    *out.add(1) = m.mesh.indices.len();
    *out.add(2) = m.mesh.batches.len();
    *out.add(3) = m.lights.len();
}
/// positions and normals 3 floats each, uvs 2, per vertex.
#[no_mangle]
pub unsafe extern "C" fn cbsp_vertices(map: *const Map, positions: *mut f32, normals: *mut f32, uvs: *mut f32) {
    let m = &(*map).world.mesh;
    std::ptr::copy_nonoverlapping(m.positions.as_ptr().cast(), positions, m.positions.len() * 3);
    std::ptr::copy_nonoverlapping(m.normals.as_ptr().cast(), normals, m.normals.len() * 3);
    std::ptr::copy_nonoverlapping(m.uvs.as_ptr().cast(), uvs, m.uvs.len() * 2);
}
/// The places a player may start: their count; with `out` not null, origin (map units, z up) and facing in degrees,
/// 4 floats each.
#[no_mangle]
pub unsafe extern "C" fn cbsp_starts(map: *const Map, out: *mut f32) -> usize {
    let s = &(*map).world.starts;
    if !out.is_null() {
        for (i, &([x, y, z], angle)) in s.iter().enumerate() {
            *out.cast::<[f32; 4]>().add(i) = [x, y, z, angle];
        }
    }
    s.len()
}
/// The lightmap's texels: their count; with `out` not null, 8 words each: position (metres, y up) as 3 floats, the
/// atlas texel as x | y << 16, the wall's normal as 3 floats, then its face (tile) number plus 1.
#[no_mangle]
pub unsafe extern "C" fn cbsp_texels(map: *const Map, out: *mut u32) -> usize {
    let t = &(*map).world.mesh.lightmap.texels;
    if !out.is_null() {
        for (i, x) in t.iter().enumerate() {
            let w = out.add(i * 8);
            for k in 0..3 {
                *w.add(k) = x.position[k].to_bits();
                *w.add(4 + k) = x.normal[k].to_bits();
            }
            *w.add(3) = x.at[0] | x.at[1] << 16;
            *w.add(7) = x.face + 1;
        }
    }
    t.len()
}
/// Lightmap coordinates, 2 floats per vertex.
#[no_mangle]
pub unsafe extern "C" fn cbsp_lightmap_uvs(map: *const Map, out: *mut f32) {
    let m = &(*map).world.mesh;
    std::ptr::copy_nonoverlapping(m.lightmap_uvs.as_ptr().cast(), out, m.lightmap_uvs.len() * 2);
}
/// The lightmap atlas: its size into `size`; with `out` not null, its RGB8 pixels (size[0]*size[1]*3 bytes).
#[no_mangle]
pub unsafe extern "C" fn cbsp_lightmap(map: *const Map, size: *mut u32, out: *mut u8) {
    let l = &(*map).world.mesh.lightmap;
    *size = l.size[0];
    *size.add(1) = l.size[1];
    if !out.is_null() {
        std::ptr::copy_nonoverlapping(l.rgb.as_ptr(), out, l.rgb.len());
    }
}
#[no_mangle]
pub unsafe extern "C" fn cbsp_indices(map: *const Map, out: *mut u32) {
    let m = &(*map).world.mesh;
    std::ptr::copy_nonoverlapping(m.indices.as_ptr(), out, m.indices.len());
}
/// Batch `i`: first index and count into out[0..2], flags and light value into out[2..4]. Returns its texture name
/// (valid until the map is freed), NUL-terminated in `name` of `room` bytes.
#[no_mangle]
pub unsafe extern "C" fn cbsp_batch(map: *const Map, i: usize, out: *mut i64, name: *mut u8, room: usize) {
    let m = &(*map).world.mesh;
    let (t, first, count) = m.batches[i];
    let tex = &m.textures[t];
    *out = i64::from(first);
    *out.add(1) = i64::from(count);
    *out.add(2) = i64::from(tex.flags);
    *out.add(3) = i64::from(tex.value);
    let n = tex.name.as_bytes();
    let k = n.len().min(room.saturating_sub(1));
    std::ptr::copy_nonoverlapping(n.as_ptr(), name, k);
    *name.add(k) = 0;
}
/// The RGBA8 pixels of batch `i`'s texture into `out` (room for size[0]*size[1]*4), its size into `size`.
/// With `out` null, only the size. Returns false if the archive has no such texture.
#[no_mangle]
pub unsafe extern "C" fn cbsp_texture(map: *mut Map, i: usize, size: *mut u32, out: *mut u8) -> bool {
    let m = &mut *map;
    let t = &m.world.mesh.textures[m.world.mesh.batches[i].0];
    let Some(wal) = m.pack.read(&format!("textures/{}.wal", t.name)) else { return false };
    if m.palette.len() < 768 {
        return false;
    }
    let Some((s, rgba)) = wal_rgba(&wal, &m.palette) else { return false };
    *size = s[0];
    *size.add(1) = s[1];
    if !out.is_null() {
        std::ptr::copy_nonoverlapping(rgba.as_ptr(), out, rgba.len());
    }
    true
}
/// Light `i`: origin (map units, z up) and colour, then intensity.
#[no_mangle]
pub unsafe extern "C" fn cbsp_light(map: *const Map, i: usize, out: *mut f32) {
    let l = &(&(*map).world.lights)[i];
    for k in 0..3 {
        *out.add(k) = l.origin[k];
        *out.add(3 + k) = l.colour[k];
    }
    *out.add(6) = l.intensity;
}
/// The sky's triangles: with `out` not null, 12 floats each (three corners, then the normal into the map), in metres.
/// Returns the triangle count; `value` gets the sky's light value (0 for none).
#[no_mangle]
pub unsafe extern "C" fn cbsp_sky(map: *const Map, out: *mut f32, value: *mut i32) -> usize {
    let m = &(*map).world.mesh;
    if !out.is_null() {
        std::ptr::copy_nonoverlapping(m.sky.as_ptr().cast(), out, m.sky.len() * 3);
    }
    if !value.is_null() {
        *value = m.sky_value;
    }
    m.sky.len() / 4
}
/// Which lightmap tiles (`cbsp_texels` face numbers minus 1) a camera at x, y, z (metres, y up) may see, by the map's
/// own visibility: with `out` not null, 1 or 0 per tile for up to `count` tiles. Returns the tile count.
#[no_mangle]
pub unsafe extern "C" fn cbsp_visible_tiles(map: *const Map, x: f32, y: f32, z: f32, out: *mut u8, count: usize) -> usize {
    let m = &*map;
    let seen = m.world.vis.visible_tiles([x, y, z], m.scale);
    if !out.is_null() {
        for (i, &v) in seen.iter().take(count).enumerate() {
            *out.add(i) = u8::from(v);
        }
    }
    seen.len()
}
