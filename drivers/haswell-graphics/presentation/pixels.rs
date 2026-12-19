// SPDX-License-Identifier: BSD-2-Clause
use std::sync::atomic::{AtomicUsize, Ordering};
const LIMIT: usize = 128 * 1024 * 1024;
static LIVE: AtomicUsize = AtomicUsize::new(0);

fn snapshot(src: &[u8], stride: usize, width: usize, height: usize) -> Option<Box<[u8]>> {
    let row = width.checked_mul(4)?;
    let len = height.checked_mul(row)?;
    if len == 0 || stride < row || src.len() < stride.checked_mul(height)? || len > LIMIT {
        return None;
    }
    LIVE.fetch_update(Ordering::AcqRel, Ordering::Acquire, |bytes| {
        (bytes <= LIMIT - len).then_some(bytes + len)
    })
    .ok()?;
    let mut out = Vec::new();
    if out.try_reserve_exact(len).is_err() {
        LIVE.fetch_sub(len, Ordering::Release);
        return None;
    }
    for line in src.chunks_exact(stride).take(height) {
        out.extend_from_slice(&line[..row]);
    }
    Some(out.into_boxed_slice())
}

/// Safety: src stays locked and readable for len bytes throughout this call.
/// Release the returned allocation exactly once with its packed byte count.
#[no_mangle]
pub unsafe extern "C" fn xe_snapshot(
    src: *const u8,
    len: usize,
    stride: usize,
    width: usize,
    height: usize,
) -> *mut u8 {
    if src.is_null() || len == 0 || len > isize::MAX as usize {
        return std::ptr::null_mut();
    }
    let data = unsafe { std::slice::from_raw_parts(src, len) };
    snapshot(data, stride, width, height)
        .map_or(std::ptr::null_mut(), |b| Box::into_raw(b) as *mut u8)
}

/// Safety: the data/length pair is the original allocation passed to the
/// provider. This is the final release, potentially on a different thread.
#[no_mangle]
pub unsafe extern "C" fn xe_release(_: *mut std::ffi::c_void, data: *const u8, len: usize) {
    if data.is_null() {
        return;
    }
    let p = std::ptr::slice_from_raw_parts_mut(data as *mut u8, len);
    unsafe {
        drop(Box::from_raw(p));
    }
    LIVE.fetch_sub(len, Ordering::Release);
}

#[no_mangle]
pub extern "C" fn xe_live_bytes() -> usize {
    LIVE.load(Ordering::Acquire)
}

#[test]
fn copy_and_bounds() {
    let mut src = [1, 2, 3, 4, 99, 99, 5, 6, 7, 8, 99, 99];
    assert!(snapshot(&src, 3, 1, 2).is_none());
    assert!(snapshot(&src, 6, 1, 3).is_none());
    assert!(snapshot(&src, 6, usize::MAX, 3).is_none());
    assert!(snapshot(&src, 6, 0, 2).is_none());
    assert!(snapshot(&src, usize::MAX, 1, 2).is_none());
    LIVE.store(LIMIT, Ordering::Release);
    assert!(snapshot(&src, 6, 1, 2).is_none());
    LIVE.store(0, Ordering::Release);
    let p = unsafe { xe_snapshot(src.as_ptr(), src.len(), 6, 1, 2) };
    assert!(!p.is_null());
    src.fill(0);
    assert_eq!(xe_live_bytes(), 8);
    assert_eq!(
        unsafe { std::slice::from_raw_parts(p, 8) },
        &[1, 2, 3, 4, 5, 6, 7, 8]
    );
    unsafe { xe_release(std::ptr::null_mut(), p, 8) };
    assert_eq!(xe_live_bytes(), 0);
}
