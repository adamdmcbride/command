//! For web pages: what `script/command.js` needs besides the cp_ and cm_ calls, which a page makes as the engine's binding does.
use std::alloc::{alloc, dealloc, handle_alloc_error, Layout};

#[link(wasm_import_module = "page")]
extern "C" {
    /// The page shows this text as an error.
    fn fault(text: *const u8, length: usize);
}

fn layout(bytes: usize) -> Layout {
    Layout::from_size_align(bytes.max(8), 8).expect("too much memory asked for")
}

/// Once, before anything else: a fault then says what it was.
#[no_mangle]
pub extern "C" fn cw_start() {
    std::panic::set_hook(Box::new(|about| {
        let text = about.to_string();
        unsafe { fault(text.as_ptr(), text.len()) };
    }));
}
/// Memory for the page to write in, until it gives it back to `cw_free` with the same size.
#[no_mangle]
pub extern "C" fn cw_room(bytes: usize) -> *mut u8 {
    let room = unsafe { alloc(layout(bytes)) };
    if room.is_null() {
        handle_alloc_error(layout(bytes));
    }
    room
}
#[no_mangle]
pub unsafe extern "C" fn cw_free(room: *mut u8, bytes: usize) {
    dealloc(room, layout(bytes));
}
