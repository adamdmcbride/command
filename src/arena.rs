//! Memory for a game's JavaScript that can be as it was: all of it is in one piece, which is copied, and copied back.
use rquickjs::allocator::Allocator;
use std::alloc::{alloc_zeroed, dealloc, Layout};
use std::sync::OnceLock;

/// Only what is used of it is there.
const WHOLE: Layout = match Layout::from_size_align(1 << 29, 1 << 14) {
    Ok(layout) => layout,
    Err(_) => panic!(),
};
/// What is before each piece: its size's number.
const HEAD: usize = 16;

/// The sizes pieces have: every 16 to 512, then four to each doubling.
fn sizes() -> &'static [usize] {
    static SIZES: OnceLock<Vec<usize>> = OnceLock::new();
    SIZES.get_or_init(|| (1..=32).map(|k| k * 16).chain((0..80).map(|k| (512 << (k / 4)) / 4 * (5 + k % 4))).collect())
}

/// At the start of it: how far it is used, and the first spare piece of each size, each of which says the next. 0: none.
#[repr(C)]
struct Top {
    used: usize,
    spare: [usize; 112],
}

#[derive(Clone, Copy)]
pub struct Arena(*mut u8);

impl Arena {
    /// To be freed when nothing has its memory any more.
    pub fn new() -> Option<Arena> {
        // Safe: it is checked, and `Top` may be all zero.
        unsafe {
            let at = alloc_zeroed(WHOLE);
            (!at.is_null()).then(|| {
                (*at.cast::<Top>()).used = (std::mem::size_of::<Top>() + 15) & !15;
                Arena(at)
            })
        }
    }
    pub unsafe fn free(self) {
        dealloc(self.0, WHOLE);
    }
    pub fn kept(self) -> Vec<u8> {
        // Safe: it is ours, and nothing runs in it now.
        unsafe { std::slice::from_raw_parts(self.0, (*self.0.cast::<Top>()).used) }.to_vec()
    }
    pub unsafe fn go_back(self, to: &[u8]) {
        std::ptr::copy_nonoverlapping(to.as_ptr(), self.0, to.len());
    }
}

unsafe impl Allocator for Arena {
    fn alloc(&mut self, size: usize) -> *mut u8 {
        let which = sizes().partition_point(|one| *one < size);
        let Some(size) = sizes().get(which) else { return std::ptr::null_mut() };
        // Safe: every place is within it.
        unsafe {
            let top = &mut *self.0.cast::<Top>();
            let at = top.spare[which];
            if at != 0 {
                top.spare[which] = *self.0.add(at).cast::<usize>();
                return self.0.add(at);
            }
            if top.used + HEAD + size > WHOLE.size() {
                return std::ptr::null_mut();
            }
            let at = top.used + HEAD;
            top.used = at + size;
            *self.0.add(at - HEAD).cast::<usize>() = which;
            self.0.add(at)
        }
    }
    fn calloc(&mut self, count: usize, size: usize) -> *mut u8 {
        let Some(size) = count.checked_mul(size) else { return std::ptr::null_mut() };
        let at = self.alloc(size);
        if !at.is_null() {
            // Safe: it is that large.
            unsafe { at.write_bytes(0, size) };
        }
        at
    }
    unsafe fn dealloc(&mut self, at: *mut u8) {
        let top = &mut *self.0.cast::<Top>();
        let which = *at.sub(HEAD).cast::<usize>();
        *at.cast::<usize>() = top.spare[which];
        top.spare[which] = at.offset_from(self.0) as usize;
    }
    unsafe fn realloc(&mut self, at: *mut u8, size: usize) -> *mut u8 {
        let had = Self::usable_size(at);
        if size <= had {
            return at;
        }
        let new = self.alloc(size);
        if !new.is_null() {
            std::ptr::copy_nonoverlapping(at, new, had);
            self.dealloc(at);
        }
        new
    }
    unsafe fn usable_size(at: *mut u8) -> usize {
        sizes()[*at.sub(HEAD).cast::<usize>()]
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn it_is_as_it_was() {
        let mut arena = Arena::new().unwrap();
        unsafe {
            let a = arena.alloc(100);
            a.write_bytes(7, 100);
            let gone = arena.alloc(700);
            arena.dealloc(gone);
            let was = arena.kept();
            assert_eq!(arena.alloc(700), gone);
            assert_eq!(Arena::usable_size(gone), 768);
            let large = arena.realloc(a, 5_000_000);
            assert_eq!(*large.add(99), 7);
            arena.go_back(&was);
            assert_eq!(*a.add(99), 7);
            assert_eq!(arena.alloc(700), gone);
            arena.free();
        }
    }
}
