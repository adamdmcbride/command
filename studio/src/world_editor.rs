//! Persist native World Builder edits without round-tripping source data through
//! Godot floats. An unchanged placement keeps its exact coordinates and yaw.
use serde_json::{json, Value};
use std::collections::BTreeMap;
use std::ffi::{c_char, CStr};
use std::fs::{self, File};
use std::io::Write;
use std::path::Path;

fn merge(original: &str, edits: &str) -> Option<String> {
    let mut world: Value = serde_json::from_str(original).ok()?;
    let update: Value = serde_json::from_str(edits).ok()?;
    let mut rows = BTreeMap::<&str, Vec<Option<&Value>>>::new();
    for row in world["places"].as_array()? {
        rows.entry(row[0].as_str()?).or_default().push(Some(row));
    }
    for edit in update["changes"].as_array()? {
        let group = rows.entry(edit[0].as_str()?).or_default();
        let index = edit[1].as_u64()? as usize;
        match edit[2].as_str()? {
            "add" if index == group.len() => group.push(None),
            "move" => *group.get_mut(index)? = None,
            "remove" if index < group.len() => {
                group.remove(index);
            }
            _ => return None,
        }
    }
    let mut places = Vec::new();
    let mut next = BTreeMap::<&str, usize>::new();
    for row in update["places"].as_array()? {
        let name = row[0].as_str()?;
        let index = next.entry(name).or_default();
        places.push(rows.get(name)?.get(*index)?.unwrap_or(row).clone());
        *index += 1;
    }
    if rows.values().map(Vec::len).sum::<usize>() != places.len() {
        return None;
    }
    world["places"] = Value::Array(places);
    if let Some(flag) = update["skirmish"].as_bool() {
        world["skirmish"] = json!(flag);
    }
    if let Some(strokes) = update.get("strokes") {
        strokes.as_array()?;
        world["strokes"] = strokes.clone();
        for key in ["water", "low", "high"] {
            world[key] = update.get(key)?.clone();
        }
    }
    world["geometry"] = update["geometry"].clone();
    world["edited"] = json!(true);
    Some(world.to_string())
}

fn publish(folder: &Path, original: &str, edits: &str) -> Option<i32> {
    let name = folder.file_name()?.to_str()?;
    let parent = folder.parent()?;
    let manifest = folder.join("world.json");
    let stamp = folder.join("world.rev");
    let text = merge(original, edits)?;
    // Share make's existing lock. The player may read it but cannot create hidden files.
    let lock = File::open(parent.join(format!(".{name}.lock"))).ok()?;
    lock.try_lock().ok()?;
    if fs::read_to_string(&manifest).ok()? != original {
        return Some(-1);
    }
    let old = fs::read_to_string(&stamp).ok()?;
    let (land, _) = old.split_once('-')?;
    let hash = |s: &str| crate::hash(s.bytes().map(u64::from));
    let new_land = if serde_json::from_str::<Value>(original).ok()?["strokes"]
        != serde_json::from_str::<Value>(&text).ok()?["strokes"]
    {
        format!("{:016x}", hash(&text))
    } else {
        land.to_string()
    };
    let revision = format!("{new_land}-{:016x}", hash(&text));
    let versions = folder.join(".versions");
    if !versions.exists() {
        fs::create_dir(&versions).ok()?;
    }
    if !versions.symlink_metadata().ok()?.is_dir() {
        return None;
    }
    let backup = versions.join(format!("{:016x}.json", hash(original)));
    if !backup.exists() {
        File::create_new(&backup)
            .ok()?
            .write_all(original.as_bytes())
            .ok()?;
    }
    if fs::read_to_string(backup).ok()? != original {
        return None;
    }
    let write = |dest: &Path, bytes: &str| {
        let path = folder.join(format!("save-{}-{}.tmp", std::process::id(), hash(bytes)));
        let mut temp = File::create_new(&path)?;
        let result = temp
            .write_all(bytes.as_bytes())
            .and_then(|_| temp.sync_all());
        drop(temp);
        let result = result.and_then(|_| fs::rename(&path, dest));
        if result.is_err() {
            let _ = fs::remove_file(path);
        }
        result
    };
    write(&manifest, &text).ok()?;
    // A stamp failure after rename must not invite the same edit a second time.
    Some(if write(&stamp, &revision).is_ok() {
        1
    } else {
        2
    })
}

// Only the native scene calls this. The three UTF-8 buffers live through the call.
#[unsafe(no_mangle)]
unsafe extern "C" fn command_world_commit(
    folder: *const c_char,
    source: *const c_char,
    edits: *const c_char,
) -> i32 {
    let args = [folder, source, edits].map(|p| unsafe { CStr::from_ptr(p) }.to_str());
    let [Ok(path), Ok(before), Ok(changes)] = args else {
        return 0;
    };
    publish(Path::new(path), before, changes).unwrap_or(0)
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn edit_preserves_large_seed_and_untouched_copy_after_deletion() {
        let original = json!({"seed":u64::MAX,"places":[["a",1],["a",2.123456789],["b",4]]});
        let edits = json!({"places":[["a",2.12],["b",5],["c",9]],
            "changes":[["a",0,"remove"],["b",0,"move"],["c",0,"add"]]});
        let result: Value =
            serde_json::from_str(&merge(&original.to_string(), &edits.to_string()).unwrap())
                .unwrap();
        assert_eq!(result["seed"], u64::MAX);
        assert_eq!(
            result["places"],
            json!([["a", 2.123456789], ["b", 5], ["c", 9]])
        );
        assert!(merge(&result.to_string(), &edits.to_string()).is_none());
    }
}
