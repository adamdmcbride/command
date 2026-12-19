// One bounded, unprivileged sample per fresh process. Policy is set externally.
#[cfg(target_os = "linux")]
mod sample {
    use std::{env, fs, io::Error, ptr};
    const SIZE: usize = 16 * 1024 * 1024;
    const PAGE: usize = 4096;
    const BLOCK: usize = 2 * 1024 * 1024;

    fn read(path: &str) -> Result<String, String> {
        fs::read_to_string(path).map_err(|e| e.to_string())
    }
    fn field(s: &str, key: &str) -> Result<u64, String> {
        let row = s
            .lines()
            .find_map(|line| line.strip_prefix(key))
            .ok_or_else(|| format!("missing {key}"))?;
        row.split_whitespace()
            .next()
            .and_then(|x| x.parse().ok())
            .ok_or_else(|| format!("invalid {key}"))
    }
    fn pressure() -> Result<(u64, u64), String> {
        let info = read("/proc/meminfo")?;
        if field(&info, "CmaTotal:")? != 65536 || field(&info, "MemAvailable:")? < 1048576 {
            return Err("unexpected memory configuration or headroom".into());
        }
        Ok((
            field(&info, "CmaFree:")?,
            field(&read("/proc/vmstat")?, "cma_alloc_fail ")?,
        ))
    }
    struct Mapping(*mut libc::c_void);
    impl Drop for Mapping {
        fn drop(&mut self) {
            // All instances own an entire successful anonymous mapping.
            unsafe {
                libc::munmap(self.0, SIZE);
            }
        }
    }
    pub fn run() -> Result<(), String> {
        let args: Vec<_> = env::args().skip(1).collect();
        let mask = match args.as_slice() {
            [a] if a == "stock" => "0-7",
            [a] if a == "client" => "1-7",
            _ => return Err("expected stock or client".into()),
        };
        // No elevated privileges or device access needed.
        if unsafe { libc::geteuid() == 0 || libc::sysconf(libc::_SC_PAGESIZE) != PAGE as _ }
            || read("/sys/devices/system/node/online")?.trim() != "0-7"
            || read("/proc/self/status")?
                .lines()
                .find_map(|s| s.strip_prefix("Mems_allowed_list:"))
                .map(str::trim)
                != Some(mask)
        {
            return Err("require unprivileged 4K task and matching memory nodes".into());
        }
        let (before, fail) = pressure()?;
        println!("allowed={mask} before_KiB={before} failures={fail}");
        if before < 10752 {
            return Err("too little CMA headroom".into());
        }
        // New private region, no locked or shared pages. Never touch outside SIZE.
        let p = unsafe {
            libc::mmap(
                ptr::null_mut(),
                SIZE,
                libc::PROT_READ | libc::PROT_WRITE,
                libc::MAP_PRIVATE | libc::MAP_ANONYMOUS,
                -1,
                0,
            )
        };
        if p == libc::MAP_FAILED {
            return Err(Error::last_os_error().to_string());
        }
        let region = Mapping(p);
        if unsafe { libc::madvise(p, SIZE, libc::MADV_HUGEPAGE) } != 0 {
            return Err(Error::last_os_error().to_string());
        }
        let mut pages = [0usize; 8];
        let mut min = before;
        for offset in (0..SIZE).step_by(PAGE) {
            let mut node: i32 = -1;
            // Query only this process's newly touched page. MPOL_F_NODE | MPOL_F_ADDR.
            let rc = unsafe {
                let addr = p.cast::<u8>().add(offset);
                addr.write_volatile(42);
                libc::syscall(
                    libc::SYS_get_mempolicy,
                    &mut node,
                    ptr::null::<libc::c_ulong>(),
                    0usize,
                    addr,
                    3usize,
                )
            };
            if rc != 0 || !(0..8).contains(&node) {
                return Err("unavailable node accounting".into());
            }
            pages[node as usize] += 1;
            if (mask == "1-7" && pages[0] != 0) || pages[0] > 512 {
                return Err(format!("unexpected distribution {pages:?}"));
            }
            if (offset + PAGE).is_multiple_of(BLOCK) {
                let (free, now) = pressure()?;
                min = min.min(free);
                if free < 8192 || now != fail {
                    return Err(format!("pressure stop free={free} failures={now}"));
                }
            }
        }
        drop(region);
        let (after, now) = pressure()?;
        println!("minimum_KiB={min} unmapped_KiB={after} failures={now} pages={pages:?}");
        if now != fail
            || after < 8192
            || (mask == "0-7" && pages[0] == 0)
            || pages[1..].contains(&0)
        {
            return Err("invalid control or pressure change".into());
        }
        Ok(())
    }
}
#[cfg(target_os = "linux")]
fn main() -> Result<(), String> {
    sample::run()
}
#[cfg(not(target_os = "linux"))]
fn main() {
    eprintln!("requires Linux");
    std::process::exit(2);
}
