// Run on the build host before staging an unsigned x64 LLVM-MinGW program.
// The import directory is authoritative. An EXE name in the export table
// describes this program and is not an imported library.
#[cfg(not(target_pointer_width = "64"))]
compile_error!("check_windows_imports requires a 64-bit build host");

use std::io::Read;
type Result<T> = std::result::Result<T, &'static str>;
const LIMIT: usize = 256 * 1024 * 1024;

fn field<const N: usize>(b: &[u8], p: usize) -> Result<[u8; N]> {
    b.get(p..)
        .and_then(|s| s.get(..N))
        .ok_or("truncated PE")?
        .try_into()
        .map_err(|_| "field size")
}
fn word(b: &[u8], p: usize) -> Result<usize> {
    Ok(u16::from_le_bytes(field(b, p)?) as usize)
}
fn dword(b: &[u8], p: usize) -> Result<usize> {
    Ok(u32::from_le_bytes(field(b, p)?) as usize)
}

/// Strict linker profile. An unexpected layout requires review.
fn imports(image: &[u8]) -> Result<Vec<String>> {
    if image.len() > LIMIT || !image.starts_with(b"MZ") {
        return Err("bad DOS header");
    }
    let offset = dword(image, 60)?;
    let pe = image.get(offset..).ok_or("PE offset")?;
    let n = word(pe, 6)?;
    if offset < 64
        || !pe.starts_with(b"PE\0\0")
        || word(pe, 4)? != 0x8664
        || !(1..=96).contains(&n)
        || word(pe, 20)? != 240
        || word(pe, 22)? & 0x2002 != 2
        || word(pe, 24)? != 0x20b
    {
        return Err("expected AMD64 PE32+ executable");
    }
    let opt = &pe[24..];
    let headers = dword(opt, 60)?;
    if headers < offset + 264 + n * 40 || headers > image.len() || dword(opt, 108)? != 16 {
        return Err("invalid headers");
    }
    // Security (post-sign), bound and delay imports are outside this profile.
    for i in [4, 11, 13] {
        if field::<8>(opt, 112 + i * 8)? != [0; 8] {
            return Err("unsupported directory");
        }
    }
    let mut sections = Vec::new();
    let mut raw_end = headers;
    let mut va_end = headers;
    for s in opt[240..240 + n * 40].chunks_exact(40) {
        let (va, size) = (dword(s, 12)?, dword(s, 8)?);
        let (raw, len) = (dword(s, 20)?, dword(s, 16)?);
        if va < va_end {
            return Err("ambiguous section");
        }
        va_end = va.checked_add(size.max(len)).ok_or("section overflow")?;
        if va_end > dword(opt, 56)? {
            return Err("section outside image");
        }
        if len == 0 {
            continue;
        }
        raw_end = if raw >= raw_end {
            raw.checked_add(len).ok_or("raw overflow")?
        } else {
            return Err("overlapping raw data");
        };
        let data = image.get(raw..raw_end).ok_or("truncated section")?;
        sections.push((va, &data[..size.min(len)]));
    }
    // The unstripped helper also has a COFF symbol and string table.
    let (symbols, count) = (dword(pe, 12)?, dword(pe, 16)?);
    if symbols != 0 {
        if symbols < raw_end {
            return Err("symbol overlap");
        }
        let strings = count
            .checked_mul(18)
            .and_then(|v| symbols.checked_add(v))
            .ok_or("symbol overflow")?;
        let size = dword(image, strings)?;
        let end = strings.checked_add(size).ok_or("string table overflow")?;
        let pad = image.get(end..).ok_or("truncated string table")?;
        if size < 4
            || dword(opt, 36)? != 512
            || pad.len() >= 512
            || !image.len().is_multiple_of(512)
            || pad.iter().any(|&b| b != 0)
        {
            return Err("string table or padding");
        }
    } else if count != 0 || raw_end != image.len() {
        return Err("unexpected file extent");
    }

    let rva = |addr: usize| {
        sections
            .iter()
            .find_map(|&(base, data)| data.get(addr.checked_sub(base)?..))
            .ok_or("unmapped RVA")
    };
    let size = dword(opt, 124)?;
    if !(40..=20 * 1025).contains(&size) || !size.is_multiple_of(20) {
        return Err("import directory size");
    }
    let table = rva(dword(opt, 120)?)?
        .get(..size)
        .ok_or("truncated imports")?;
    if table[size - 20..] != [0; 20] {
        return Err("missing import sentinel");
    }
    let mut names = Vec::new();
    let mut symbols_left = 65_536;
    for row in table[..size - 20].chunks_exact(20) {
        if dword(row, 4)? != 0 {
            return Err("bound import descriptor");
        }
        // Before binding, the address table mirrors the lookup table,
        // including the terminating zero. Check both through the last entry.
        let lookup = rva(dword(row, 0)?)?;
        let addresses = rva(dword(row, 16)?)?;
        for at in (0..).step_by(8) {
            let entry = field::<8>(lookup, at)?;
            if entry != field::<8>(addresses, at)? {
                return Err("import address and lookup tables differ");
            }
            let value = u64::from_le_bytes(entry);
            if value == 0 {
                if at == 0 {
                    return Err("empty import table");
                }
                break;
            }
            if symbols_left == 0 {
                return Err("excessive import entries");
            }
            symbols_left -= 1;
            if value >> 63 != 0 {
                if value & 0x7fff_ffff_ffff_0000 != 0 {
                    return Err("invalid ordinal");
                }
                continue;
            }
            let pointer = u32::try_from(value).map_err(|_| "invalid symbol pointer")?;
            let symbol = rva(pointer as usize)?
                .get(2..)
                .ok_or("missing import hint")?;
            if !matches!(symbol.iter().take(4096).position(|&b| b == 0), Some(1..)) {
                return Err("empty or unterminated import symbol");
            }
        }
        let data = rva(dword(row, 12)?)?;
        let end = data
            .iter()
            .take(256)
            .position(|&c| c == 0)
            .ok_or("unterminated DLL name")?;
        let name = std::str::from_utf8(&data[..end])
            .map_err(|_| "DLL encoding")?
            .to_ascii_lowercase();
        if name.len() <= 4
            || !name.ends_with(".dll")
            || !name
                .bytes()
                .all(|c| c.is_ascii_alphanumeric() || b"_.+-".contains(&c))
        {
            return Err("invalid DLL basename");
        }
        if ["libc++", "libunwind", "libwinpthread", "libstdc", "libgcc"]
            .iter()
            .any(|prefix| name.starts_with(*prefix))
        {
            return Err("compiler runtime dependency");
        }
        names.push(name);
    }
    Ok(names)
}

fn read(path: &std::path::Path) -> Result<Vec<String>> {
    if !path.symlink_metadata().is_ok_and(|m| m.is_file()) {
        return Err("expected a regular PE file");
    }
    let f = std::fs::File::open(path).map_err(|_| "cannot open PE")?;
    let meta = f.metadata().map_err(|_| "cannot stat PE")?;
    if !meta.is_file() || meta.len() > LIMIT as u64 {
        return Err("invalid PE input");
    }
    let mut data = Vec::with_capacity(meta.len() as usize);
    f.take(meta.len() + 1)
        .read_to_end(&mut data)
        .map_err(|_| "PE read failed")?;
    if data.len() as u64 != meta.len() {
        return Err("changed length");
    }
    imports(&data)
}

#[cfg(not(test))]
fn main() -> Result<()> {
    let mut args = std::env::args_os().skip(1);
    let path = args.next().ok_or("expected one executable")?;
    if args.next().is_some() {
        return Err("expected one executable");
    }
    let names = read(path.as_ref())?;
    println!(
        "{} imports checked in {}",
        names.len(),
        std::path::Path::new(&path).display()
    );
    Ok(())
}

#[cfg(test)]
mod tests {
    use super::*;
    const OPT: usize = 128 + 24;
    fn put(b: &mut [u8], p: usize, n: u32) {
        b[p..p + 4].copy_from_slice(&n.to_le_bytes());
    }

    // A single file-backed section containing two imports and an export name.
    fn fixture(second: &str) -> Vec<u8> {
        let mut b = vec![0; 1024];
        b[..2].copy_from_slice(b"MZ");
        put(&mut b, 60, 128);
        b[128..132].copy_from_slice(b"PE\0\0");
        put(&mut b, 132, 0x0001_8664);
        put(&mut b, 148, 0x0022_00f0);
        for (p, n) in [
            (0, 0x20b),
            (36, 512),
            (56, 8192),
            (60, 512),
            (108, 16),
            (112, 0x1100),
            (116, 40),
            (120, 4096),
            (124, 60),
            (248, 512),
            (252, 4096),
            (256, 512),
            (260, 512),
        ] {
            put(&mut b, OPT + p, n);
        }
        for (p, name) in [(512, 0x1080), (532, 0x10a0)] {
            put(&mut b, p, 0x1040);
            put(&mut b, p + 12, name);
            put(&mut b, p + 16, 0x1050);
        }
        put(&mut b, 576, 0x1060);
        put(&mut b, 592, 0x1060);
        b[610..617].copy_from_slice(b"Example");
        b[640..652].copy_from_slice(b"KERNEL32.dll");
        b[672..672 + second.len()].copy_from_slice(second.as_bytes());
        put(&mut b, 768 + 12, 0x1130);
        b[816..824].copy_from_slice(b"game.exe");
        b
    }

    #[test]
    fn export_is_not_an_import() {
        assert_eq!(
            imports(&fixture("USER32.DLL")).unwrap(),
            vec!["kernel32.dll", "user32.dll"]
        );
    }

    #[test]
    fn refusal_even_after_a_good_record() {
        for bad in [
            "",
            "bad",
            "C:/libgcc.dll",
            "dir\\other.dll",
            "LIBC++.dll",
            "LIBUNWIND.dll",
            "libwinpthread-1.dll",
            "libstdc++-6.dll",
            "libgcc_s_seh-1.dll",
            "LiBgCc.dll",
            "\tother.dll",
        ] {
            assert!(imports(&fixture(bad)).is_err(), "{bad:?}");
        }
    }

    #[test]
    fn malformed_or_partial() {
        let b = fixture("user32.dll");
        for n in 0..b.len() {
            assert!(imports(&b[..n]).is_err());
        }
        for (p, value) in [
            (132, 0x0001_aa64),
            (OPT, 0x10b),
            (OPT + 120, 0),
            (OPT + 124, 0),
            (OPT + 124, 20),
            (OPT + 124, 59),
            (OPT + 216, 4096),
            (544, u32::MAX),
            (552, 1),
            (532, 0),
        ] {
            let mut changed = b.clone();
            put(&mut changed, p, value);
            assert!(imports(&changed).is_err(), "{p} {value}");
        }
        let mut changed = b;
        put(&mut changed, 544, 0x11ff);
        changed[1023] = b'x';
        assert!(imports(&changed).is_err());
    }

    #[test]
    fn reject_incomplete_symbol_tables() {
        let mut bound = fixture("USER32.dll");
        put(&mut bound, 516, 1);
        assert!(imports(&bound).is_err());
        for (lookup, address) in [
            (0x7fff_ffff, 0x7fff_ffff),
            (0x1060, 0x1080),
            (0x11fe, 0x11fe),
            (0x1070, 0x1070),
        ] {
            let mut bad = fixture("USER32.dll");
            put(&mut bad, 576, lookup);
            put(&mut bad, 592, address);
            assert!(imports(&bad).is_err(), "{lookup:x}, {address:x}");
        }
        let mut bad = fixture("USER32.dll");
        put(&mut bad, 600, 0x1060);
        assert!(imports(&bad).is_err());
        let mut ordinal = fixture("USER32.dll");
        for base in [576, 592] {
            put(&mut ordinal, base, 1);
            put(&mut ordinal, base + 4, 0x8000_0000);
        }
        assert!(imports(&ordinal).is_ok());
    }

    #[test]
    fn read_rejects_non_files() {
        assert!(read(std::path::Path::new(".")).is_err());
        assert!(read(std::path::Path::new("")).is_err());
    }
}
