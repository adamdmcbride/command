//! Only the local maker reads checkpoints. Studio controls project input,
//! mesh validation, placement, material binding and atomic publication.
use super::stood::{pack, stood, word};
use serde_json::json;

pub(super) fn asset(
    data: &[u8],
    size: f64,
    generator: &str,
    seed: u64,
    grid: u64,
) -> Result<Vec<u8>, String> {
    let raw =
        unpack(data, generator, seed, grid).ok_or("native generator produced invalid mesh data")?;
    stood(&raw, size)
}

// Read one RGB8 PNG up to its checked IEND. Sparse models have a second,
// equally sized RGB8 image carrying glTF roughness and metallic channels.
fn checked_png(png: &[u8]) -> Option<(usize, usize, usize)> {
    let (end,stride,h,_) = rgb_rows(png)?;
    Some((end,stride,h))
}

pub(super) fn rgb_rows(png: &[u8]) -> Option<(usize, usize, usize, Vec<u8>)> {
    #[link(name = "z")]
    extern "C" {
        fn uncompress(dst: *mut u8, size: *mut usize, src: *const u8, len: usize) -> i32;
    }
    let mut bytes = png.strip_prefix(b"\x89PNG\r\n\x1a\n")?;
    let mut extent = None;
    let mut compressed = Vec::new();
    let be = |b: &[u8]| Some(u32::from_be_bytes(b.get(..4)?.try_into().ok()?) as usize);
    loop {
        let len = be(bytes)?;
        let chunk = bytes.get(4..8 + len)?;
        let payload = &chunk[4..];
        if be(bytes.get(8 + len..)?)? != super::world::checksum(chunk) {
            return None;
        }
        bytes = bytes.get(12 + len..)?;
        match &chunk[..4] {
            b"IHDR" if extent.is_none() && len == 13 => {
                let (w, h) = (be(payload)?, be(&payload[4..])?);
                if !(1..=4096).contains(&w)
                    || !(1..=4096).contains(&h)
                    || payload[8..] != [8, 2, 0, 0, 0]
                {
                    return None;
                }
                extent = Some((w * 3 + 1, h));
            }
            b"IDAT" if extent.is_some() => compressed.extend_from_slice(payload),
            b"IEND" if len == 0 && !compressed.is_empty() => break,
            _ if extent.is_some() && chunk[0].is_ascii_lowercase() => (),
            _ => return None,
        }
    }
    let (stride, h) = extent?;
    let mut len = stride * h;
    let mut rows = vec![0; len];
    // Both buffers remain allocated for the call. zlib gets their full bounds.
    let status = unsafe {
        uncompress(
            rows.as_mut_ptr(),
            &mut len,
            compressed.as_ptr(),
            compressed.len(),
        )
    };
    (status == 0 && len == rows.len() && rows.chunks_exact(stride).all(|row| row[0] <= 4))
        .then_some((png.len() - bytes.len(), stride, h, rows))
}

fn unpack(data: &[u8], generator: &str, seed: u64, grid: u64) -> Option<Vec<u8>> {
    let n = word(data, 0)?;
    let count = word(data, 4)?;
    if !(3..=800_000).contains(&n) || !(3..=800_000).contains(&count) || !count.is_multiple_of(3) {
        return None;
    }
    let xyz = data.get(8..8 + 12 * n)?;
    let start = 8 + 12 * n;
    let indices = data.get(start..start + 4 * count)?;
    let start = start + 4 * count;
    let uv = data.get(start..start + 8 * n)?;
    let png = data.get(start + 8 * n..)?;
    let (end, stride, height) = checked_png(png)?;
    let (base_color, second) = png.split_at(end);
    let sparse = matches!(generator, "trellis2" | "pixal3d");
    if sparse {
        if checked_png(second)? != (second.len(), stride, height) {
            return None;
        }
    } else if !second.is_empty() {
        return None;
    }
    let mut lo = [f32::MAX; 3];
    let mut hi = [f32::MIN; 3];
    for (i, bytes) in xyz.chunks_exact(4).enumerate() {
        let x = f32::from_le_bytes(bytes.try_into().ok()?);
        if !x.is_finite() || x.abs() > 2.0 {
            return None;
        }
        lo[i % 3] = lo[i % 3].min(x);
        hi[i % 3] = hi[i % 3].max(x);
    }
    if (0..3).any(|i| lo[i] >= hi[i]) {
        return None;
    }
    for bytes in indices.chunks_exact(4) {
        if word(bytes, 0)? >= n {
            return None;
        }
    }
    for bytes in uv.chunks_exact(4) {
        let x = f32::from_le_bytes(bytes.try_into().ok()?);
        if !(0.0..=1.0).contains(&x) {
            return None;
        }
    }
    let mut pieces = vec![
        xyz.to_vec(),
        vec![0; xyz.len()],
        uv.to_vec(),
        indices.to_vec(),
        base_color.to_vec(),
    ];
    let mut images = vec![json!({"bufferView":4,"mimeType":"image/png"})];
    let mut textures = vec![json!({"source":0})];
    let mut pbr = json!({"baseColorTexture":{"index":0}});
    let material = if sparse {
        pieces.push(second.to_vec());
        images.push(json!({"bufferView":5,"mimeType":"image/png"}));
        textures.push(json!({"source":1}));
        pbr["metallicRoughnessTexture"] = json!({"index":1});
        "decoded base color, metallic and roughness"
    } else {
        "Hunyuan3D Paint v2.0 RGB"
    };
    let about = json!({
        "asset":{"version":"2.0","generator":"Command Engine Studio","extras":{
            "generator":generator,"seed":seed.to_string(),"material":material,"grid":grid}},
        "meshes":[{"primitives":[{"material":0}]}],
        "textures":textures,
        "materials":[{"doubleSided":true,"pbrMetallicRoughness":pbr}]
    });
    pack(about, pieces, json!(images), lo, hi)
}

#[cfg(test)]
mod tests {
    use super::*;
    #[test]
    fn rejects_bad_native_mesh() {
        for data in [vec![], vec![0; 256], vec![255; 1024]] {
            assert!(asset(&data, 1.0, "hunyuan-mini", 1, 96).is_err());
        }
        let mut data = vec![3, 0, 0, 0, 3, 0, 0, 0];
        for v in [1f32, 0., 0., 0., 1., 0., 0., 0., 1.] {
            data.extend(v.to_le_bytes());
        }
        for i in [0u32, 1, 2] {
            data.extend(i.to_le_bytes());
        }
        data.extend([0; 24]);
        data.extend(b"\x89PNG\r\n\x1a\nIEND\xaeB\x60\x82");
        assert!(asset(&data, 1.0, "hunyuan-mini", 1, 96).is_err());
        data.truncate(80);
        data.extend(super::super::world::png(1, 3, &[64, 98, 177]).unwrap());
        let glb = asset(&data, 1.0, "hunyuan-mini", 1, 96).unwrap();
        assert!(super::super::stood::project(&glb, 2.0).is_ok());
        assert!(asset(&data, 1.0, "pixal3d", 1, 512).is_err());
        let mut dual = data.clone();
        dual.extend(super::super::world::png(1, 3, &[0, 77, 11]).unwrap());
        let sparse = asset(&dual, 1.0, "trellis2", 1, 1024).unwrap();
        let normalized = super::super::stood::project(&sparse, 2.0).unwrap();
        let doc: serde_json::Value =
            serde_json::from_slice(&normalized[20..20 + word(&normalized, 12).unwrap()]).unwrap();
        assert_eq!(
            doc["materials"][0]["pbrMetallicRoughness"]["metallicRoughnessTexture"]["index"],
            1
        );
        assert_eq!(doc["images"][1]["bufferView"], 5);
        assert!(asset(&dual, 1.0, "hunyuan-mini", 1, 96).is_err());
        dual.push(0);
        assert!(asset(&dual, 1.0, "pixal3d", 1, 512).is_err());
        let mut bad = data.clone();
        bad[100] ^= 1;
        assert!(asset(&bad, 1.0, "hunyuan-mini", 1, 96).is_err());
        let mut bad = data.clone();
        bad[44] = 3;
        assert!(asset(&bad, 1.0, "hunyuan-mini", 1, 96).is_err());
        data[8..12].copy_from_slice(&f32::NAN.to_le_bytes());
        assert!(asset(&data, 1.0, "hunyuan-mini", 1, 96).is_err());
    }
}
