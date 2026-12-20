//! A user can designate a trusted Studio Mac for media. Only the prompt, numeric
//! options and an optional PNG cross SSH. Both ends pick their own file names.
use super::{
    make::{self, Asked},
    own,
};
use serde_json::{json, Value};
use sha2::{Digest, Sha256};
use std::io::{Read, Write};
use std::path::Path;
use std::process::{Command, Stdio};

const INPUT: usize = 32 << 20;
const OUTPUT: usize = 128 << 20;
const HEADER: usize = 64 << 10;
const COMMAND: &str =
    "'/Applications/Command Engine Studio.app/Contents/MacOS/Command Engine Studio' media-worker";

fn alias(s: &str) -> Result<String, String> {
    if s.is_empty()
        || s.len() > 253
        || s.starts_with('-')
        || !s
            .bytes()
            .all(|b| b.is_ascii_alphanumeric() || b"._-".contains(&b))
    {
        return Err("Set COMMAND_STUDIO_AI_HOST to a trusted SSH host alias".into());
    }
    Ok(s.into())
}

pub(super) fn host() -> Result<Option<String>, String> {
    std::env::var_os("COMMAND_STUDIO_AI_HOST")
        .map(|s| alias(&s.to_string_lossy()))
        .transpose()
}

fn local(a: &Asked, from: Option<&Path>, args: &Value) -> Result<(String, f64), String> {
    match args["what"].as_str() {
        Some("sound") => make::sound(a, args["seconds"].as_f64().unwrap_or(3.).clamp(1., 30.)),
        Some("picture") => Ok((make::picture(a, args["clear"] == true)?, 0.)),
        Some("model") => {
            let size = args["size"].as_f64().unwrap_or(1.).clamp(0.01, 10000.);
            let faces = args["faces"].as_u64().unwrap_or(20000).clamp(500, 200_000);
            let file = if let Some(generator) = args["generator"].as_str() {
                let grid = args["resolution"].as_u64().unwrap_or(512);
                if !matches!(grid, 512 | 1024) {
                    return Err("unsupported grid".into());
                }
                make::native_model(a, from, size, faces, generator, grid)?
            } else {
                make::model(a, from, size, faces)?
            };
            Ok((file, 0.))
        }
        _ => Err("expected model, picture or sound".into()),
    }
}

fn frame(mut out: impl Write, mut header: Value, data: &[u8]) -> std::io::Result<()> {
    header["sha256"] = json!(format!("{:x}", Sha256::digest(data)));
    let header = header.to_string();
    if header.len() > HEADER {
        return Err(std::io::Error::other("media request too large"));
    }
    out.write_all(&(header.len() as u32).to_le_bytes())?;
    out.write_all(header.as_bytes())?;
    out.write_all(data)?;
    // The native launcher returns to C without Rust's usual stdout cleanup.
    // Binary replies can end with a partial line, including error headers.
    out.flush()
}

fn receive(mut input: impl Read, limit: usize) -> Result<(Value, Vec<u8>), String> {
    let mut len = [0; 4];
    input
        .read_exact(&mut len)
        .map_err(|_| "No answer from Studio media worker")?;
    let n = u32::from_le_bytes(len) as usize;
    if n > HEADER {
        return Err("invalid media header".into());
    }
    let mut header = vec![0; n];
    input.read_exact(&mut header).map_err(|e| e.to_string())?;
    let header: Value = serde_json::from_slice(&header).map_err(|e| e.to_string())?;
    let mut data = Vec::new();
    input
        .take(limit as u64 + 1)
        .read_to_end(&mut data)
        .map_err(|e| e.to_string())?;
    if data.len() > limit || header["sha256"] != format!("{:x}", Sha256::digest(&data)) {
        return Err("oversize or incomplete Studio media transfer".into());
    }
    Ok((header, data))
}

fn request(a: &Asked, from: Option<&Path>, args: &Value, out: impl Write) -> Result<(), String> {
    let mut header = json!({"words": a.words, "seed": a.seed});
    for key in [
        "what",
        "generator",
        "clear",
        "seconds",
        "size",
        "faces",
        "resolution",
    ] {
        header[key] = args[key].clone();
    }
    let mut data = Vec::new();
    if let Some(path) = from.filter(|_| args["what"] == "model") {
        own::file(path)
            .and_then(|f| f.take(INPUT as u64 + 1).read_to_end(&mut data))
            .map_err(|e| e.to_string())?;
        if data.len() > INPUT || !data.starts_with(b"\x89PNG\r\n\x1a\n") {
            return Err("the media host accepts a PNG up to 32 MiB".into());
        }
    }
    frame(out, header, &data).map_err(|e| e.to_string())
}

pub(super) fn make(a: &Asked, from: Option<&Path>, args: &Value) -> Result<(String, f64), String> {
    let Some(host) = host()? else {
        if !cfg!(target_os = "macos") {
            return Err("Set COMMAND_STUDIO_AI_HOST to your Studio Mac for AI media. Local worlds support Qwen3 landmarks.".into());
        }
        return local(a, from, args);
    };
    let mut body = Vec::new();
    request(a, from, args, &mut body)?;
    let ssh = super::ask::program("ssh").ok_or("Install OpenSSH to reach the media host")?;
    let mut child = Command::new(ssh)
        .args([
            "-T",
            "-oBatchMode=yes",
            "-oStrictHostKeyChecking=yes",
            "-oClearAllForwardings=yes",
            "-oForwardAgent=no",
            "-oConnectTimeout=15",
            "-oServerAliveInterval=20",
            "--",
            &host,
            COMMAND,
        ])
        .stdin(Stdio::piped())
        .stdout(Stdio::piped())
        .spawn()
        .map_err(|e| e.to_string())?;
    let sent = child.stdin.take().unwrap().write_all(&body);
    let answer = receive(child.stdout.take().unwrap(), OUTPUT);
    if sent.is_err() || answer.is_err() {
        let _ = child.kill();
    }
    let status = child.wait().map_err(|e| e.to_string())?;
    let (header, data) = answer?;
    if !status.success() || sent.is_err() {
        return Err(format!("media host {host} failed ({status})"));
    }
    let (dir, ext) = match args["what"].as_str() {
        Some("model") if data.starts_with(b"glTF") => ("models", "glb"),
        Some("picture") if data.starts_with(b"\x89PNG\r\n\x1a\n") => ("pictures", "png"),
        Some("sound") if data.starts_with(b"RIFF") && data.get(8..12) == Some(b"WAVE") => {
            ("sounds", "wav")
        }
        _ => {
            return Err(header["error"]
                .as_str()
                .unwrap_or("wrong media format")
                .into())
        }
    };
    let file = format!("{dir}/{}.{ext}", a.name);
    own::write(&a.project.join(&file), data)?;
    Ok((file, header["lasts"].as_f64().unwrap_or_default()))
}

fn serve(input: impl Read) -> Result<(Value, Vec<u8>), String> {
    let (args, data) = receive(input, INPUT)?;
    let bench = own::Bench::new()?;
    let image = bench.path("source.png");
    let from = if data.is_empty() {
        None
    } else {
        if args["what"] != "model" || !data.starts_with(b"\x89PNG\r\n\x1a\n") {
            return Err("expected a PNG for a model".into());
        }
        own::write(&image, data)?;
        Some(image.as_path())
    };
    let a = Asked {
        project: &bench.path(""),
        words: args["words"].as_str().ok_or("missing prompt")?,
        name: "asset",
        seed: args["seed"].as_u64().ok_or("missing seed")?,
    };
    let (file, lasts) = local(&a, from, &args)?;
    let mut data = Vec::new();
    own::file(&a.project.join(file))
        .and_then(|f| f.take(OUTPUT as u64 + 1).read_to_end(&mut data))
        .map_err(|e| e.to_string())?;
    if data.len() > OUTPUT {
        return Err("media exceeds 128 MiB".into());
    }
    Ok((json!({"lasts": lasts}), data))
}

pub(super) fn worker() -> i32 {
    let (header, data) =
        serve(std::io::stdin().lock()).unwrap_or_else(|e| (json!({"error":e}), vec![]));
    i32::from(frame(std::io::stdout().lock(), header, &data).is_err())
}

#[cfg(test)]
mod tests {
    use super::*;
    #[test]
    fn media_reply_reaches_the_pipe_before_native_exit() {
        let mut pipe = std::io::BufWriter::new(Vec::new());
        frame(&mut pipe, json!({"error":"missing model"}), &[]).unwrap();
        let (header, _) = receive(pipe.get_ref().as_slice(), 0).unwrap();
        assert_eq!(header["error"], "missing model");

        let mut pipe = std::io::BufWriter::new(Vec::new());
        let data = b"RIFF\nlast bytes";
        frame(&mut pipe, json!({}), data).unwrap();
        assert_eq!(receive(pipe.get_ref().as_slice(), data.len()).unwrap().1, data);
    }

    #[test]
    fn only_explicit_media_inputs_cross_the_connection() {
        let a = Asked {
            project: Path::new("/private/game"),
            words: " a \"bell\"\n",
            name: "private",
            seed: 4,
        };
        let mut wire = vec![];
        request(
            &a,
            None,
            &json!({"what":"sound","project":"private","other":"private"}),
            &mut wire,
        )
        .unwrap();
        let (args, data) = receive(&wire[..], 0).unwrap();
        assert_eq!(args["words"], a.words);
        assert!(!args.to_string().contains("private"));
        assert!(data.is_empty());
        assert!(serve(&[255; 4][..]).is_err());
        wire.push(0);
        assert!(receive(&wire[..], 10).is_err());
        for bad in [
            "",
            "-oProxyCommand",
            "foo bar",
            "user@host",
            "a;echo",
            "../",
        ] {
            assert!(alias(bad).is_err());
        }
        assert!(alias("studio-mac.local").is_ok());
    }
}
