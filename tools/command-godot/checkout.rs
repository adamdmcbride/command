// Recreate the exact shallow Godot checkout from a public Studio Git clone.
// Run from its root. No network access or private Git objects are needed.
use std::{
    env, fs,
    io::{self, Write},
    path::Path,
    process::{Command, Stdio},
};

fn git(root: &Path, args: &[&str], input: &[u8]) -> io::Result<String> {
    let mut child = Command::new("git")
        .current_dir(root)
        .args(args)
        .stdin(Stdio::piped())
        .stdout(Stdio::piped())
        .spawn()?;
    child.stdin.take().unwrap().write_all(input)?;
    let output = child.wait_with_output()?;
    if !output.status.success() {
        return Err(io::Error::other(format!("git {args:?} failed")));
    }
    Ok(String::from_utf8_lossy(&output.stdout).trim().to_owned())
}

fn main() -> io::Result<()> {
    let args: Vec<_> = env::args_os().skip(1).collect();
    let [dest] = args.as_slice() else {
        return Err(io::Error::other("usage: checkout NEW_DIRECTORY"));
    };
    let root = env::current_dir()?;
    let pin = include_str!("GodotRevision").trim();
    let commit = include_bytes!("GodotCommit");
    let tree = git(&root, &["rev-parse", "HEAD:godot-engine"], &[])?;
    if !commit.starts_with(format!("tree {tree}\n").as_bytes())
        || git(&root, &["hash-object", "-t", "commit", "--stdin"], commit)? != pin
    {
        return Err(io::Error::other(
            "snapshot, commit and GodotRevision disagree",
        ));
    }
    let dir = Path::new(dest);
    fs::create_dir(dir)?;
    git(dir, &["init", "-q"], &[])?;
    let mut pack = Command::new("git")
        .args(["pack-objects", "--revs", "--stdout", "--quiet"])
        .stdin(Stdio::piped())
        .stdout(Stdio::piped())
        .spawn()?;
    writeln!(pack.stdin.take().unwrap(), "{tree}")?;
    let unpack = Command::new("git")
        .current_dir(dir)
        .args(["index-pack", "--stdin"])
        .stdin(pack.stdout.take().unwrap())
        .stdout(Stdio::null())
        .status()?;
    if !pack.wait()?.success() || !unpack.success() {
        return Err(io::Error::other("Godot source transfer failed"));
    }
    if git(
        dir,
        &["hash-object", "-w", "-t", "commit", "--stdin"],
        commit,
    )? != pin
    {
        return Err(io::Error::other("unexpected Godot commit"));
    }
    fs::write(dir.join(".git/shallow"), format!("{pin}\n"))?;
    git(
        dir,
        &[
            "-c",
            "core.autocrlf=false",
            "checkout",
            "-q",
            "--detach",
            pin,
        ],
        &[],
    )?;
    git(dir, &["diff", "--exit-code", "--quiet", "HEAD"], &[])?;
    println!("Godot {pin} ready in {}", dir.display());
    Ok(())
}
