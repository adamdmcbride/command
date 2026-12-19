//! Check local Texture2D dependencies against the final PCK namespace, after overrides.
use super::{game, own};
use std::collections::HashSet;
use std::io::{BufRead, BufReader};
use std::path::{Path, PathBuf};

pub(super) fn validate(pack: &mut [(String, PathBuf)]) -> Result<(), String> {
    pack.sort_by(|a, b| a.0.cmp(&b.0));
    let find = |name: &str| pack.binary_search_by(|(key, _)| key.as_str().cmp(name)).ok().map(|i| &pack[i].1);
    let uid_cache = find("res://.godot/uid_cache.bin").is_some();
    let mut checked = HashSet::new();
    for (scene, source) in pack.iter() {
        if !game::ends(Path::new(scene), &["tscn", "tres"]) { continue; }
        let file = own::file(source).map_err(|e| format!("{scene}: {e}"))?;
        for line in BufReader::new(file).lines() {
            let line = line.map_err(|e| format!("{scene}: {e}"))?;
            let line = line.trim_start();
            // Only declarations before the first resource body are dependencies.
            if line.starts_with('[') && !line.starts_with("[gd_") && !line.starts_with("[ext_resource") { break; }
            let Some(path) = texture(line, uid_cache) else { continue };
            let Some(name) = local(scene, path) else { continue };
            if !checked.insert(name.clone()) || find(&format!("{name}.remap")).is_some() { continue; }
            let raw = find(&name).is_some();
            if let Some(note) = find(&format!("{name}.import")) {
                let text = own::read_text(note).map_err(|e| format!("{name}.import: {e}"))?;
                remap(&text, raw, |target| find(target).is_some())
                    .map_err(|why| format!("{scene} needs {name}: {why}, reimport the texture"))?;
            } else if !raw {
                return Err(format!("{scene} needs {name}: restore the texture or remove its reference"));
            }
        }
    }
    Ok(())
}

// Godot writes one tag per line. Consume whole fields, including legacy numeric IDs.
// Leave nonstandard or escaped values to the engine rather than guessing their names.
fn texture(line: &str, uid_cache: bool) -> Option<&str> {
    let mut rest = line.strip_prefix("[ext_resource")?;
    if !rest.starts_with(char::is_whitespace) { return None; }
    let (mut kind, mut path) = (None, None);
    while !rest.trim_start().starts_with(']') {
        let (key, value) = rest.trim_start().split_once('=')?;
        let value = value.trim_start();
        let (field, tail) = if let Some(s) = value.strip_prefix('"') {
            let pair = s.split_once('"')?;
            if pair.0.contains('\\') { return None; }
            pair
        } else {
            value.split_at(value.find(|c: char| c.is_whitespace() || c == ']')?)
        };
        match key.trim_end() {
            "uid" if uid_cache => return None,
            "type" => kind = Some(field),
            "path" => path = Some(field),
            _ => {}
        }
        rest = tail;
    }
    (kind == Some("Texture2D")).then_some(path?)
}

fn local(scene: &str, path: &str) -> Option<String> {
    let mut parts = Vec::new();
    let relative = if let Some(p) = path.strip_prefix("res://") {
        p
    } else {
        if path.is_empty() || path.contains(':') || path.starts_with('/') { return None; }
        if let Some((dir, _)) = scene.strip_prefix("res://")?.rsplit_once('/') {
            parts.extend(dir.split('/'));
        }
        path
    };
    for part in relative.split('/') {
        match part {
            "." | "" => (),
            ".." => { parts.pop()?; }
            _ => parts.push(part),
        }
    }
    Some(format!("res://{}", parts.join("/")))
}

// Feature paths are alternatives. The first plain path ends selection. Only reject
// missing variants when no candidate survives, since the host may differ from the target.
fn remap(text: &str, raw: bool, packed: impl Fn(&str) -> bool) -> Result<(), String> {
    let mut missing = None;
    let mut importer = "";
    for line in text.lines().map(str::trim).skip_while(|s| *s != "[remap]").skip(1).take_while(|s| !s.starts_with('[')) {
        let Some((key, value)) = line.split_once('=') else { continue };
        let key = key.trim();
        let value = value.trim();
        if key == "importer" { importer = value.trim_matches('"'); }
        if key != "path" && !key.starts_with("path.") { continue; }
        let Some((target, _)) = value.strip_prefix('"').and_then(|v| v.split_once('"')) else { continue };
        if target.is_empty() { continue; }
        if target.contains('\\') || !target.starts_with("res://") || packed(target) { return Ok(()); }
        missing.get_or_insert(target);
        if key == "path" { break; }
    }
    match missing {
        Some(target) => Err(format!("missing {target}")),
        // Custom importers may legitimately produce no saved file.
        None if raw && importer == "keep" => Ok(()),
        None if !matches!(importer, "" | "keep" | "texture" | "streamed_texture_2d") => Ok(()),
        None => Err("no import path".into()),
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn virtual_names_and_relative_paths_drive_validation() {
        let bench = own::Bench::new().unwrap();
        let scene = bench.path("replacement.tmp");
        own::write(&scene, "[gd_scene format=3]\n[ext_resource id=1 path = \"../a b.svg\" type = \"Texture2D\"]").unwrap();
        let mut pack = vec![("res://ui/main.tscn".into(), scene.clone())];
        assert!(validate(&mut pack).unwrap_err().contains("res://ui/main.tscn needs res://a b.svg"));
        own::write(&bench.path("raw"), "svg").unwrap();
        pack.push(("res://a b.svg".into(), bench.path("raw")));
        validate(&mut pack).unwrap();
        assert_eq!(pack[0].0, "res://a b.svg");
        assert_eq!(local("res://main.tscn", "./a.svg").unwrap(), "res://a.svg");
        assert_eq!(local("res://main.tscn", "uid://other"), None);
    }

    #[test]
    fn imported_texture_needs_a_packed_destination_even_when_icon_source_is_kept() {
        let bench = own::Bench::new().unwrap();
        let scene = bench.path("world");
        let note = bench.path("note");
        own::write(&scene, "[gd_resource type=\"Material\"]\n[ext_resource type=\"Texture2D\" path=\"res://sky.svg\" id=\"x\"]").unwrap();
        own::write(&note, "[remap]\nimporter=\"texture\"\n[deps]\npath=\"res://sky.svg\"").unwrap();
        let mut pack = vec![("res://sky.tres".into(), scene), ("res://sky.svg.import".into(), note.clone())];
        assert!(validate(&mut pack).unwrap_err().contains("no import path"));
        own::write(&note, "[remap]\npath=\"res://.godot/imported/sky.res\"").unwrap();
        own::write(&bench.path("icon"), "svg").unwrap();
        pack.push(("res://sky.svg".into(), bench.path("icon")));
        assert!(validate(&mut pack).unwrap_err().contains("missing res://.godot/imported/sky.res"));
        pack.push(("res://.godot/imported/sky.res".into(), bench.path("icon")));
        validate(&mut pack).unwrap();
        pack.retain(|(key, _)| key != "res://sky.svg");
        validate(&mut pack).unwrap();
    }

    #[test]
    fn feature_variants_are_alternatives_in_selection_order() {
        let has = |name: &str| name == "res://ok";
        for paths in [
            "path=\"res://ok\"\npath.etc2=\"res://absent\"",
            "path.etc2=\"res://absent\"\npath.s3tc=\"res://ok\"",
            "path.etc2=\"res://absent\"\npath = \"res://ok\" ; fallback",
        ] {
            remap(&format!("[remap]\n{paths}"), false, has).unwrap();
        }
        assert!(remap("[remap]\npath=\"res://absent\"\npath.etc2=\"res://ok\"", false, has).is_err());
        assert!(remap("[remap]\npath.etc2=\"res://absent\"\npath.s3tc=\"res://gone\"", false, has).is_err());
        remap("[remap]\nimporter=\"keep\"", true, has).unwrap();
    }

    #[test]
    fn scripts_and_body_text_do_not_create_dependencies() {
        let bench = own::Bench::new().unwrap();
        let scene = bench.path("main.tscn");
        own::write(&scene, "[gd_scene format=3]\n[ext_resource type=\"Script\" path=\"res://main.gd\" id=\"1\"]\n[node name=\"UI\"]\n[ext_resource type=\"Texture2D\" path=\"res://absent\"]").unwrap();
        validate(&mut [("res://main.tscn".into(), scene)]).unwrap();
    }
}
