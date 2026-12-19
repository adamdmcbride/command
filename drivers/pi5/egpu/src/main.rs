// Per-process Vulkan offload. Never changes the display owner or default provider.
use ash::vk;
use std::{env, ffi::OsString, fs, os::unix::process::CommandExt, path::Path, process::Command};

mod auto;
mod vulkan;

const PREFIX: &str = "/opt/command-os/mesa-egpu";
const PCI: &str = "/sys/bus/pci/devices";
type Result<T> = std::result::Result<T, String>;

#[derive(Debug, PartialEq)]
struct Card {
    address: String,
    pci: [u32; 4],
    vendor: u32,
    device: u32,
    driver: String,
}

fn parse_address(s: &str) -> Result<[u32; 4]> {
    if s.len() != 12 || !s.is_ascii() || &s[4..5] != ":" || &s[7..8] != ":" || &s[10..11] != "." {
        return Err("expected a PCI address like 0001:01:00.0".into());
    }
    let mut pci = [0; 4];
    for (index, part) in [&s[..4], &s[5..7], &s[8..10], &s[11..]].iter().enumerate() {
        if !part.bytes().all(|c| c.is_ascii_hexdigit()) {
            return Err("invalid PCI address".into());
        }
        pci[index] = u32::from_str_radix(part, 16).map_err(|e| e.to_string())?;
    }
    if pci[2] > 31 || pci[3] > 7 {
        return Err("invalid PCI slot or function".into());
    }
    Ok(pci)
}
fn number(path: &Path) -> Result<u32> {
    let value = fs::read_to_string(path).map_err(|e| format!("{}: {e}", path.display()))?;
    u32::from_str_radix(value.trim().trim_start_matches("0x"), 16).map_err(|e| e.to_string())
}
impl Card {
    fn read(root: &Path, name: &str) -> Result<Self> {
        let pci = parse_address(name)?;
        let address = name.to_ascii_lowercase();
        let dir = root.join(&address);
        if number(&dir.join("class"))? >> 16 != 3 {
            return Err("not a PCI display controller".into());
        }
        let driver = fs::read_link(dir.join("driver"))
            .ok()
            .and_then(|p| p.file_name().map(|n| n.to_string_lossy().into_owned()))
            .unwrap_or_else(|| "unbound".into());
        Ok(Self {
            address,
            pci,
            driver,
            vendor: number(&dir.join("vendor"))?,
            device: number(&dir.join("device"))?,
        })
    }
    fn provider(&self) -> Result<(&'static str, vk::DriverId)> {
        match (self.vendor, self.driver.as_str()) {
            (0x1002, "amdgpu") => Ok(("radeon", vk::DriverId::MESA_RADV)),
            (0x10de, "nouveau") => Ok(("nouveau", vk::DriverId::MESA_NVK)),
            (0x8086, "xe" | "i915") => Ok(("intel", vk::DriverId::INTEL_OPEN_SOURCE_MESA)),
            (0x10de, "nvidia") => Ok(("nvidia", vk::DriverId::NVIDIA_PROPRIETARY)),
            _ => Err(format!(
                "unsupported or unbound card {:04x}:{:04x} ({})",
                self.vendor, self.device, self.driver
            )),
        }
    }
    fn describe(&self) -> String {
        format!(
            "{} {:04x}:{:04x} {}",
            self.address, self.vendor, self.device, self.driver
        )
    }
    fn configure(&self, cmd: &mut Command, prefix: &Path, explicit: Option<&Path>) -> Result<()> {
        if matches!(self.driver.as_str(), "unbound" | "vfio-pci" | "pci-stub") {
            return Err("card has no host graphics driver".into());
        }
        let icd = if let Some(path) = explicit {
            if !path.is_absolute()
                || path.as_os_str().as_encoded_bytes().contains(&b':')
                || path.extension().is_none_or(|v| v != "json")
            {
                return Err("expected one absolute Vulkan ICD JSON path".into());
            }
            path.to_owned()
        } else {
            let (provider, _) = self.provider()?;
            if provider == "nvidia" {
                Path::new("/usr/share/vulkan/icd.d/nvidia_icd.json").to_owned()
            } else {
                prefix.join(format!("share/vulkan/icd.d/{provider}_icd.aarch64.json"))
            }
        };
        if !icd.is_file() {
            return Err(format!("missing {}", icd.display()));
        }
        // The child inherits Wayland and the desktop's GL path. Only Vulkan is offloaded.
        for key in [
            "VK_ADD_DRIVER_FILES",
            "VK_LOADER_DRIVERS_SELECT",
            "VK_LOADER_DRIVERS_DISABLE",
            "MESA_VK_DEVICE_SELECT",
            "MESA_VK_DEVICE_SELECT_FORCE_DEFAULT_DEVICE",
            "DRI_PRIME",
        ] {
            cmd.env_remove(key);
        }
        cmd.env("VK_DRIVER_FILES", &icd)
            .env("VK_ICD_FILENAMES", &icd);
        Ok(())
    }
}

fn run() -> Result<()> {
    let root = Path::new(PCI);
    let args: Vec<OsString> = env::args_os().skip(1).collect();
    let usage = "usage: command-egpu --list | (--auto|--auto-x11) -- PROGRAM [ARGS...] | [--icd /path/driver.json] (--check PCI | --check-x11 PCI | PCI -- PROGRAM [ARGS...])";
    if let [mode, sep, exe, rest @ ..] = args.as_slice() {
        if (mode == "--auto" || mode == "--auto-x11") && sep == "--" {
            return auto::launch(root, mode == "--auto-x11", exe, rest);
        }
    }
    if args.len() == 1 && args[0] == "--list" {
        let mut cards = vec![];
        for entry in fs::read_dir(root).map_err(|e| e.to_string())? {
            let entry = entry.map_err(|e| e.to_string())?;
            if let Ok(card) = Card::read(root, &entry.file_name().to_string_lossy()) {
                cards.push(card.describe());
            }
        }
        cards.sort();
        for line in &cards {
            println!("{line}");
        }
        if cards.is_empty() {
            println!("No PCI display controller found");
        }
        return Ok(());
    }
    let (explicit, args) = match args.as_slice() {
        [flag, path, rest @ ..] if flag == "--icd" => (Some(Path::new(path)), rest),
        rest => (None, rest),
    };
    let (name, program) = match args {
        [check, name] if check == "--check" || check == "--check-x11" => (name, None),
        [name, sep, exe, rest @ ..] if sep == "--" => (name, Some((exe, rest))),
        _ => return Err(usage.into()),
    };
    let card = Card::read(root, name.to_str().ok_or(usage)?)?;
    // Construct the child before loading Vulkan. No driver state crosses exec.
    let mut check = Command::new(env::current_exe().map_err(|e| e.to_string())?);
    card.configure(&mut check, Path::new(PREFIX), explicit)?;
    if let Some((exe, rest)) = program {
        if let Some(path) = explicit {
            check.arg("--icd").arg(path);
        }
        let status = check
            .args(["--check", &card.address])
            .status()
            .map_err(|e| e.to_string())?;
        if !status.success() {
            return Err("GPU check failed, program not launched".into());
        }
        let mut cmd = Command::new(exe);
        if Card::read(root, &card.address)? != card {
            return Err("PCI device changed after verification".into());
        }
        card.configure(&mut cmd, Path::new(PREFIX), explicit)?;
        return Err(cmd.args(rest).exec().to_string());
    }
    // No other threads or Vulkan libraries have been started in this process.
    for (key, value) in check.get_envs() {
        if let Some(v) = value {
            env::set_var(key, v);
        } else {
            env::remove_var(key);
        }
    }
    vulkan::check(&card, explicit.is_some(), args[0] == "--check-x11")?;
    println!("Vulkan graphics queue ready on {}", card.describe());
    Ok(())
}
fn main() {
    if let Err(e) = run() {
        eprintln!("command-egpu: {e}");
        std::process::exit(1);
    }
}
#[cfg(test)]
mod tests;
