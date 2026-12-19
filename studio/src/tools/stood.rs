//! A model as an AI makes it, made fit for a game: upright on the ground in the middle, so big, its face to -z, lit smoothly.
use serde_json::{json, Value};
use std::collections::{HashMap, HashSet};

type Point = [f64; 3];

pub(super) fn word(data: &[u8], at: usize) -> Option<usize> {
    Some(u32::from_le_bytes(data.get(at..at + 4)?.try_into().ok()?) as usize)
}

fn dot(a: Point, b: Point) -> f64 {
    a[0] * b[0] + a[1] * b[1] + a[2] * b[2]
}

fn turned(p: Point, by: f64) -> Point {
    let (sin, cos) = by.sin_cos();
    [p[0] * cos + p[2] * sin, p[1], p[2] * cos - p[0] * sin]
}

fn unit(p: Point) -> Point {
    let long = dot(p, p).sqrt();
    if long > 0.0 { p.map(|x| x / long) } else { [0.0, 1.0, 0.0] }
}

/// How far round it stands askew: most things are the same left and right, so the turn that makes it most so. 0 if none is much better.
fn askew(points: &[Point]) -> f64 {
    let bound = |pick: fn(f64, f64) -> f64, from| points.iter().fold([from; 3], |b, p| std::array::from_fn(|i| pick(b[i], p[i])));
    let (low, high) = (bound(f64::min, f64::MAX), bound(f64::max, f64::MIN));
    let cell = (0..3).map(|i| high[i] - low[i]).fold(1e-9, f64::max) / 28.0;
    let cube = |p: Point| p.map(|x| (x / cell).round() as i32);
    let full: HashSet<[i32; 3]> = points.iter().map(|p| cube(*p)).collect();
    let few: Vec<Point> = points.iter().step_by(points.len() / 4000 + 1).copied().collect();
    let middle: Point = std::array::from_fn(|i| few.iter().map(|p| p[i]).sum::<f64>() / few.len().max(1) as f64);
    let same = |by: f64| {
        let across = [by.cos(), 0.0, -by.sin()];
        (-2..=2).map(|shift| {
            few.iter().filter(|p| {
                let far = 2.0 * (dot(**p, across) - dot(middle, across) - f64::from(shift) * cell * 0.5);
                full.contains(&cube([p[0] - far * across[0], p[1], p[2] - far * across[2]]))
            }).count()
        }).max().unwrap_or(0) as f64 / few.len().max(1) as f64
    };
    let best = (-45..=45).map(|degrees| f64::from(degrees).to_radians()).map(|by| (same(by), by)).max_by(|a, b| a.0.total_cmp(&b.0));
    best.filter(|(much, _)| *much > same(0.0) + 0.15).map_or(0.0, |(_, by)| by)
}

/// `size`: its longest side in metres. The .glb has one mesh of triangles, with a picture.
pub fn stood(glb: &[u8], size: f64) -> Result<Vec<u8>, String> {
    put(glb, size, false).ok_or_else(|| "the model made is not a .glb that can be read".to_string())
}

/// Keep Studio's -Z front. Raw ComfyUI and HunyuanPaintMLX output uses
/// the kit convention. Require a baked primitive with packed XYZ, UV and u32.
pub(super) fn project(glb: &[u8], size: f64) -> Result<Vec<u8>, String> {
    put(glb, size, true).ok_or_else(|| "expected one baked Studio, ComfyUI or HunyuanPaintMLX textured mesh".to_owned())
}

fn put(glb: &[u8], size: f64, project: bool) -> Option<Vec<u8>> {
    let long = word(glb, 12).filter(|_| glb.starts_with(b"glTF"))?;
    let about: Value = serde_json::from_slice(glb.get(20..20 + long)?).ok()?;
    let data = glb.get(28 + long..)?;
    let view = |index: &Value| -> Option<&[u8]> {
        let view = &about["bufferViews"][index.as_u64()? as usize];
        let at = view["byteOffset"].as_u64().unwrap_or(0) as usize;
        data.get(at..at.checked_add(view["byteLength"].as_u64()? as usize)?)
    };
    let words = |index: &Value| -> Option<Vec<[u8; 4]>> {
        Some(view(&about["accessors"][index.as_u64()? as usize]["bufferView"])?.chunks_exact(4).map(|four| [four[0], four[1], four[2], four[3]]).collect())
    };
    let part = &about["meshes"][0]["primitives"][0];
    let studio = about["nodes"][0]["name"] == "Model" && part["indices"] == 3 && part["attributes"]["POSITION"] == 0;
    if project {
        let node = about["nodes"][0].as_object()?;
        if !studio && !matches!(about["asset"]["generator"].as_str(), Some("ComfyUI" | "HunyuanPaintMLX.GLB"))
            || about["nodes"].as_array()?.len()!=1 || about["meshes"].as_array()?.len()!=1
            || about["meshes"][0]["primitives"].as_array()?.len()!=1 || about["nodes"][0]["mesh"] != 0
            || ["rotation","scale","translation","matrix","skin"].iter().any(|k|node.contains_key(*k))
            || part["mode"].as_u64().unwrap_or(4)!=4 || about["images"].as_array()?.is_empty()
            || word(glb,8)?!=glb.len() || word(glb,4)?!=2 || word(glb,20+long)?!=data.len() {
            return None;
        }
        for (index, ty, code, width) in [(&part["attributes"]["POSITION"],"VEC3",5126,12),
            (&part["attributes"]["TEXCOORD_0"],"VEC2",5126,8),(&part["indices"],"SCALAR",5125,4)] {
            let a=&about["accessors"][index.as_u64()? as usize];
            let v=&about["bufferViews"][a["bufferView"].as_u64()? as usize];
            if a["type"]!=ty || a["componentType"]!=code || a["byteOffset"].as_u64().unwrap_or(0)!=0
                || v["byteStride"].as_u64().unwrap_or(width)!=width || v["buffer"]!=0
                || a["count"].as_u64()?.checked_mul(width)?!=v["byteLength"].as_u64()? {return None;}
        }
    }
    let floats = |name: &str| Some(words(&part["attributes"][name])?.into_iter().map(f32::from_le_bytes).collect::<Vec<f32>>());
    let mut points: Vec<Point> = floats("POSITION")?.chunks_exact(3).map(|p| [p[0], p[1], p[2]].map(f64::from)).collect();
    let spots = floats("TEXCOORD_0")?;
    let corners: Vec<usize> = words(&part["indices"])?.into_iter().map(|four| u32::from_le_bytes(four) as usize).collect();
    if corners.is_empty() || !corners.len().is_multiple_of(3) || !points.iter().flatten().all(|v| v.is_finite()) || !spots.iter().all(|v| v.is_finite())
        || spots.len() != points.len() * 2 || corners.iter().any(|at| *at >= points.len()) {
        return None;
    }
    // it was drawn from the front, and faces +z
    let mut seen = points.clone();
    seen.extend(corners.chunks_exact(3).map(|c| std::array::from_fn(|i| c.iter().map(|at| points[*at][i]).sum::<f64>() / 3.0)));
    let by = if project && studio { 0.0 } else { std::f64::consts::PI - askew(&seen) };
    points.iter_mut().for_each(|p| *p = turned(*p, by));
    let side = |i: usize| points.iter().fold((f64::MAX, f64::MIN), |(low, high), p| (low.min(p[i]), high.max(p[i])));
    let sides = [side(0), side(1), side(2)];
    let scale = size / sides.iter().map(|(low, high)| high - low).fold(0.0, f64::max);
    if !scale.is_finite() {
        return None;
    }
    let middle = [(sides[0].0 + sides[0].1) / 2.0, sides[1].0, (sides[2].0 + sides[2].1) / 2.0];
    points.iter_mut().for_each(|p| *p = std::array::from_fn(|i| (p[i] - middle[i]) * scale));

    // each corner looks where the faces round it do, but for those past a sharp edge
    let faces: Vec<Point> = corners.chunks_exact(3).map(|c| {
        let way = |to: usize| -> Point { std::array::from_fn(|i| points[c[to]][i] - points[c[0]][i]) };
        let (a, b) = (way(1), way(2));
        [a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]]
    }).collect();
    let here = |at: usize| points[at].map(|x| (x / size * 1e5).round() as i64);
    let mut round: HashMap<[i64; 3], Vec<usize>> = HashMap::new();
    corners.iter().enumerate().for_each(|(i, at)| round.entry(here(*at)).or_default().push(i / 3));
    let mut known: HashMap<(usize, [i8; 3]), u32> = HashMap::new();
    let (mut order, mut places, mut looks, mut paints) = (Vec::new(), Vec::new(), Vec::new(), Vec::new());
    let (mut low, mut high) = ([f32::MAX; 3], [f32::MIN; 3]);
    for (i, at) in corners.iter().enumerate().take(faces.len() * 3) {
        let mine = unit(faces[i / 3]);
        let sum = round[&here(*at)].iter().filter(|face| dot(unit(faces[**face]), mine) > 0.5).fold([0.0; 3], |sum, face| std::array::from_fn(|k| sum[k] + faces[*face][k]));
        let look = unit(sum);
        let next = known.len() as u32;
        let number = *known.entry((*at, look.map(|x| (x * 60.0) as i8))).or_insert(next);
        if number == next {
            let place = points[*at].map(|x| x as f32);
            low = std::array::from_fn(|k| low[k].min(place[k]));
            high = std::array::from_fn(|k| high[k].max(place[k]));
            places.extend(place.iter().flat_map(|x| x.to_le_bytes()));
            looks.extend(look.iter().flat_map(|x| (*x as f32).to_le_bytes()));
            paints.extend(spots[at * 2..at * 2 + 2].iter().flat_map(|x| x.to_le_bytes()));
        }
        order.extend(number.to_le_bytes());
    }

    let mut pieces = vec![places, looks, paints, order];
    let mut images = about["images"].clone();
    for image in images.as_array_mut().into_iter().flatten() {
        let picture = view(&image["bufferView"])?.to_vec();
        image["bufferView"] = json!(pieces.len());
        pieces.push(picture);
    }
    pack(about, pieces, images, low, high)
}

pub(super) fn pack(mut about: Value, pieces: Vec<Vec<u8>>, images: Value, low: [f32; 3], high: [f32; 3]) -> Option<Vec<u8>> {
    let many = pieces[0].len() / 12;
    let accessors = json!([
        {"bufferView": 0, "componentType": 5126, "count": many, "type": "VEC3", "min": low, "max": high}, {"bufferView": 1, "componentType": 5126, "count": many, "type": "VEC3"},
        {"bufferView": 2, "componentType": 5126, "count": many, "type": "VEC2"}, {"bufferView": 3, "componentType": 5125, "count": pieces[3].len() / 4, "type": "SCALAR"}]);
    let mesh = json!([{"primitives": [{"attributes": {"POSITION": 0, "NORMAL": 1, "TEXCOORD_0": 2}, "indices": 3, "material": about["meshes"][0]["primitives"][0]["material"]}]}]);
    let (mut views, mut buffer) = (Vec::new(), Vec::new());
    for piece in pieces {
        views.push(json!({"buffer": 0, "byteOffset": buffer.len(), "byteLength": piece.len()}));
        buffer.extend(piece);
        buffer.resize(buffer.len().next_multiple_of(4), 0u8);
    }
    for (key, value) in [("images", images), ("accessors", accessors), ("bufferViews", json!(views)), ("buffers", json!([{"byteLength": buffer.len()}])),
        ("meshes", mesh), ("nodes", json!([{"name": "Model", "mesh": 0}])), ("scenes", json!([{"nodes": [0]}])), ("scene", json!(0))] {
        about[key] = value;
    }
    // what painted it says only its colours, and calls it all metal, which is dark
    for material in about["materials"].as_array_mut().into_iter().flatten() {
        let made_of = &mut material["pbrMetallicRoughness"];
        if made_of["metallicRoughnessTexture"].is_null() {
            made_of["metallicFactor"] = json!(0.0);
            made_of["roughnessFactor"] = json!(0.8);
        }
        made_of.as_object_mut().into_iter().for_each(|fields| fields.retain(|_, value| !value.is_null()));
    }
    about.as_object_mut()?.retain(|_, value| !value.is_null());
    Some(encode(about, buffer))
}

pub(super) fn encode(about: Value, buffer: Vec<u8>) -> Vec<u8> {
    let mut text = about.to_string().into_bytes();
    text.resize(text.len().next_multiple_of(4), b' ');
    let mut out = b"glTF\x02\0\0\0".to_vec();
    out.extend(((28 + text.len() + buffer.len()) as u32).to_le_bytes());
    for (kind, piece) in [(b"JSON", text), (b"BIN\0", buffer)] {
        out.extend((piece.len() as u32).to_le_bytes());
        out.extend(kind);
        out.extend(piece);
    }
    out
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn a_made_model_stands_upright_on_the_ground_with_its_face_to_us() {
        // a wedge with a point at +z, and that 20 degrees askew
        let mut points: Vec<Point> = (0..40).flat_map(|i| (0..40).flat_map(move |k| {
            let (along, up) = (f64::from(i) / 39.0, f64::from(k) / 39.0);
            [[-0.3 * (1.0 - along), up, 2.0 * along], [0.3 * (1.0 - along), up, 2.0 * along]]
        })).collect();
        points = points.into_iter().map(|p| turned(p, 20f64.to_radians())).collect();
        assert!((askew(&points).to_degrees() - 20.0).abs() <= 2.0, "{}", askew(&points).to_degrees());
        let corners: Vec<u32> = (0..39).flat_map(|i| (0..39).flat_map(move |k| (0..2).flat_map(move |side| {
            let at = (i * 40 + k) * 2 + side;
            [at, at + 2, at + 80, at + 80, at + 2, at + 82]
        }))).collect();
        let mut data: Vec<u8> = points.iter().flatten().flat_map(|x| (*x as f32).to_le_bytes()).collect();
        data.resize(points.len() * 20, 0);
        data.extend(corners.iter().flat_map(|at| at.to_le_bytes()));
        let (a, b, c) = (points.len() * 12, points.len() * 8, corners.len() * 4);
        let mut text = json!({"meshes": [{"primitives": [{"attributes": {"POSITION": 0, "TEXCOORD_0": 1}, "indices": 2, "material": 0}]}], "materials": [{}],
            "accessors": [{"bufferView": 0}, {"bufferView": 1}, {"bufferView": 2}],
            "bufferViews": [{"byteLength": a}, {"byteOffset": a, "byteLength": b}, {"byteOffset": a + b, "byteLength": c}]}).to_string();
        text.push_str(&" ".repeat(text.len().next_multiple_of(4) - text.len()));
        let glb = [b"glTF\x02\0\0\0\0\0\0\0", &(text.len() as u32).to_le_bytes()[..], b"JSON", text.as_bytes(), &(data.len() as u32).to_le_bytes(), b"BIN\0", &data].concat();
        let made = stood(&glb, 4.0).unwrap();
        assert_eq!(word(&made, 8), Some(made.len()));
        let long = word(&made, 12).unwrap();
        let about: Value = serde_json::from_slice(&made[20..20 + long]).unwrap();
        assert_eq!(about["materials"][0]["pbrMetallicRoughness"]["metallicFactor"], json!(0.0));
        let place = &about["accessors"][0];
        for (key, right) in [("min", [-0.6, 0.0, -2.0]), ("max", [0.6, 2.0, 2.0])] {
            for (i, right) in right.into_iter().enumerate() {
                assert!((place[key][i].as_f64().unwrap() - right).abs() < 0.1, "{place}");
            }
        }
        let number = |view: usize, at: usize| {
            let from = 28 + long + about["bufferViews"][view]["byteOffset"].as_u64().unwrap() as usize + at * 4;
            f32::from_le_bytes(made[from..from + 4].try_into().unwrap())
        };
        let many = place["count"].as_u64().unwrap() as usize;
        for at in 0..many {
            let look: Point = std::array::from_fn(|i| f64::from(number(1, at * 3 + i)));
            assert!((dot(look, look) - 1.0).abs() < 1e-4);
            // it comes to its point at -z
            assert!(number(0, at * 3 + 2) > -1.9 || number(0, at * 3).abs() < 0.1);
        }
        assert!(stood(b"no", 1.0).is_err());
    }
}
