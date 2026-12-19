// Review ONE sanitized, closed Gamescope + PA journal extract, never live input.
// Exit 2 preserves the gameplay finding when the browser failed. Not a deployment gate.
use std::{env, fs, process::ExitCode};
const EVENTS: &[&str] = &[
    "PA_GLX_HANDLER_READY",
    "INFO OpenGL Renderer: V3D 7.1.10.2",
    "INFO OpenGL Version: 3.1 Mesa 27.0.0-devel (git-5040b58efe)",
    "INFO CEF webview context ready",
    "INFO GameServer: Successfully bound to 127.0.0.1",
    "INFO Changing state from empty to lobby",
    "INFO Setting game state to: lobby",
    "INFO Changing state from lobby to landing",
    "INFO Setting game state to: landing",
    "INFO Changing state from landing to playing",
    "INFO Setting game state to: playing",
    "INFO handleAllLandingsSelected",
    "INFO Changing state from playing to game_over",
    "INFO Setting game state to: game_over",
    "INFO CEF webview backend shut down",
    "Primary child shut down!",
];
const MENU: &str = "ui/main/game/start/start.html";
const LIVE: &str = "ui/main/game/live_game/live_game.html";
#[derive(Debug, PartialEq)]
struct Errors {
    exits: Vec<u32>,
    abnormal: usize,
}
fn review(s: &str) -> Result<Errors, &'static str> {
    let lines: Vec<_> = s.lines().map(str::trim).collect();
    for (prefix, expected) in [
        ("MainPID=", "MainPID=0"),
        ("Result=", "Result=success"),
        ("LoadState=", "LoadState=not-found"),
        ("ActiveState=", "ActiveState=inactive"),
        ("cma_alloc_fail", "cma_alloc_fail 0"),
    ] {
        if lines
            .iter()
            .filter(|l| l.starts_with(prefix))
            .copied()
            .ne([expected])
        {
            return Err("missing or contradictory unit or memory status");
        }
    }
    let mut guard = None;
    let mut gpu = false;
    let mut at = 0;
    let mut menu = false;
    let mut live = false;
    let mut back = false;
    let mut err = Errors {
        exits: vec![],
        abnormal: 0,
    };
    for l in lines {
        let small = l.to_ascii_lowercase();
        if [
            "llvmpipe",
            "swiftshader",
            "softpipe",
            "segmentation fault",
            "sigsegv",
            "failed with result",
            "main process exited",
            "missing texture for wayland layer",
            "fex_compat_refused",
            "received signal",
        ]
        .iter()
        .any(|x| small.contains(x))
        {
            return Err("renderer or process failure");
        }
        if l.starts_with("physical device '") {
            if gpu || !l.starts_with("physical device 'V3D 7.1.10.2': queue family 0 ") {
                return Err("compositor device");
            }
            gpu = true;
        }
        if l.starts_with("FEX_COMPAT_APPLIED") {
            let pid = l
                .strip_prefix("FEX_COMPAT_APPLIED pid=")
                .and_then(|p| p.parse::<u32>().ok())
                .filter(|p| *p > 1)
                .ok_or("guard pid")?;
            if guard.replace(pid).is_some() || at != 0 {
                return Err("ambiguous guard");
            }
        }
        if let Some(code) = l.strip_prefix("GPU process exited unexpectedly: exit_code=") {
            err.exits
                .push(code.parse().map_err(|_| "invalid GPU error")?);
        } else if l.contains("terminated abnormally") || l.starts_with("GPU process") {
            if l.contains("(PAWebViewHelper)") || l.starts_with("GPU process") {
                err.abnormal += 1;
            } else {
                return Err("abnormal process");
            }
        }
        if l == MENU && at == 4 {
            menu = true;
        }
        if l == LIVE && at >= 9 && at <= 12 {
            live = true;
        }
        if l == MENU && at == 14 {
            back = true;
        }
        if EVENTS.contains(&l)
            || [
                "INFO OpenGL Renderer",
                "INFO OpenGL Version",
                "INFO GameServer: Successfully bound",
                "INFO Changing state",
                "INFO Setting game state",
                "Primary child",
            ]
            .iter()
            .any(|prefix| l.starts_with(prefix))
        {
            if guard.is_none() || EVENTS.get(at) != Some(&l) {
                return Err("incomplete, contradictory or repeated game sequence");
            }
            at += 1;
        }
    }
    if at != EVENTS.len() || !menu || !live || !back || !gpu {
        return Err("missing renderer, gameplay, return or close evidence");
    }
    Ok(err)
}
fn main() -> ExitCode {
    let args: Vec<_> = env::args_os().collect();
    if args.len() != 2 {
        eprintln!("expected one closed unit log");
        return ExitCode::from(64);
    }
    let Ok(s) = fs::read_to_string(&args[1]) else {
        return ExitCode::FAILURE;
    };
    match review(&s) {
        Err(e) => {
            eprintln!("HOLD {e}");
            ExitCode::FAILURE
        }
        Ok(e) => {
            println!("JOURNAL_ONLY playing=1 menu_return=1 compositor_closed=1 browser_exits={:?} abnormal_reports={}",e.exits,e.abnormal);
            if e.exits.is_empty() && e.abnormal == 0 {
                ExitCode::SUCCESS
            } else {
                ExitCode::from(2)
            }
        }
    }
}
#[cfg(test)]
mod tests {
    use super::*;
    fn complete() -> String {
        let mut s=String::from("MainPID=0\nResult=success\nLoadState=not-found\nActiveState=inactive\nFEX_COMPAT_APPLIED pid=55\n");
        for (i, line) in EVENTS.iter().enumerate() {
            if i == 4 || i == 14 {
                s += MENU;
                s += "\n";
            }
            if i == 10 {
                s += LIVE;
                s += "\n";
            }
            s += line;
            s += "\n";
        }
        s+"physical device 'V3D 7.1.10.2': queue family 0 (general queue family 0)\ncma_alloc_fail 0\n"
    }
    #[test]
    fn complete_or_incomplete() {
        let s = complete();
        assert_eq!(review(&s).unwrap().abnormal, 0);
        for (i, line) in s.lines().enumerate() {
            let mut v: Vec<_> = s.lines().collect();
            v.remove(i);
            assert!(review(&v.join("\n")).is_err(), "omitted {line}");
        }
        for bad in [
            "Result=timeout",
            "FEX_COMPAT_APPLIED pid=56",
            "INFO Changing state from landing to playing",
            "INFO OpenGL Renderer: llvmpipe",
            "cma_alloc_fail 1",
            "physical device 'other'",
            "Missing texture for Wayland layer",
        ] {
            assert!(review(&(s.clone() + bad)).is_err(), "{bad}");
        }
    }
    #[test]
    fn helper_errors_survive_exit_zero() {
        let err=review(&(complete()+"GPU process exited unexpectedly: exit_code=139\nProcess 45 (PAWebViewHelper) of user 1000 terminated abnormally\n")).unwrap();
        assert_eq!(err.exits, [139]);
        assert_eq!(err.abnormal, 1);
    }
}
