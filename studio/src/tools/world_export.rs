//! Snapshots of the completed, editable world. Each unique mesh and texture
//! set is embedded once even when a forest contains thousands of instances.
use super::{
    own,
    stood::{encode, pack, word},
    world::checksum,
};
use crate::land::Land;
use serde_json::{json, Value};
use std::{collections::BTreeMap, path::Path};

fn name(s: &str) -> bool {
    !s.is_empty() && s.bytes().all(|c| c.is_ascii_alphanumeric() || matches!(c, b'-' | b'_'))
}

fn surface(land: &Land, ground: Option<Vec<u8>>) -> Result<Vec<u8>, String> {
    let mut pieces = vec![vec![]; 4];
    let mut low = f32::INFINITY;
    let mut high = f32::NEG_INFINITY;
    let side = if ground.is_some() { 257 } else { 2 };
    for j in 0..side {
        for i in 0..side {
            let at = j * side + i;
            let uv = [i, j].map(|x| x as f32 / (side - 1) as f32);
            let (h, n) = if ground.is_some() {
                (land.heights[at], land.normal(at))
            } else {
                (0., [0., 1., 0.])
            };
            low = low.min(h);
            high = high.max(h);
            pieces[0].extend(
                [uv[0] * 256. - 128., h, uv[1] * 256. - 128.]
                    .into_iter()
                    .flat_map(f32::to_le_bytes),
            );
            pieces[1].extend(n.into_iter().flat_map(f32::to_le_bytes));
            pieces[2].extend(uv.into_iter().flat_map(f32::to_le_bytes));
            if i + 1 < side && j + 1 < side {
                // Keep the same diagonal as Land::height.
                pieces[3].extend(
                    [at, at + side, at + side + 1, at, at + side + 1, at + 1]
                        .into_iter()
                        .flat_map(|x| (x as u32).to_le_bytes()),
                );
            }
        }
    }
    let mut doc = json!({"asset":{"version":"2.0"},"meshes":[{"primitives":[{"material":0}]}]});
    let images = if let Some(png) = ground {
        pieces.push(png);
        doc["textures"] = json!([{"source":0,"sampler":0}]);
        doc["samplers"] = json!([{"wrapS":33071,"wrapT":33071}]);
        doc["materials"] = json!([{"pbrMetallicRoughness":{"baseColorTexture":{"index":0}}}]);
        json!([{"bufferView":4,"mimeType":"image/png"}])
    } else {
        doc["materials"] = json!([{"alphaMode":"BLEND","doubleSided":true,"pbrMetallicRoughness":{"baseColorFactor":[0.025,0.38,0.52,0.78]}}]);
        Value::Null
    };
    pack(doc, pieces, images, [-128., low, -128.], [128., high, 128.]).ok_or_else(|| "could not pack surface".into())
}

#[derive(Default)]
struct Scene {
    doc: Value,
    bin: Vec<u8>,
    radius: f64,
}

impl Scene {
    fn push(&mut self, key: &str, value: Value) -> usize {
        if self.doc[key].is_null() {
            self.doc[key] = json!([]);
        }
        let rows = self.doc[key].as_array_mut().unwrap();
        rows.push(value);
        rows.len() - 1
    }

    // Accept only Studio's single-mesh stood::pack layout. Rebuild the index
    // references rather than copying scenes, URIs or extensions from disk.
    fn mesh(&mut self, file: &[u8], name: &str) -> Option<(usize, f64)> {
        let end = 20 + word(file, 12)?;
        if !file.starts_with(b"glTF\x02\0\0\0")
            || word(file, 8)? != file.len()
            || file.get(16..20)? != b"JSON"
            || file.get(end + 4..end + 8)? != b"BIN\0"
            || end + 8 + word(file, end)? != file.len()
            || end % 4 != 0
        {
            return None;
        }
        let source: Value = serde_json::from_slice(file.get(20..end)?).ok()?;
        let bin = &file[end + 8..];
        if self.bin.len() + bin.len() > 512 * 1024 * 1024 {
            return None;
        }
        let mut views = vec![];
        for view in source["bufferViews"].as_array()? {
            let start = view["byteOffset"].as_u64()?;
            let len = view["byteLength"].as_u64()?;
            if start.checked_add(len)? > bin.len() as u64 || start % 4 != 0 || len == 0 {
                return None;
            }
            views.push(self.push(
                "bufferViews",
                json!({"buffer":0,"byteOffset":self.bin.len() as u64+start,"byteLength":len}),
            ));
        }
        let mut attrs = vec![];
        let mut radius = 0f64;
        for (i, (ty, component, width)) in [("VEC3", 5126, 12), ("VEC3", 5126, 12), ("VEC2", 5126, 8), ("SCALAR", 5125, 4)]
            .into_iter()
            .enumerate()
        {
            let acc = &source["accessors"][i];
            let count = acc["count"].as_u64()?;
            if count == 0
                || acc["type"] != ty
                || acc["componentType"] != component
                || acc["bufferView"] != i
                || count.checked_mul(width)? != source["bufferViews"][i]["byteLength"].as_u64()?
            {
                return None;
            }
            let mut a = json!({"bufferView":views.get(i)?,"componentType":component,"count":count,"type":ty});
            if i == 0 {
                for k in ["min", "max"] {
                    let bounds = serde_json::from_value::<[f64; 3]>(acc[k].clone()).ok()?;
                    radius = radius.max(bounds.into_iter().map(f64::abs).fold(0., f64::max));
                    a[k] = json!(bounds);
                }
            }
            attrs.push(self.push("accessors", a));
        }
        let mut images = vec![];
        for image in source["images"].as_array().into_iter().flatten() {
            let view = views.get(image["bufferView"].as_u64()? as usize)?;
            let mime = image["mimeType"].as_str()?;
            if !matches!(mime, "image/png" | "image/jpeg") {
                return None;
            }
            images.push(self.push("images", json!({"bufferView":view,"mimeType":mime})));
        }
        let mut textures = vec![];
        for texture in source["textures"].as_array().into_iter().flatten() {
            let mut t = json!({"source":images.get(texture["source"].as_u64()? as usize)?});
            if let Some(i) = texture["sampler"].as_u64() {
                let mut sampler = source["samplers"].as_array()?.get(i as usize)?.clone();
                sampler
                    .as_object_mut()?
                    .retain(|k, v| matches!(k.as_str(), "wrapS" | "wrapT" | "minFilter" | "magFilter") && v.is_u64());
                t["sampler"] = json!(self.push("samplers", sampler));
            }
            textures.push(self.push("textures", t));
        }
        let index = source["meshes"][0]["primitives"][0]["material"].as_u64()?;
        let mut material = source["materials"].as_array()?.get(index as usize)?.clone();
        material.as_object_mut()?.remove("extensions");
        for key in [
            "/normalTexture",
            "/occlusionTexture",
            "/emissiveTexture",
            "/pbrMetallicRoughness/baseColorTexture",
            "/pbrMetallicRoughness/metallicRoughnessTexture",
        ] {
            if let Some(t) = material.pointer_mut(key) {
                let n = t["index"].as_u64()?;
                t.as_object_mut()?.remove("extensions");
                t["index"] = json!(textures.get(n as usize)?);
            }
        }
        let mat = self.push("materials", material);
        self.bin.extend(bin);
        let mesh=self.push("meshes",json!({"name":name,"primitives":[{"attributes":{"POSITION":attrs[0],"NORMAL":attrs[1],"TEXCOORD_0":attrs[2]},"indices":attrs[3],"material":mat}]}));
        Some((mesh, radius))
    }
}

pub(super) fn build(project: &Path, args: &Value, kind: &str) -> Result<Value, String> {
    let world = args["world"]
        .as_str()
        .filter(|s| name(s))
        .ok_or("give the name of a finished world")?;
    let worlds = project.join("worlds");
    let turn = own::lock(&worlds.join(format!(".{world}.lock")))?;
    // (a program another call is starting holds the lock for a moment, until it starts: wait that out, not a making)
    let free = (0..25).any(|_| turn.try_lock().is_ok() || { std::thread::sleep(std::time::Duration::from_millis(20)); false });
    if !free {
        return Err(format!("{world} is still being made"));
    }
    let folder = worlds.join(world);
    let read = |file: &str| own::read(&folder.join(file)).map_err(|e| format!("{file}: {e}"));
    let original = read("world.json")?;
    let about: Value = serde_json::from_slice(&original).map_err(|e| e.to_string())?;
    if about["schema"] != "command.world.v1"
        || about["stage"] != "ready"
        || about["points"].as_f64() != Some(257.)
        || about["metres"].as_f64() != Some(256.)
    {
        return Err("expected a finished 256 m Studio world".into());
    }
    let mut land = Land::new([256.; 2], 1.);
    let heights = read("heights.f32")?;
    if heights.len() != land.heights.len() * 4 {
        return Err("incomplete world heights".into());
    }
    for (h, b) in land.heights.iter_mut().zip(heights.chunks_exact(4)) {
        *h = f32::from_le_bytes(b.try_into().unwrap());
        if !h.is_finite() || h.abs() > 10000. {
            return Err("invalid world height".into());
        }
    }
    let mut scene = Scene::default();
    let mut texture = read("ground.png")?;
    if about["strokes"].as_array().is_some_and(|s| !s.is_empty()) {
        use crate::world_land::{apply, PIXELS};
        let (_, stride, height, rows) = super::inference::rgb_rows(&texture).ok_or("invalid ground texture")?;
        if stride != PIXELS*3+1 || height != PIXELS || rows.chunks_exact(stride).any(|r|r[0]!=0) {
            return Err("expected Studio RGB ground texture".into());
        }
        let mut rgb: Vec<u8> = rows.chunks_exact(stride).flat_map(|r|r[1..].iter().copied()).collect();
        apply(&mut land,&about["strokes"],&mut rgb,&mut []).ok_or("invalid terrain edit")?;
        texture=super::world::png(PIXELS,3,&rgb)?;
    }
    for (key, image) in [("terrain", Some(texture)), ("water", None)] {
        if image.is_none() && about["water"] != true {
            continue;
        }
        let (mesh, r) = scene.mesh(&surface(&land, image)?, key).ok_or("invalid surface")?;
        scene.radius = scene.radius.max(r);
        scene.push("nodes", json!({"name":key,"mesh":mesh}));
    }
    let mut known = BTreeMap::new();
    let places = about["places"].as_array().ok_or("missing placements")?;
    for row in places {
        let key = row[0].as_str().filter(|s| name(s)).ok_or("invalid model name")?;
        let model = &about["models"][key];
        let &(mesh, radius) = match known.get(key) {
            Some(pair) => pair,
            None => {
                let path = format!("models/{key}.glb");
                if model["file"] != path {
                    return Err(format!("invalid model path for {key}"));
                }
                let file = read(&path)?;
                if model["revision"].as_f64() != Some(checksum(&file) as f64) {
                    return Err(format!("changed model {key}"));
                }
                let pair = scene.mesh(&file, key).ok_or_else(|| format!("invalid Studio mesh {key}"))?;
                known.entry(key).or_insert(pair)
            }
        };
        let number = |i: usize| row[i].as_f64().filter(|x| x.abs() < 1e6).ok_or("invalid placement");
        let (x, z, yaw) = (number(1)?, number(2)?, number(3)?);
        let y = if number(4)? != 0. { 0. } else { land.height([x, z]) } - number(5)?;
        let scale = number(6)?.max(0.001);
        let (s, c) = (yaw * 0.5).sin_cos();
        scene.radius = scene.radius.max(x.abs().max(y.abs()).max(z.abs()) + radius * scale * 2.);
        scene.push(
            "nodes",
            json!({"name":key,"mesh":mesh,"translation":[x,y,z],"rotation":[0,s,0,c],"scale":[scale,scale,scale]}),
        );
    }
    if read("world.json")? != original {
        return Err("the world changed during export, build again".into());
    }
    let Scene { mut doc, bin, radius } = scene;
    doc["asset"] = json!({"version":"2.0","generator":"Command Engine Studio"});
    doc["scene"] = json!(0);
    doc["scenes"] = json!([{"name":world,"nodes":(0..doc["nodes"].as_array().unwrap().len()).collect::<Vec<_>>(),"extras":{"command":about}}]);
    doc["buffers"] = json!([{"byteLength":bin.len()}]);
    own::write(&project.join("build/.gdignore"), "")?;
    let out = project.join("build").join(kind);
    let file = match kind {
        "gltf" => {
            doc["buffers"][0]["uri"] = json!(format!("data:application/octet-stream;base64,{}", super::base64(&bin)));
            let path = out.join(format!("{world}.gltf"));
            own::write(&path, doc.to_string())?;
            path
        }
        "tiles" => {
            let folder = out.join(world);
            let glb = encode(doc, bin);
            let uri = format!("{:08x}.glb", checksum(&glb));
            own::write(&folder.join(&uri), glb)?;
            // A local sphere is unchanged by 3D Tiles' Y-up to Z-up conversion.
            let tiles = json!({"asset":{"version":"1.1"},"geometricError":0,"root":{
                "boundingVolume":{"sphere":[0,0,0,radius*3f64.sqrt()]},"refine":"REPLACE","geometricError":0,"content":{"uri":uri}}});
            let path = folder.join("tileset.json");
            own::write(&path, tiles.to_string())?;
            path
        }
        "glb" => {
            let path = out.join(format!("{world}.glb"));
            own::write(&path, encode(doc, bin))?;
            path
        }
        _ => return Err("unknown world format".into()),
    };
    Ok(json!({"file":file,"models":known.len(),"placements":places.len()}))
}

#[cfg(test)]
mod tests {
    use super::*;
    #[test]
    fn scene_preserves_instances_and_rejects_mixed_revisions() {
        let game = own::Bench::new().unwrap();
        let project = game.path("");
        let root = game.path("worlds/port");
        let (kind, model) = super::super::landmark::regional("town/pavilion", true, false, 10.)
            .unwrap()
            .unwrap();
        assert_eq!(kind, "shrine");
        let file = "models/house.glb";
        let about = json!({"schema":"command.world.v1","stage":"ready","metres":256,"points":257,"water":true,
            "models":{"house":{"file":file,"revision":checksum(&model)}},
            "places":[["house",4,8,0,0,0.25,1.2],["house",0,0,1,1,0.5,1]]});
        own::write(&root.join("world.json"), about.to_string()).unwrap();
        own::write(&root.join(file), model).unwrap();
        own::write(
            &root.join("ground.png"),
            super::super::world::png(1, 3, &[20, 40, 60]).unwrap(),
        )
        .unwrap();
        own::write(&root.join("heights.f32"), 2f32.to_le_bytes().repeat(257 * 257)).unwrap();
        let args = json!({"world":"port"});
        assert!(build(&project, &json!({"world":".."}), "glb").is_err());
        let lock = own::lock(&game.path("worlds/.port.lock")).unwrap();
        lock.try_lock().unwrap();
        assert!(build(&project, &args, "glb").is_err());
        drop(lock);
        let export = |kind| {
            let result = build(&project, &args, kind).unwrap();
            own::read(Path::new(result["file"].as_str().unwrap())).unwrap()
        };
        let glb = export("glb");
        assert!(game.path("build/.gdignore").is_file());
        let tiles: Value = serde_json::from_slice(&export("tiles")).unwrap();
        assert_eq!(
            glb,
            own::read(
                &game
                    .path("build/tiles/port")
                    .join(tiles["root"]["content"]["uri"].as_str().unwrap())
            )
            .unwrap()
        );
        let doc: Value = serde_json::from_slice(&glb[20..20 + word(&glb, 12).unwrap()]).unwrap();
        let mut gltf: Value = serde_json::from_slice(&export("gltf")).unwrap();
        assert!(gltf["buffers"][0]
            .as_object_mut()
            .unwrap()
            .remove("uri")
            .unwrap()
            .as_str()
            .unwrap()
            .starts_with("data:application/octet-stream;base64,"));
        assert_eq!(doc, gltf);
        assert_eq!(doc["accessors"][0]["min"][1], 2.);
        assert_eq!(doc["accessors"][0]["max"][1], 2.);
        assert_eq!(doc["nodes"][2]["mesh"], doc["nodes"][3]["mesh"]);
        assert_eq!(doc["nodes"][2]["translation"], json!([4., 1.75, 8.]));
        assert_eq!(doc["nodes"][3]["translation"][1], -0.5);
        assert_eq!(doc["meshes"][2]["primitives"][0]["indices"], 11);
        assert_eq!(doc["materials"][2]["pbrMetallicRoughness"]["baseColorTexture"]["index"], 1);
        own::write(&root.join(file), b"changed").unwrap();
        assert!(build(&project, &args, "glb").is_err());
        assert_eq!(glb, own::read(&game.path("build/glb/port.glb")).unwrap());
    }
}
