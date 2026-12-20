pub mod anim;
pub mod bsp;
#[cfg(not(target_family = "wasm"))]
mod arena;
pub mod land;
#[cfg(not(target_family = "wasm"))]
mod flight;
pub mod minds;
pub mod models;
pub mod noise;
pub mod numbers;
pub mod paths;
pub mod physics;
pub mod powers;
pub mod sound;
pub mod surface;
#[cfg(not(target_family = "wasm"))]
pub mod script;
#[cfg(not(target_family = "wasm"))]
pub mod talk;
#[cfg(any(target_os = "macos", windows, all(target_os = "linux", feature = "linux-studio")))]
pub mod tools;
pub mod vector;
#[cfg(not(target_family = "wasm"))]
mod world_editor;
#[cfg(not(target_family = "wasm"))]
mod world_land;
#[cfg(all(windows, feature = "own-zlib"))]
extern crate libz_sys;
#[cfg(target_family = "wasm")]
mod web;

/// One number for many, to compare two runs (FNV-1a).
pub(crate) fn hash(all: impl IntoIterator<Item = u64>) -> u64 {
    all.into_iter().fold(0xcbf2_9ce4_8422_2325, |hash, one| (hash ^ one).wrapping_mul(0x0100_0000_01b3))
}

/// The engine's program starts here: runs a tool when it was asked for one. Below 0: it was not, so go on as the engine.
#[cfg(any(target_os = "macos", windows, all(target_os = "linux", feature = "linux-studio")))]
#[no_mangle]
pub extern "C" fn command_tools() -> i32 {
    tools::main().unwrap_or(-1)
}
