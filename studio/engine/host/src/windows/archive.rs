//! Walk LLVM COFF and thin archives one member at a time. Comparing just names
//! loses payload changes and the multiplicity of repeated basenames.
use super::{regular, require};
use sha2::{Digest, Sha256};
use std::{
    fs::File,
    io::{self, BufRead, BufReader, Read},
    path::{Component, Path},
};

type Members = Vec<(String, String)>;

fn decimal(bytes: &[u8]) -> io::Result<usize> {
    let s = std::str::from_utf8(bytes)
        .map_err(io::Error::other)?
        .trim_end_matches(' ');
    require(s.bytes().all(|b| b.is_ascii_digit()), "invalid ar number")?;
    s.parse().map_err(io::Error::other)
}

fn external(root: &Path, archive: &Path, name: &str, size: usize) -> io::Result<String> {
    let mut file = archive.parent().unwrap().to_owned();
    for c in Path::new(name).components() {
        match c {
            Component::Normal(part) => {
                file.push(part);
                require(!file.symlink_metadata()?.is_symlink(), "linked thin input")?;
            }
            Component::ParentDir if file != root && file.starts_with(root) => {
                file.pop();
            }
            _ => return Err(io::Error::other("unexpected thin path")),
        }
    }
    regular(&file)?;
    require(
        file.canonicalize()? == file
            && file.starts_with(root)
            && file.metadata()?.len() == size as u64,
        "thin member outside objects or wrong length",
    )?;
    let mut head = [0u8; 2];
    File::open(&file)?.read_exact(&mut head)?;
    require(head == [0x64, 0x86], "not a Windows x64 object")?;
    crate::sha(&file)
}

pub(super) fn read(path: &Path, root: Option<&Path>) -> io::Result<Members> {
    regular(path)?;
    let mut f = BufReader::new(File::open(path)?);
    let mut magic = [0u8; 8];
    f.read_exact(&mut magic)?;
    let thin = &magic == b"!<thin>\n";
    require(
        &magic == b"!<arch>\n" || thin && root.is_some(),
        "expected LLVM archive",
    )?;
    let mut table: Vec<u8> = Vec::new();
    let mut members = Vec::new();
    while !f.fill_buf()?.is_empty() {
        let mut h = [0u8; 60];
        f.read_exact(&mut h)?;
        let size = decimal(&h[48..58])?;
        require(
            &h[58..] == b"\x60\n" && size <= 128 << 20,
            "bad archive header",
        )?;
        let raw = std::str::from_utf8(&h[..16])
            .map_err(io::Error::other)?
            .trim_end_matches(' ');
        let special = matches!(raw, "/" | "/SYM64/" | "//" | "/<ECSYMBOLS>/");
        let mut data = Vec::new();
        if !thin || special {
            data.resize(size, 0);
            f.read_exact(&mut data)?;
            if size % 2 != 0 {
                let mut padding = [0u8; 1];
                f.read_exact(&mut padding)?;
                require(padding == [b'\n'], "invalid archive padding")?;
            }
        }
        if special {
            if raw == "//" {
                require(table.is_empty() && !data.is_empty(), "invalid name table")?;
                table = data;
            }
            continue;
        }
        let name = if let Some(n) = raw.strip_prefix('/') {
            let off = decimal(n.as_bytes())?;
            require(
                off < table.len() && (off == 0 || matches!(table[off - 1], b'\n' | 0)),
                "bad name offset",
            )?;
            let end = table[off..]
                .iter()
                .position(|b| matches!(b, b'\n' | 0))
                .ok_or_else(|| io::Error::other("unterminated archive name"))?;
            std::str::from_utf8(&table[off..off + end]).map_err(io::Error::other)?
        } else {
            raw
        };
        let name = name.trim_end_matches('/').replace('\\', "/");
        require(
            name.ends_with(".o")
                && !name.contains([':', '\0'])
                && !name.starts_with('/')
                && size > 0,
            "unexpected archive member",
        )?;
        let digest = if thin {
            external(root.unwrap(), path, &name, size)?
        } else {
            format!("{:x}", Sha256::digest(&data))
        };
        members.push((name, digest));
    }
    require(!members.is_empty(), "empty archive")?;
    Ok(members)
}

pub(super) fn expand(bin: &Path, paths: &[String]) -> io::Result<Members> {
    let root = bin.join("obj").canonicalize()?;
    require(
        root == bin.canonicalize()?.join("obj"),
        "linked object directory",
    )?;
    let mut expected = Vec::new();
    for rel in paths {
        let file = bin.join(rel.strip_prefix("bin/").unwrap());
        regular(&file)?;
        let canonical = file.canonicalize()?;
        require(
            canonical == bin.canonicalize()?.join(rel.strip_prefix("bin/").unwrap()),
            "linked object",
        )?;
        if file.extension().unwrap() == "a" {
            expected.extend(read(&canonical, Some(&root))?);
        } else {
            let mut head = [0u8; 2];
            File::open(&file)?.read_exact(&mut head)?;
            require(head == [0x64, 0x86], "not an x64 input")?;
            if rel != super::objects::RESOURCE {
                expected.push((
                    file.file_name().unwrap().to_str().unwrap().to_owned(),
                    crate::sha(&file)?,
                ));
            }
        }
    }
    require(
        expected.iter().any(|(n, _)| n.contains("voxel")),
        "missing voxel objects",
    )?;
    Ok(expected)
}

#[cfg(test)]
mod tests {
    use super::*;
    use std::fs;

    fn row(name: &str, size: usize) -> String {
        format!("{name:<16}{:32}{size:<10}\x60\n", "")
    }
    #[test]
    fn bodies_order_boundaries_and_thin_root() {
        let d = std::env::temp_dir()
            .canonicalize()
            .unwrap()
            .join(format!("ar-{}", std::process::id()));
        fs::create_dir(&d).unwrap();
        let f = d.join("file.a");
        let a = row("same.o/", 2);
        let regular = format!("!<arch>\n{a}01{a}02");
        fs::write(&f, &regular).unwrap();
        let rows = read(&f, None).unwrap();
        assert_eq!(rows.len(), 2);
        assert_ne!(rows[0].1, rows[1].1);
        fs::write(&f, format!("!<arch>\n{a}02{a}01")).unwrap();
        assert_ne!(rows, read(&f, None).unwrap());
        fs::write(&f, &regular[..regular.len() - 1]).unwrap();
        assert!(read(&f, None).is_err());
        fs::write(d.join("x.o"), [0x64, 0x86]).unwrap();
        let thin = format!("!<thin>\n{}x.o/\n\n{}", row("//", 5), row("/0", 2));
        fs::write(&f, &thin).unwrap();
        assert!(read(&f, None).is_err());
        assert_eq!(read(&f, Some(&d)).unwrap()[0].0, "x.o");
        for bad in [
            thin.replace("/0", "/1"),
            thin.replace(&row("/0", 2), &row("/0", 3)),
            format!("!<thin>\n{}", row("../x.o/", 2)),
        ] {
            fs::write(&f, bad).unwrap();
            assert!(read(&f, Some(&d)).is_err());
        }
        fs::remove_dir_all(d).unwrap();
    }
}
