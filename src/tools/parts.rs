//! The engine's parts that are scripts (parts/*.gd): a game has those that it names.
use std::path::{Path, PathBuf};

// PARTS: [(class, script)], by build.rs
include!(concat!(env!("OUT_DIR"), "/parts.rs"));

fn named(text: &str, name: &str) -> bool {
    let letter = |c: char| c.is_alphanumeric() || c == '_';
    text.match_indices(name).any(|(at, _)| !text[..at].ends_with(letter) && !text[at + name.len()..].starts_with(letter))
}

/// Those that some of these texts name, and those that they do.
fn used(all: &[(&'static str, &'static str)], texts: &[String]) -> Vec<(&'static str, &'static str)> {
    let own = |name: &str| texts.iter().any(|text| text.lines().any(|line| line.trim_start().trim_start_matches("@abstract ").strip_prefix("class_name ").is_some_and(|rest| rest.split_whitespace().next() == Some(name))));
    let mut found: Vec<(&str, &str)> = all.iter().copied().filter(|(name, _)| texts.iter().any(|text| named(text, name)) && !own(name)).collect();
    let mut i = 0;
    while i < found.len() {
        let text = found[i].1;
        for one in all {
            if !found.contains(one) && named(text, one.0) && !own(one.0) {
                found.push(*one);
            }
        }
        i += 1;
    }
    found
}

/// Puts the parts that a game uses where its engine finds them: their places in the game, and on the disk.
pub fn place(project: &Path, files: &[(PathBuf, std::time::SystemTime)]) -> Result<Vec<(String, PathBuf)>, String> {
    let mut texts: Vec<String> = files.iter().filter(|(path, _)| super::game::ends(path, &["gd", "tscn", "tres"])).filter_map(|(path, _)| super::own::read_text(path).ok()).collect();
    // rules in JavaScript that say game.host(...) are played together
    if files.iter().any(|(path, _)| super::game::ends(path, &["js"]) && super::own::read_text(path).is_ok_and(|text| text.contains(".host("))) {
        texts.push("CommandOnline".into());
    }
    let folder = project.join(".godot/parts");
    let mut places = Vec::new();
    for (name, text) in used(PARTS, &texts) {
        let path = folder.join(format!("{name}.gd"));
        super::game::write_new(&path, text)?;
        places.push((format!(".godot/parts/{name}.gd"), path));
        // its shaders (Name_what.gdshader, or Name.gdshader) go beside it: the part loads them from res://.godot/parts/
        for (shader, code) in PART_SHADERS.iter().filter(|(shader, _)| *shader == name || shader.strip_prefix(name).is_some_and(|rest| rest.starts_with('_'))) {
            let path = folder.join(format!("{shader}.gdshader"));
            super::game::write_new(&path, code)?;
            places.push((format!(".godot/parts/{shader}.gdshader"), path));
        }
    }
    Ok(places)
}

#[cfg(test)]
pub fn all() -> &'static [(&'static str, &'static str)] {
    PARTS
}

#[cfg(test)]
mod tests {
    #[test]
    fn every_shader_of_a_part_belongs_to_a_part() {
        assert!(!super::PART_SHADERS.is_empty());
        for (shader, code) in super::PART_SHADERS {
            assert!(super::PARTS.iter().any(|(name, _)| shader == name || shader.strip_prefix(name).is_some_and(|rest| rest.starts_with('_'))), "{shader} has no part");
            assert!(code.contains("shader_type"), "{shader} is not a shader");
        }
    }

    #[test]
    fn a_game_has_the_parts_it_names() {
        let all = [("CommandA", "class_name CommandA\nvar b: CommandB"), ("CommandB", ""), ("CommandC", "")];
        let has = |text: &str| super::used(&all, &[text.to_string()]).iter().map(|(name, _)| *name).collect::<Vec<_>>();
        assert_eq!(has("var a := CommandA.new()"), ["CommandA", "CommandB"]);
        assert_eq!(has("CommandAnt CommandB2 myCommandC"), [""; 0]);
        assert_eq!(has("class_name CommandA"), [""; 0]);
    }
}
