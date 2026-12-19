// The launcher is a window program on Windows: no console flashes up when the studio opens from the Start menu.
fn main() {
    if std::env::var("CARGO_CFG_TARGET_OS").as_deref() == Ok("windows") {
        println!("cargo:rustc-link-arg-bins=-Wl,--subsystem,windows");
    }
}
