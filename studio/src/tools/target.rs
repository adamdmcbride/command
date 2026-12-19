//! Asset presets for the Pi export step. A preset does not switch the runtime kit.
//!
//! The steps, each of which is the engine's own where it has one:
//! - texture cap: no picture larger than `max_texture` across (the engine's picture import, `most`)
//! - texture format: what the target's GPU holds compressed (the project setting `import_etc2_astc` or `import_s3tc_bptc`)
//! - mesh levels: made by the engine's mesh optimiser when a model is imported (command_files.cpp); which level is drawn is the game's
//!   quality controller's, not decided here
//! - chunks: still map things drawn in square chunks of `chunk_size`, each hidden from farther than `chunk_range` (visibility range)
//! - pictures: a thing smaller than `impostor_px` on the screen is drawn as a picture of itself
//!
//! The last two are the same three numbers a game keeps for each board (`board_profiles_v1.gd`, one place); a build for a Studio game passes them as
//! `board_assets/*` settings, which stand over the board's row.
use serde_json::{json, Value};

#[derive(Debug, PartialEq, Clone)]
pub struct Target {
    pub name: &'static str,
    /// No picture is larger than this across (0: as it is).
    pub max_texture: u32,
    /// etc2_astc (Raspberry Pi, phones, Apple GPUs), s3tc_bptc (desktop GPUs), or none (left as it is).
    pub texture_format: &'static str,
    /// A chunk of still things is this many world units across.
    pub chunk_size: f64,
    /// A chunk is not drawn from farther than this (world units; 0: from anywhere).
    pub chunk_range: f64,
    /// A thing smaller than this many pixels on the screen is a picture (0: never).
    pub impostor_px: f64,
}

/// The numbers of each target. Chunks and a range are measured on the Pi bench (a steady-state battle): chunk 128 and ranges to 6000 gave no
/// gain over 1024 and no range once the map was merged, so every target starts as the game did; the numbers are here to be tuned per target.
pub fn named(name: &str) -> Option<Target> {
    Some(match name {
        "pi5" | "pi" => Target { name: "pi5", max_texture: 2048, texture_format: "etc2_astc", chunk_size: 1024.0, chunk_range: 0.0, impostor_px: 18.0 },
        "steam-deck" | "deck" => Target { name: "steam-deck", max_texture: 4096, texture_format: "s3tc_bptc", chunk_size: 1024.0, chunk_range: 0.0, impostor_px: 18.0 },
        "mac" => Target { name: "mac", max_texture: 8192, texture_format: "etc2_astc", chunk_size: 1024.0, chunk_range: 0.0, impostor_px: 18.0 },
        "windows" => Target { name: "windows", max_texture: 8192, texture_format: "s3tc_bptc", chunk_size: 1024.0, chunk_range: 0.0, impostor_px: 18.0 },
        "web" => Target { name: "web", max_texture: 2048, texture_format: "etc2_astc", chunk_size: 1024.0, chunk_range: 0.0, impostor_px: 18.0 },
        _ => return None,
    })
}

impl Target {
    /// From a build's arguments: `target` names one, and any number of it can be set by its own name (`max_texture`, `chunk_size`, ...).
    pub fn from(args: &Value, default: &str) -> Result<Target, String> {
        let name = match args.get("target") {
            Some(value) => value.as_str().ok_or("target must be a string")?,
            None => default,
        };
        let mut one = named(name).ok_or_else(|| format!("target is one of pi5, steam-deck, mac, windows, web, not {name}"))?;
        let number = |key: &str, low: f64, high: f64| -> Result<Option<f64>, String> {
            match args[key].as_f64() {
                None if args.get(key).is_some() => Err(format!("{key} must be a number")),
                None => Ok(None),
                Some(value) if (low..=high).contains(&value) => Ok(Some(value)),
                Some(value) => Err(format!("{key} is from {low} to {high}, not {value}")),
            }
        };
        if let Some(value) = args.get("texture_format") {
            let format = value.as_str().ok_or("texture_format must be a string")?;
            one.texture_format = match format {
                "etc2_astc" => "etc2_astc",
                "s3tc_bptc" => "s3tc_bptc",
                "none" => "none",
                _ => return Err(format!("texture_format is one of etc2_astc, s3tc_bptc, none, not {format}")),
            };
        }
        if let Some(value) = args.get("max_texture") {
            one.max_texture = value.as_u64().filter(|&v| v <= 16384).ok_or("max_texture must be an integer from 0 to 16384")? as u32;
        }
        if let Some(value) = number("chunk_size", 64.0, 8192.0)? { one.chunk_size = value; }
        if let Some(value) = number("chunk_range", 0.0, 100000.0)? { one.chunk_range = value; }
        if let Some(value) = number("impostor_px", 1.0, 256.0)? { one.impostor_px = value; }
        Ok(one)
    }

    /// The target's lines of an override.cfg's `[rendering]` section.
    pub fn rendering(&self) -> String {
        format!("textures/vram_compression/import_etc2_astc={}\ntextures/vram_compression/import_s3tc_bptc={}\n", self.texture_format == "etc2_astc", self.texture_format == "s3tc_bptc")
    }

    /// The `[board_assets]` section: the numbers the game's scripts read (a still thing's chunk, when it is hidden, when it is a picture).
    pub fn section(&self) -> String {
        format!("\n[board_assets]\n\nchunk_size={:?}\nchunk_range={:?}\nimpostor_px={:?}\n", self.chunk_size, self.chunk_range, self.impostor_px)
    }

    pub fn describe(&self) -> Value {
        json!({"target": self.name, "max_texture": self.max_texture, "texture_format": self.texture_format,
            "chunk_size": self.chunk_size, "chunk_range": self.chunk_range, "impostor_px": self.impostor_px})
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn targets_have_numbers_and_arguments_change_them() {
        assert_eq!(named("pi5").unwrap().texture_format, "etc2_astc");
        assert!(named("amiga").is_none());
        let one = Target::from(&json!({"target": "steam-deck", "chunk_range": 5000.0}), "pi5").unwrap();
        assert_eq!((one.name, one.chunk_range, one.chunk_size), ("steam-deck", 5000.0, 1024.0));
        assert!(Target::from(&json!({"chunk_size": 1.0}), "pi5").is_err());
        assert_eq!(Target::from(&json!({}), "pi5").unwrap().name, "pi5");
        assert_eq!(Target::from(&json!({"texture_format": "none"}), "pi5").unwrap().texture_format, "none");
        assert!(Target::from(&json!({"texture_format": "pvrtc"}), "pi5").is_err());
    }

    #[test]
    fn settings_are_written() {
        let one = named("pi5").unwrap();
        assert!(one.rendering().contains("import_etc2_astc=true") );
        assert!(one.section().contains("chunk_size=1024.0") && one.section().contains("chunk_range=0.0"));
    }
}
