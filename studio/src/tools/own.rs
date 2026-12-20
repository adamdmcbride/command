//! Every change of files that ces makes is made here, and every reading of a game's. The game may hold links, put there to have ces
//! write, read or delete what they lead to; or a running game may put one there in between: so the system itself is told to go
//! through none, anywhere on the way. (A path of a game's has none to begin with: `list::project` sees to that.)
#[cfg(windows)]
#[path = "own/windows.rs"]
mod windows;
#[cfg(windows)]
pub use windows::*;
#[cfg(unix)]
pub use unix::*;

/// A path with every link and `..` resolved, as canonicalize gives it; on Windows without the `\\?\` it puts in front, which Windows
/// itself refuses in places (a program's starting folder) and other programs do not expect.
pub trait Real {
    fn real(&self) -> std::io::Result<std::path::PathBuf>;
}

impl Real for std::path::Path {
    fn real(&self) -> std::io::Result<std::path::PathBuf> {
        let path = self.canonicalize()?;
        #[cfg(windows)]
        if let Some(rest) = path.to_str().and_then(|text| text.strip_prefix(r"\\?\")).filter(|rest| !rest.starts_with("UNC")) {
            return Ok(std::path::PathBuf::from(rest));
        }
        Ok(path)
    }
}

/// Where programs keep their own data for this person: ~/Library/Application Support on a Mac, %LOCALAPPDATA% on Windows.
pub fn support() -> std::path::PathBuf {
    #[cfg(windows)]
    { std::env::var_os("LOCALAPPDATA").map(std::path::PathBuf::from).unwrap_or_else(std::env::temp_dir) }
    #[cfg(target_os = "linux")]
    {
        std::env::var_os("XDG_DATA_HOME").map(std::path::PathBuf::from)
            .filter(|path| path.is_absolute())
            .unwrap_or_else(|| std::path::PathBuf::from(std::env::var_os("HOME").unwrap_or_default()).join(".local/share"))
    }
    #[cfg(target_os = "macos")]
    { std::path::PathBuf::from(std::env::var_os("HOME").unwrap_or_default()).join("Library/Application Support") }
}

/// May it be run as a program? Unix asks its mode; Windows has none, so any file that is not empty.
pub fn runnable(about: &std::fs::Metadata) -> bool {
    #[cfg(unix)]
    { use std::os::unix::fs::PermissionsExt; about.is_file() && about.len() > 0 && about.permissions().mode() & 0o111 != 0 }
    #[cfg(not(unix))]
    { about.is_file() && about.len() > 0 }
}

/// Mark a file as a program (its mode on Unix; nothing is needed on Windows).
pub fn make_runnable(path: &std::path::Path) -> std::result::Result<(), String> {
    #[cfg(unix)]
    { use std::os::unix::fs::PermissionsExt; std::fs::set_permissions(path, std::fs::Permissions::from_mode(0o755)).map_err(|error| format!("{}: {error}", path.display())) }
    #[cfg(not(unix))]
    { let _ = path; Ok(()) }
}

#[cfg(unix)]
mod unix {
use std::ffi::{CStr, CString};
use std::fs::File;
use std::io::{Error, ErrorKind, Read, Result, Write};
use std::os::fd::{AsRawFd, FromRawFd, IntoRawFd, OwnedFd, RawFd};
use std::os::unix::ffi::OsStrExt;
use std::os::unix::fs::PermissionsExt;
use std::path::{Component, Path, PathBuf};
use std::sync::atomic::{AtomicU64, Ordering};

static COUNT: AtomicU64 = AtomicU64::new(0);

fn worked(number: i32) -> Result<i32> {
    if number >= 0 { Ok(number) } else { Err(Error::last_os_error()) }
}

fn text(name: &[u8]) -> Result<CString> {
    CString::new(name).map_err(Error::other)
}

#[cfg(target_os = "macos")]
fn open(at: RawFd, name: &CStr, how: i32, mode: u32) -> Result<OwnedFd> {
    // Safe: the name outlives the call, and the number is no one else's yet.
    worked(unsafe { libc::openat(at, name.as_ptr(), how | libc::O_NOFOLLOW_ANY | libc::O_CLOEXEC, mode) }).map(|fd| unsafe { OwnedFd::from_raw_fd(fd) })
}

#[cfg(target_os = "linux")]
fn open(at: RawFd, name: &CStr, how: i32, mode: u32) -> Result<OwnedFd> {
    // O_NOFOLLOW alone only covers the last component. Reject links anywhere,
    // including procfs magic links, and fail closed on kernels without openat2.
    let mut options: libc::open_how = unsafe { std::mem::zeroed() };
    options.flags = (how | libc::O_CLOEXEC) as u64;
    options.mode = u64::from(mode);
    options.resolve = libc::RESOLVE_NO_SYMLINKS;
    let fd = unsafe {
        libc::syscall(libc::SYS_openat2, at, name.as_ptr(), &options, std::mem::size_of_val(&options))
    };
    worked(fd as i32).map(|fd| unsafe { OwnedFd::from_raw_fd(fd) })
}

/// A folder; made, and those it is in, if `make`.
fn folder(path: &Path, make: bool) -> Result<OwnedFd> {
    let how = libc::O_RDONLY | libc::O_DIRECTORY;
    match open(libc::AT_FDCWD, &text(path.as_os_str().as_bytes())?, how, 0) {
        Err(error) if make && error.kind() == ErrorKind::NotFound => {
            let (up, name) = parted(path, true)?;
            // Safe: both outlive the call. (If it cannot be made, it cannot be opened.)
            unsafe { libc::mkdirat(up.as_raw_fd(), name.as_ptr(), 0o755) };
            open(up.as_raw_fd(), &name, how, 0)
        }
        other => other,
    }
}

/// The folder a path is in, opened, and its name there.
fn parted(path: &Path, make: bool) -> Result<(OwnedFd, CString)> {
    if !path.is_absolute() || path.components().any(|part| part == Component::ParentDir) {
        return Err(Error::other("not a whole path"));
    }
    let (Some(up), Some(name)) = (path.parent(), path.file_name()) else { return Err(Error::other("not a file's path")) };
    Ok((folder(up, make)?, text(name.as_bytes())?))
}

/// What a mistake is, in words.
fn told<T>(path: &Path, result: Result<T>) -> std::result::Result<T, String> {
    result.map_err(|error| match error.raw_os_error() {
        Some(libc::ELOOP) => format!("{}: a link is on the way to it, which ces does not go through: delete the link", path.display()),
        _ => format!("{}: {error}", path.display()),
    })
}

fn link(up: &OwnedFd, name: &CStr) -> Result<()> {
    let mut about = std::mem::MaybeUninit::<libc::stat>::uninit();
    // Safe: it is filled in, or not looked at.
    let found = unsafe { libc::fstatat(up.as_raw_fd(), name.as_ptr(), about.as_mut_ptr(), libc::AT_SYMLINK_NOFOLLOW) } == 0;
    if found && unsafe { about.assume_init() }.st_mode & libc::S_IFMT == libc::S_IFLNK { Err(Error::from_raw_os_error(libc::ELOOP)) } else { Ok(()) }
}

/// A file to read. Not a pipe either, which would never end.
pub fn file(path: &Path) -> Result<File> {
    let (up, name) = parted(path, false)?;
    let file = File::from(open(up.as_raw_fd(), &name, libc::O_RDONLY | libc::O_NONBLOCK, 0)?);
    if file.metadata()?.is_file() { Ok(file) } else { Err(Error::other("not a file")) }
}

pub fn read(path: &Path) -> Result<Vec<u8>> {
    let mut all = Vec::new();
    file(path)?.read_to_end(&mut all)?;
    Ok(all)
}

pub fn read_text(path: &Path) -> Result<String> {
    String::from_utf8(read(path)?).map_err(Error::other)
}

pub fn make_folder(path: &Path) -> std::result::Result<(), String> {
    told(path, folder(path, true)).map(|_| ())
}

/// A file made if it is not there, to lock.
pub fn lock(path: &Path) -> std::result::Result<File, String> {
    told(path, parted(path, true).and_then(|(up, name)| open(up.as_raw_fd(), &name, libc::O_RDWR | libc::O_CREAT, 0o644)).map(File::from))
}

/// Written beside, and put in its place whole: what is there by another name too (a hard link) stays as it is.
fn put(path: &Path, mode: u32, fill: impl FnOnce(&mut File) -> Result<()>) -> std::result::Result<(), String> {
    told(path, (|| {
        let (up, name) = parted(path, true)?;
        link(&up, &name)?;
        let beside = text(format!(".ces-{}-{}", std::process::id(), COUNT.fetch_add(1, Ordering::Relaxed)).as_bytes())?;
        let mut file = File::from(open(up.as_raw_fd(), &beside, libc::O_WRONLY | libc::O_CREAT | libc::O_EXCL, 0o600)?);
        let done = fill(&mut file).and_then(|()| file.set_permissions(std::fs::Permissions::from_mode(mode)))
            // Safe: all outlive the call.
            .and_then(|()| worked(unsafe { libc::renameat(up.as_raw_fd(), beside.as_ptr(), up.as_raw_fd(), name.as_ptr()) }));
        if done.is_err() {
            unsafe { libc::unlinkat(up.as_raw_fd(), beside.as_ptr(), 0) };
        }
        done.map(|_| ())
    })())
}

pub fn write(path: &Path, what: impl AsRef<[u8]>) -> std::result::Result<(), String> {
    put(path, 0o644, |file| file.write_all(what.as_ref()))
}

pub fn copy(from: &Path, to: &Path) -> std::result::Result<(), String> {
    let mut source = told(from, file(from))?;
    let mode = source.metadata().map_or(0o644, |about| about.permissions().mode() & 0o777);
    put(to, mode, |file| std::io::copy(&mut source, file).map(|_| ()))
}

/// A file or a folder of them, put into a folder with what is there.
pub fn copy_all(from: &Path, to: &Path) -> std::result::Result<(), String> {
    let Ok(names) = list(from) else { return copy(from, to) };
    make_folder(to)?;
    names.into_iter().try_for_each(|name| copy_all(&from.join(&name), &to.join(&name)))
}

fn names(folder: OwnedFd) -> Result<Vec<CString>> {
    // Safe: the folder is the stream's from here on, and each entry is copied before the next is read.
    unsafe {
        let fd = folder.into_raw_fd();
        let stream = libc::fdopendir(fd);
        if stream.is_null() {
            drop(OwnedFd::from_raw_fd(fd));
            return Err(Error::last_os_error());
        }
        let mut found = Vec::new();
        while let Some(entry) = libc::readdir(stream).as_ref() {
            let name = CStr::from_ptr(entry.d_name.as_ptr());
            if name != c"." && name != c".." {
                found.push(name.to_owned());
            }
        }
        libc::closedir(stream);
        Ok(found)
    }
}

/// The names in a folder.
pub fn list(path: &Path) -> Result<Vec<PathBuf>> {
    Ok(names(folder(path, false)?)?.iter().map(|name| PathBuf::from(std::ffi::OsStr::from_bytes(name.to_bytes()))).collect())
}

/// Remove only our own preview pointer, never a directory in its place.
pub(in crate::tools) fn unmark(path: &Path, value: &[u8]) -> std::result::Result<(), String> {
    if read(path).as_deref().ok() != Some(value) {
        return Ok(());
    }
    told(path, parted(path, false).and_then(|(up, name)| {
        // Safe: the directory and name outlive the call.
        worked(unsafe { libc::unlinkat(up.as_raw_fd(), name.as_ptr(), 0) }).map(|_| ())
    }))
}

/// Deletes a file, or a folder and all in it; of a link, the link.
pub fn remove(path: &Path) -> std::result::Result<(), String> {
    fn clear(up: RawFd, name: &CStr) -> Result<()> {
        // Safe: the name outlives the calls.
        if let Ok(inner) = open(up, name, libc::O_RDONLY | libc::O_DIRECTORY, 0) {
            for one in names(inner.try_clone()?)? {
                clear(inner.as_raw_fd(), &one)?;
            }
            return worked(unsafe { libc::unlinkat(up, name.as_ptr(), libc::AT_REMOVEDIR) }).map(|_| ());
        }
        worked(unsafe { libc::unlinkat(up, name.as_ptr(), 0) }).map(|_| ())
    }
    let done = parted(path, false).and_then(|(up, name)| clear(up.as_raw_fd(), &name));
    told(path, done.or_else(|error| if error.kind() == ErrorKind::NotFound { Ok(()) } else { Err(error) }))
}

/// A folder of ces's own, out of a game's reach, for what other programs make: gone when this is.
pub struct Bench(PathBuf);

impl Bench {
    /// Switch a whole world at once. The previous one moves here and is cleaned up on drop.
    pub(in crate::tools) fn publish(&self, to: &Path, replacing: bool) -> std::result::Result<(), String> {
        told(to, (|| {
            let (from, source) = parted(&self.0, false)?;
            let (parent, target) = parted(to, false)?;
            link(&parent, &target)?;
            // Both directories stay open across the rename. No intermediate missing world.
            #[cfg(target_os = "macos")]
            let result = unsafe {
                let flags = if replacing { libc::RENAME_SWAP } else { libc::RENAME_EXCL };
                libc::renameatx_np(from.as_raw_fd(), source.as_ptr(), parent.as_raw_fd(), target.as_ptr(), flags)
            };
            #[cfg(target_os = "linux")]
            let result = unsafe {
                let flags = if replacing { libc::RENAME_EXCHANGE } else { libc::RENAME_NOREPLACE };
                libc::syscall(libc::SYS_renameat2, from.as_raw_fd(), source.as_ptr(),
                              parent.as_raw_fd(), target.as_ptr(), flags) as i32
            };
            worked(result).map(|_| ())
        })())
    }

    pub fn new() -> std::result::Result<Bench, String> {
        let wrong = |error: Error| format!("no folder to work in: {error}");
        Self::in_folder(&std::env::temp_dir().canonicalize().map_err(wrong)?)
    }

    pub(in crate::tools) fn in_folder(folder: &Path) -> std::result::Result<Bench, String> {
        let wrong = |error: Error| format!("no folder to work in: {error}");
        let time = std::time::SystemTime::now().duration_since(std::time::UNIX_EPOCH).map_or(0, |time| time.as_nanos());
        let place = folder.join(format!("ces-bench-{}-{time}-{}", std::process::id(), COUNT.fetch_add(1, Ordering::Relaxed)));
        let (parent, name) = parted(&place, false).map_err(wrong)?;
        // The parent stays open, with no symbolic links followed. Never reuse an existing folder.
        worked(unsafe { libc::mkdirat(parent.as_raw_fd(), name.as_ptr(), 0o700) }).map_err(wrong)?;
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

#[cfg(test)]
mod tests {
    use super::*;
    use std::os::unix::fs::symlink;

    #[test]
    fn no_link_is_gone_through() {
        let bench = Bench::new().unwrap();
        let (game, decoy) = (bench.path("game"), bench.path("decoy"));
        write(&decoy.join("a/b"), "mine").unwrap();
        make_folder(&game).unwrap();
        symlink(&decoy, game.join("out")).unwrap();
        symlink(decoy.join("a/b"), game.join("file")).unwrap();
        symlink(decoy.join("new"), game.join("nothing")).unwrap();
        for place in ["out/a/b", "out/a", "out/new", "file", "nothing", "out/new/deep", "../decoy/a/b"] {
            let path = game.join(place);
            assert!(read(&path).is_err() && write(&path, "theirs").is_err() && lock(&path).is_err() && copy(&decoy.join("a/b"), &path).is_err(), "{place}");
            assert!(list(&path).is_err() && copy(&path, &game.join("got")).is_err(), "{place}");
        }
        assert!(remove(&game.join("out/a")).is_err() && make_folder(&game.join("out/deep")).is_err() && copy_all(&game.join("out"), &game.join("got")).is_err());
        // a link is deleted, and not what it leads to: alone, and with the folder it is in
        remove(&game.join("out")).unwrap();
        make_folder(&game.join("sub")).unwrap();
        symlink(&decoy, game.join("sub/out")).unwrap();
        std::fs::hard_link(decoy.join("a/b"), game.join("hard")).unwrap();
        write(&game.join("hard"), "theirs").unwrap();
        remove(&game).unwrap();
        assert!(!game.exists());
        assert_eq!(read_text(&decoy.join("a/b")).unwrap(), "mine");
        assert_eq!(list(&decoy).unwrap(), [PathBuf::from("a")]);
    }

    #[test]
    fn a_link_put_there_meanwhile_is_not_gone_through_either() {
        let bench = Bench::new().unwrap();
        let (place, decoy) = (bench.path("game/home"), bench.path("decoy"));
        write(&decoy.join("b"), "mine").unwrap();
        make_folder(&bench.path("game")).unwrap();
        let end = std::sync::Arc::new(std::sync::atomic::AtomicBool::new(false));
        let swap = { let (place, decoy, end) = (place.clone(), decoy.clone(), end.clone()); std::thread::spawn(move || while !end.load(Ordering::Relaxed) {
            let _ = symlink(&decoy, &place);
            let _ = std::fs::remove_file(&place);
            let _ = std::fs::create_dir(&place);
            let _ = std::fs::remove_dir(&place);
        }) };
        for _ in 0..3000 {
            let _ = write(&place.join("b"), "theirs");
            let _ = write(&place.join("c"), "theirs");
            let _ = remove(&place.join("b"));
            let _ = remove(&place);
        }
        end.store(true, Ordering::Relaxed);
        swap.join().unwrap();
        assert_eq!(read_text(&decoy.join("b")).unwrap(), "mine");
        assert_eq!(list(&decoy).unwrap().len(), 1);
    }

    /// So that no tool goes round this.
    #[test]
    fn files_are_changed_here_only() {
        for entry in std::fs::read_dir("src/tools").unwrap().flatten().filter(|entry| entry.file_name() != "own.rs") {
            let text = std::fs::read_to_string(entry.path()).unwrap_or_default();
            let text = text.split("#[cfg(test)]\nmod tests").next().unwrap();
            for (number, line) in text.lines().enumerate().filter(|(_, line)| !line.contains("// not a game's")) {
                for way in ["fs::write", "fs::copy", "fs::rename", "fs::remove", "fs::create", "fs::read(", "fs::read_to", "fs::hard_link", "File::", "OpenOptions", "DirBuilder"] {
                    assert!(!line.contains(way), "{}:{}: {line}", entry.path().display(), number + 1);
                }
            }
        }
    }
}
}
