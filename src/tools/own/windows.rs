//! `own` on Windows: the same calls as on macOS. Windows has no `openat`, so every folder on the way is looked at before the file is used,
//! and a link (a symbolic link or a junction, both "reparse points") anywhere on the way is refused. This closes links a game left
//! there; it cannot close one put there in the moment between the look and the use, as macOS's O_NOFOLLOW_ANY does. Making a symbolic
//! link on Windows needs Developer Mode or an administrator, and a game that `ces` runs on Windows is a built game, not one being checked.
use std::fs::{File, Metadata, OpenOptions};
use std::io::{Error, ErrorKind, Read, Result, Write};
use std::os::windows::fs::MetadataExt;
use std::path::{Component, Path, PathBuf};
use std::sync::atomic::{AtomicU64, Ordering};

static COUNT: AtomicU64 = AtomicU64::new(0);
const REPARSE_POINT: u32 = 0x400;
const LINK: &str = "a link is on the way to it, which ces does not go through: delete the link";

fn is_link(about: &Metadata) -> bool {
    about.file_type().is_symlink() || about.file_attributes() & REPARSE_POINT != 0
}

/// A whole path with no link in it, up to and with its last part (if that is there).
fn checked(path: &Path) -> Result<()> {
    if !path.is_absolute() || path.components().any(|part| part == Component::ParentDir) {
        return Err(Error::other("not a whole path"));
    }
    let mut on = PathBuf::new();
    for part in path.components() {
        on.push(part);
        if matches!(part, Component::Prefix(_) | Component::RootDir) {
            continue;
        }
        match std::fs::symlink_metadata(&on) {
            Ok(about) if is_link(&about) => return Err(Error::new(ErrorKind::Other, LINK)),
            Ok(_) => {}
            Err(error) if error.kind() == ErrorKind::NotFound => return Ok(()),
            Err(error) => return Err(error),
        }
    }
    Ok(())
}

fn told<T>(path: &Path, result: Result<T>) -> std::result::Result<T, String> {
    result.map_err(|error| format!("{}: {error}", path.display()))
}

/// A file to read.
pub fn file(path: &Path) -> Result<File> {
    // (the error names the path, as macOS's does through `told`)
    let named = |error: Error| Error::new(error.kind(), format!("{}: {error}", path.display()));
    checked(path).map_err(named)?;
    let file = File::open(path).map_err(named)?;
    if file.metadata().map_err(named)?.is_file() { Ok(file) } else { Err(named(Error::other("not a file"))) }
}

pub fn read(path: &Path) -> Result<Vec<u8>> {
    let mut all = Vec::new();
    file(path)?.read_to_end(&mut all)?;
    Ok(all)
}

pub fn read_text(path: &Path) -> Result<String> {
    String::from_utf8(read(path)?).map_err(Error::other)
}

fn folder(path: &Path) -> Result<()> {
    checked(path)?;
    std::fs::create_dir_all(path)?;
    checked(path)
}

pub fn make_folder(path: &Path) -> std::result::Result<(), String> {
    told(path, folder(path))
}

/// A file made if it is not there, to lock.
pub fn lock(path: &Path) -> std::result::Result<File, String> {
    told(path, (|| {
        let up = path.parent().ok_or_else(|| Error::other("not a file's path"))?;
        folder(up)?;
        checked(path)?;
        OpenOptions::new().read(true).write(true).create(true).truncate(false).open(path)
    })())
}

/// Written beside, and put in its place whole.
fn put(path: &Path, fill: impl FnOnce(&mut File) -> Result<()>) -> std::result::Result<(), String> {
    told(path, (|| {
        let (Some(up), Some(_)) = (path.parent(), path.file_name()) else { return Err(Error::other("not a file's path")) };
        folder(up)?;
        checked(path)?;
        let beside = up.join(format!(".ces-{}-{}", std::process::id(), COUNT.fetch_add(1, Ordering::Relaxed)));
        let mut file = OpenOptions::new().write(true).create_new(true).open(&beside)?;
        let done = fill(&mut file).and_then(|()| file.sync_all());
        drop(file);
        // rename replaces what is there (MoveFileEx with MOVEFILE_REPLACE_EXISTING)
        let done = done.and_then(|()| std::fs::rename(&beside, path));
        if done.is_err() {
            let _ = std::fs::remove_file(&beside);
        }
        done
    })())
}

pub fn write(path: &Path, what: impl AsRef<[u8]>) -> std::result::Result<(), String> {
    put(path, |file| file.write_all(what.as_ref()))
}

pub fn copy(from: &Path, to: &Path) -> std::result::Result<(), String> {
    let mut source = told(from, file(from))?;
    put(to, |file| std::io::copy(&mut source, file).map(|_| ()))
}

/// A file or a folder of them, put into a folder with what is there.
pub fn copy_all(from: &Path, to: &Path) -> std::result::Result<(), String> {
    let Ok(names) = list(from) else { return copy(from, to) };
    make_folder(to)?;
    names.into_iter().try_for_each(|name| copy_all(&from.join(&name), &to.join(&name)))
}

/// The names in a folder.
pub fn list(path: &Path) -> Result<Vec<PathBuf>> {
    checked(path)?;
    if !std::fs::symlink_metadata(path)?.is_dir() {
        return Err(Error::other("not a folder"));
    }
    std::fs::read_dir(path)?.map(|entry| entry.map(|entry| PathBuf::from(entry.file_name()))).collect()
}

/// Remove only our own preview pointer, never a directory in its place.
pub(in crate::tools) fn unmark(path: &Path, value: &[u8]) -> std::result::Result<(), String> {
    if read(path).as_deref().ok() != Some(value) {
        return Ok(());
    }
    told(path, std::fs::remove_file(path))
}

/// Deletes a file, or a folder and all in it; of a link, the link.
pub fn remove(path: &Path) -> std::result::Result<(), String> {
    fn clear(path: &Path) -> Result<()> {
        let about = std::fs::symlink_metadata(path)?;
        if is_link(&about) {
            // a link to a folder is removed as a folder, and what it leads to stays
            return if about.is_dir() { std::fs::remove_dir(path) } else { std::fs::remove_file(path) };
        }
        if about.is_dir() {
            for entry in std::fs::read_dir(path)? {
                clear(&entry?.path())?;
            }
            return std::fs::remove_dir(path);
        }
        std::fs::remove_file(path)
    }
    let up = path.parent().unwrap_or(path);
    let done = checked(up).and_then(|()| clear(path));
    told(path, done.or_else(|error| if error.kind() == ErrorKind::NotFound { Ok(()) } else { Err(error) }))
}

/// A folder of ces's own, out of a game's reach, for what other programs make: gone when this is.
pub struct Bench(PathBuf);

impl Bench {
    /// Switch a whole world at once. On Windows the old one moves aside first, then the new one in; the old one is cleaned up on drop.
    pub(in crate::tools) fn publish(&self, to: &Path, replacing: bool) -> std::result::Result<(), String> {
        told(to, (|| {
            checked(&self.0)?;
            checked(to)?;
            if !replacing {
                if std::fs::symlink_metadata(to).is_ok() {
                    return Err(Error::new(ErrorKind::AlreadyExists, "already there"));
                }
                return std::fs::rename(&self.0, to);
            }
            let aside = self.0.with_extension("old");
            std::fs::rename(to, &aside)?;
            if let Err(error) = std::fs::rename(&self.0, to) {
                let _ = std::fs::rename(&aside, to);
                return Err(error);
            }
            std::fs::rename(&aside, &self.0)
        })())
    }

    pub fn new() -> std::result::Result<Bench, String> {
        let wrong = |error: Error| format!("no folder to work in: {error}");
        Self::in_folder(&dunce(std::env::temp_dir().canonicalize().map_err(wrong)?))
    }

    pub(in crate::tools) fn in_folder(folder: &Path) -> std::result::Result<Bench, String> {
        let wrong = |error: Error| format!("no folder to work in: {error}");
        let time = std::time::SystemTime::now().duration_since(std::time::UNIX_EPOCH).map_or(0, |time| time.as_nanos());
        let place = folder.join(format!("ces-bench-{}-{time}-{}", std::process::id(), COUNT.fetch_add(1, Ordering::Relaxed)));
        checked(folder).map_err(wrong)?;
        // create_dir, not create_dir_all: never reuse an existing folder
        std::fs::create_dir(&place).map_err(wrong)?;
        Ok(Bench(place))
    }

    pub fn path(&self, name: &str) -> PathBuf {
        self.0.join(name)
    }
}

impl Drop for Bench {
    fn drop(&mut self) {
        let _ = remove(&self.0);
    }
}

/// canonicalize gives `\\?\C:\...`; most programs a path is handed to want `C:\...`.
fn dunce(path: PathBuf) -> PathBuf {
    match path.to_str().and_then(|text| text.strip_prefix(r"\\?\")) {
        Some(rest) if !rest.starts_with("UNC") => PathBuf::from(rest),
        _ => path,
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn files_are_written_whole_and_removed() {
        let bench = Bench::new().unwrap();
        let place = bench.path("game/a/b.txt");
        write(&place, "one").unwrap();
        write(&place, "two").unwrap();
        assert_eq!(read_text(&place).unwrap(), "two");
        copy_all(&bench.path("game"), &bench.path("copy")).unwrap();
        assert_eq!(read_text(&bench.path("copy/a/b.txt")).unwrap(), "two");
        assert_eq!(list(&bench.path("copy")).unwrap(), [PathBuf::from("a")]);
        remove(&bench.path("game")).unwrap();
        assert!(!bench.path("game").exists());
        assert!(read(Path::new("relative.txt")).is_err());
    }

    #[test]
    fn a_junction_is_not_gone_through() {
        let bench = Bench::new().unwrap();
        let (game, decoy) = (bench.path("game"), bench.path("decoy"));
        write(&decoy.join("b"), "mine").unwrap();
        make_folder(&game).unwrap();
        // a junction needs no privilege, unlike a symbolic link
        let made = std::process::Command::new("cmd").args(["/c", "mklink", "/J"]).arg(game.join("out")).arg(&decoy).output();
        if !made.is_ok_and(|done| done.status.success()) {
            return;
        }
        assert!(read(&game.join("out/b")).is_err() && write(&game.join("out/b"), "theirs").is_err() && list(&game.join("out")).is_err());
        remove(&game).unwrap();
        assert_eq!(read_text(&decoy.join("b")).unwrap(), "mine");
    }
}
