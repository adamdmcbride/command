use super::*;
use std::{collections::BTreeMap, process::Command};

const TABLE: &str = include_str!("../providers.tsv");
const LD: &str = "ld-linux-aarch64.so.1";

fn providers() -> impl Iterator<Item = (&'static str, &'static str, &'static str)> {
    TABLE.lines().map(|line| {
        let mut fields = line.split('\t');
        (
            fields.next().unwrap(),
            fields.next().unwrap().strip_prefix('/').unwrap(),
            fields.next().unwrap(),
        )
    })
}

pub fn display_source(reference: &Path) -> PathBuf {
    reference.join(providers().find(|p| p.0 == DISPLAY).unwrap().1)
}

#[derive(Default)]
struct Symbols {
    needed: BTreeSet<String>,
    imports: BTreeSet<String>,
    exports: BTreeSet<String>,
}

fn inspect(path: &Path, soname: &str) -> Result<Symbols> {
    let tool = if cfg!(target_os = "macos") {
        "/opt/homebrew/opt/llvm/bin/llvm-readelf"
    } else {
        "/usr/bin/readelf"
    };
    let output = Command::new(tool)
        .env_clear()
        .env("LC_ALL", "C")
        .args(["-W", "-d", "--dyn-syms"])
        .arg(path)
        .output()?;
    ensure(
        output.status.success() && output.stderr.is_empty(),
        format!(
            "ELF diagnostics for {soname}: {}",
            String::from_utf8_lossy(&output.stderr)
        ),
    )?;
    parse(&String::from_utf8(output.stdout)?, soname)
}

fn parse(table: &str, soname: &str) -> Result<Symbols> {
    let mut s = Symbols::default();
    let mut names = Vec::new();
    let mut count = None;
    let mut index = 0;
    for line in table.lines() {
        let fields: Vec<_> = line.split_whitespace().collect();
        match fields.get(1).copied() {
            Some(
                "(RPATH)" | "(RUNPATH)" | "(FILTER)" | "(AUXILIARY)" | "(AUDIT)" | "(DEPAUDIT)",
            ) => return Err("unexpected loader directive".into()),
            Some(tag @ ("(SONAME)" | "(NEEDED)")) => {
                let name = line
                    .split_once('[')
                    .and_then(|(_, v)| v.strip_suffix(']'))
                    .ok_or("dynamic name")?;
                if tag == "(SONAME)" {
                    names.push(name)
                } else {
                    ensure(s.needed.insert(name.to_owned()), "duplicate dependency")?
                }
            }
            _ => {}
        }
        if line.starts_with("Symbol table '.dynsym' contains ") {
            ensure(count.is_none(), "multiple symbol tables")?;
            count = Some(fields.get(4).ok_or("symbol count")?.parse::<usize>()?);
        } else if count.is_some() && fields.first() == Some(&"Num:") && index == 0 {
            continue;
        } else if count.is_some() && !fields.is_empty() {
            ensure(
                fields.len() >= 7 && fields[0] == format!("{index}:"),
                "incomplete dynamic symbols",
            )?;
            index += 1;
            if !matches!(fields[4], "GLOBAL" | "WEAK" | "UNIQUE") {
                continue;
            }
            let name = *fields.get(7).ok_or("unnamed dynamic symbol")?;
            if fields[6] == "UND" {
                if fields[4] != "WEAK" {
                    s.imports.insert(name.to_string());
                }
            } else if matches!(fields[5], "DEFAULT" | "PROTECTED") {
                s.exports.insert(name.replace("@@", "@"));
                if let Some((base, _)) = name.split_once("@@") {
                    s.exports.insert(base.to_string());
                }
            }
        }
    }
    ensure(
        names == [soname] && count == Some(index) && index > 0,
        format!("invalid SONAME or symbol count {soname}"),
    )?;
    Ok(s)
}

pub fn closure(root: &Path, reference: &Path, installed: bool) -> Result<()> {
    let mut libs = BTreeMap::new();
    for (name, file, digest) in providers() {
        let source = reference.join(file);
        pinned(&source, digest)?;
        let path = if name == DISPLAY && installed {
            root.join(PRIVATE)
        } else {
            if name != DISPLAY {
                let alias = reference.join("usr/lib").join(name);
                if alias != source {
                    ensure(
                        alias.read_link()? == Path::new(source.file_name().unwrap())
                            && alias.canonicalize()? == source,
                        format!("provider link {name}"),
                    )?;
                }
            }
            source
        };
        if name == DISPLAY && installed {
            pinned(&path, digest)?;
        }
        let info = inspect(&path, name)?;
        pinned(&path, digest)?;
        ensure(libs.insert(name, info).is_none(), "duplicate pin")?;
    }
    ensure(libs.len() == 26, "provider count")?;
    let driver = inspect(&root.join(LIB), "libvulkan_broadcom.so")?;
    ensure(
        driver.needed.contains(DISPLAY) && driver.needed.contains("libexpat.so.1"),
        "driver dependencies",
    )?;
    for symbol in driver.imports.iter().filter(|n| n.starts_with("XML_")) {
        ensure(
            libs["libexpat.so.1"].exports.contains(symbol),
            format!("Expat missing {symbol}"),
        )?;
        ensure(
            libs.iter()
                .all(|(n, v)| *n == "libexpat.so.1" || !v.exports.contains(symbol)),
            "ambiguous Expat export",
        )?;
    }
    resolve(driver, libs)
}

fn resolve(mut driver: Symbols, mut libs: BTreeMap<&str, Symbols>) -> Result<()> {
    let mut seen = BTreeSet::new();
    while let Some(name) = driver.needed.pop_first() {
        if !seen.insert(name.clone()) {
            continue;
        }
        let lib = libs
            .remove(name.as_str())
            .ok_or_else(|| format!("unapproved dependency {name}"))?;
        driver.needed.extend(lib.needed);
        driver.imports.extend(lib.imports);
        driver.exports.extend(lib.exports);
    }
    ensure(libs.is_empty(), "unused provider pins")?;
    if let Some(missing) = driver.imports.difference(&driver.exports).next() {
        return Err(format!("unresolved {missing}").into());
    }
    Ok(())
}

// Only run inside a trusted, isolated target-compatible Linux builder.
pub fn loader(root: &Path, reference: &Path) -> Result<()> {
    ensure(
        cfg!(all(
            target_os = "linux",
            target_arch = "aarch64",
            target_env = "gnu"
        )),
        "native arm64 glibc builder required",
    )?;
    let system = reference.join("usr/lib");
    let search = env::join_paths([root.join("lib"), system.clone()])?;
    let result = Command::new(system.join(LD))
        .env_clear()
        .env("LC_ALL", "C")
        .env("LD_TRACE_LOADED_OBJECTS", "1")
        .env("LD_WARN", "1")
        .env("LD_BIND_NOW", "1")
        .arg("--inhibit-cache")
        .arg("--library-path")
        .arg(search)
        .arg(root.join(LIB))
        .output()?;
    ensure(
        result.status.success() && result.stderr.is_empty(),
        format!(
            "loader {} {}",
            result.status,
            String::from_utf8_lossy(&result.stderr)
        ),
    )?;
    mappings(&String::from_utf8(result.stdout)?, root, reference)
}

pub(super) fn mappings(text: &str, root: &Path, reference: &Path) -> Result<()> {
    let mut expected: BTreeMap<_, _> = providers()
        .map(|(name, _, _)| {
            (
                name,
                if name == DISPLAY {
                    root.join(PRIVATE)
                } else {
                    reference.join("usr/lib").join(name)
                },
            )
        })
        .collect();
    let mut vdso = false;
    for line in text.lines() {
        let (row, address) = line
            .trim()
            .rsplit_once(" (0x")
            .ok_or("unexpected loader output")?;
        ensure(
            u64::from_str_radix(address.strip_suffix(')').ok_or("address")?, 16)? > 0,
            "null mapping",
        )?;
        if row == "linux-vdso.so.1" && !vdso {
            vdso = true;
            continue;
        }
        let (name, path) = row.split_once(" => ").unwrap_or((LD, row));
        let target = expected
            .remove(name)
            .ok_or_else(|| format!("unexpected or duplicate mapping {name}"))?;
        ensure(
            target.as_os_str() == std::ffi::OsStr::new(path),
            format!("foreign mapping {row}"),
        )?;
    }
    ensure(
        expected.is_empty(),
        format!("missing mappings {:?}", expected.keys()),
    )
}
