// Adapted from the offline 02f study. Inspect the exact buffer we hashed.
use std::collections::BTreeSet;
type R<T> = Result<T, String>;
fn span(b: &[u8], start: usize, n: usize) -> R<&[u8]> {
    b.get(start..start.checked_add(n).ok_or("overflow")?)
        .ok_or("bounds".into())
}
fn num(b: &[u8], p: usize, n: usize) -> R<usize> {
    let mut a = [0; 8];
    a[..n].copy_from_slice(span(b, p, n)?);
    usize::try_from(u64::from_le_bytes(a)).map_err(|_| "range".into())
}
fn name(b: &[u8], p: usize) -> R<&str> {
    let s = b.get(p..).ok_or("offset")?;
    let n = s
        .iter()
        .take(4096)
        .position(|x| *x == 0)
        .ok_or("unterminated")?;
    std::str::from_utf8(&s[..n]).map_err(|_| "string".into())
}
fn imports(b: &[u8]) -> R<BTreeSet<&str>> {
    if span(b, 0, 7)? != b"\x7fELF\x02\x01\x01"
        || span(b, 16, 8)? != [3, 0, 183, 0, 1, 0, 0, 0]
        || num(b, 52, 2)? != 64
        || num(b, 58, 2)? != 64
    {
        return Err("expected AArch64 ELF64 LE shared object".into());
    }
    let sh = span(b, num(b, 40, 8)?, num(b, 60, 2)? * 64)?;
    let section = |t| -> R<&[u8]> {
        let mut it = sh.chunks_exact(64).filter(|s| num(s, 4, 4) == Ok(t));
        let h = it.next().ok_or("missing section")?;
        if it.next().is_some() {
            return Err("duplicate section".into());
        }
        Ok(h)
    };
    let data = |h: &[u8]| span(b, num(h, 24, 8)?, num(h, 32, 8)?);
    let sym = section(11)?;
    let dyns = section(6)?;
    let ver = section(0x6fffffff)?;
    let link = |h: &[u8]| num(h, 40, 4);
    let st = span(sh, link(sym)?.checked_mul(64).ok_or("index")?, 64)?;
    if num(st, 4, 4)? != 3
        || link(sym)? != link(dyns)?
        || sh.chunks_exact(64).nth(link(ver)?) != Some(sym)
    {
        return Err("section links".into());
    }
    let strings = data(st)?;
    let mut expat = vec![];
    let mut so = vec![];
    let mut end = false;
    let dynamic = data(dyns)?;
    let symbols = data(sym)?;
    let versions = data(ver)?;
    // Section names alone do not determine what the Linux loader sees.
    if num(b, 54, 2)? != 56 {
        return Err("program headers".into());
    }
    let ph = span(b, num(b, 32, 8)?, num(b, 56, 2)? * 56)?;
    let mut active = ph.chunks_exact(56).filter(|p| num(p, 0, 4) == Ok(2));
    let pt = active.next().ok_or("missing PT_DYNAMIC")?;
    if active.next().is_some()
        || num(pt, 8, 8)? != num(dyns, 24, 8)?
        || num(pt, 16, 8)? != num(dyns, 16, 8)?
        || num(pt, 32, 8)? != dynamic.len()
    {
        return Err("PT_DYNAMIC disagreement".into());
    }
    let mapped = |addr: usize, size: usize, executable: bool| -> R<usize> {
        let mut matches = ph.chunks_exact(56).filter_map(|p| {
            if num(p, 0, 4).ok()? != 1 || (executable && num(p, 4, 4).ok()? & 1 == 0) {
                return None;
            }
            let delta = addr.checked_sub(num(p, 16, 8).ok()?)?;
            if delta.checked_add(size)? > num(p, 32, 8).ok()? {
                return None;
            }
            num(p, 8, 8).ok()?.checked_add(delta)
        });
        let offset = matches.next().ok_or("unmapped virtual address")?;
        if matches.next().is_some() {
            return Err("ambiguous load range".into());
        }
        span(b, offset, size)?;
        Ok(offset)
    };
    for h in [st, sym, ver, dyns] {
        if mapped(num(h, 16, 8)?, num(h, 32, 8)?, false)? != num(h, 24, 8)? {
            return Err("PT_LOAD disagreement".into());
        }
    }
    let mut required = std::collections::BTreeMap::from([
        (5, num(st, 16, 8)?),
        (6, num(sym, 16, 8)?),
        (10, strings.len()),
        (11, 24),
        (0x6ffffff0, num(ver, 16, 8)?),
    ]);
    if num(sym, 56, 8)? != 24
        || num(dyns, 56, 8)? != 16
        || num(ver, 56, 8)? != 2
        || dynamic.len() % 16 != 0
        || symbols.len() % 24 != 0
        || versions.len() != symbols.len() / 12
    {
        return Err("table sizes".into());
    }
    for e in dynamic.chunks_exact(16) {
        match num(e, 0, 8)? {
            0 => {
                end = true;
                break;
            }
            1 => {
                let dep = name(strings, num(e, 8, 8)?)?;
                if dep.contains("expat") {
                    expat.push(dep)
                }
            }
            tag @ (5 | 6 | 10 | 11 | 0x6ffffff0)
                if required.remove(&tag) != Some(num(e, 8, 8)?) =>
            {
                return Err("dynamic table address".into());
            }
            14 => so.push(name(strings, num(e, 8, 8)?)?),
            _ => (),
        }
    }
    if !end || !required.is_empty() || expat != ["libexpat.so.1"] || so != ["libvulkan_broadcom.so"]
    {
        return Err("dynamic dependencies".into());
    }
    let mut xml = BTreeSet::new();
    let mut entries = 0;
    for (i, s) in symbols.chunks_exact(24).enumerate() {
        let n = name(strings, num(s, 0, 4)?)?;
        let index = num(s, 6, 2)?;
        if n == "vk_icdGetInstanceProcAddr" {
            if s[4..6] != [0x12, 0]
                || !(1..sh.len() / 64).contains(&index)
                || num(versions, i * 2, 2)? != 1
            {
                return Err("ICD binding".into());
            }
            let section = span(sh, index * 64, 64)?;
            let addr = num(s, 8, 8)?;
            let size = num(s, 16, 8)?.max(1);
            let offset = addr
                .checked_sub(num(section, 16, 8)?)
                .ok_or("ICD before section")?;
            if num(section, 4, 4)? != 1
                || num(section, 8, 8)? & 6 != 6
                || offset.checked_add(size).ok_or("ICD overflow")? > num(section, 32, 8)?
                || mapped(addr, size, true)?
                    != num(section, 24, 8)?
                        .checked_add(offset)
                        .ok_or("ICD offset")?
            {
                return Err("ICD outside executable section".into());
            }
            entries += 1
        }
        if n.starts_with("XML_")
            && (index != 0
                || s[4..6] != [0x12, 0]
                || num(versions, i * 2, 2)? != 1
                || !xml.insert(n))
        {
            return Err(format!("unexpected XML binding {n}"));
        }
    }
    if entries != 1 {
        return Err("ICD entry".into());
    }
    Ok(xml)
}
pub fn check(b: &[u8]) -> R<usize> {
    let xml = imports(b)?;
    let required:BTreeSet<_>="XML_ErrorString XML_SetUserData XML_GetCurrentLineNumber XML_ParserFree XML_SetElementHandler XML_GetCurrentColumnNumber XML_SetCharacterDataHandler XML_GetErrorCode XML_GetCurrentByteIndex XML_GetBuffer XML_ParserCreate XML_ParseBuffer".split_whitespace().collect();
    if xml != required {
        return Err(format!(
            "unexpected {:?}, missing {:?}",
            xml.difference(&required).collect::<Vec<_>>(),
            required.difference(&xml).collect::<Vec<_>>()
        ));
    }
    Ok(xml.len())
}
#[cfg(test)]
mod tests {
    use super::*;
    #[test]
    #[ignore = "requires both archived ARM64 files"]
    fn archived() {
        let b = std::fs::read(std::env::var("STABLE_ICD").unwrap()).unwrap();
        assert_eq!(check(&b), Ok(12));
        for n in [0, 32, 64, b.len() / 2, b.len() - 1] {
            assert!(check(&b[..n]).is_err())
        }
        for p in [5, 18, 32, 40, 54, 58, 60] {
            let mut bad = b.clone();
            bad[p] ^= 1;
            assert!(check(&bad).is_err())
        }
        for n in [
            "XML_ParserCreate",
            "libexpat.so.1",
            "libvulkan_broadcom.so",
            "vk_icdGetInstanceProcAddr",
        ] {
            let mut bad = b.clone();
            let p = b.windows(n.len()).position(|x| x == n.as_bytes()).unwrap();
            bad[p] ^= 1;
            assert!(check(&bad).is_err())
        }
        let a = std::fs::read(std::env::var("COMMAND_ICD").unwrap()).unwrap();
        let x = imports(&a).unwrap();
        assert_eq!(x.len(), 12);
        for k in ["ByteIndex", "ColumnNumber", "LineNumber"] {
            assert!(x.contains(format!("XML_GetCurrent{k}64").as_str()))
        }
        assert!(check(&a).is_err());
    }
}

#[test]
#[ignore = "requires both archived ARM64 files"]
fn phase04e() {
    let b = std::fs::read(std::env::var("STABLE_ICD").unwrap()).unwrap();
    let sym = |i: usize| 0x228 + i * 24;
    let ver = |i: usize| 0x5e52 + i * 2;
    let at = |i| 0x3330 + num(&b, sym(i), 4).unwrap();
    assert_eq!(name(&b, at(412)).unwrap(), "XML_GetCurrentByteIndex");
    assert_eq!(name(&b, at(520)).unwrap(), "vk_icdGetInstanceProcAddr");
    let cases: [(&str, usize, &[u8]); 16] = [
        ("non-executable ICD address", sym(520) + 8, &[0; 8]),
        ("x86", 18, &[62, 0]),
        ("class", 4, &[1]),
        ("endian", 5, &[2]),
        ("type", 16, &[2, 0]),
        ("weak", sym(412) + 4, &[34]),
        ("object", sym(412) + 4, &[17]),
        ("protected", sym(412) + 5, &[3]),
        ("defined", sym(412) + 6, &[11, 0]),
        ("version", ver(412), &b[ver(7)..ver(7) + 2]),
        ("undefined ICD", sym(520) + 6, &[0, 0]),
        ("weak ICD", sym(520) + 4, &[34]),
        ("delimiter", at(412) + "XML_GetCurrentByteIndex".len(), b" "),
        ("duplicate", sym(22), &b[sym(17)..sym(17) + 4]),
        (
            "ICD delimiter",
            at(520) + "vk_icdGetInstanceProcAddr".len(),
            b" ",
        ),
        ("ICD version", ver(520), &b[ver(7)..ver(7) + 2]),
    ];
    for (label, p, val) in cases {
        let mut bad = b.clone();
        bad[p..p + val.len()].copy_from_slice(val);
        assert!(bad != b);
        let err = check(&bad).unwrap_err();
        if label == "delimiter" {
            assert!(err.contains("XML_GetCurrentByteIndex __getauxval"))
        }
        println!("REFUSED {label}: {err}");
    }
}
