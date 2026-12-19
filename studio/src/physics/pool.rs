//! Helper threads. Work comes in stages of blocks. The caller takes blocks too, and waits only for blocks a helper has
//! begun: a helper the system has not woken yet holds nothing up.
use std::ops::Range;
use std::sync::atomic::{AtomicPtr, AtomicU64, AtomicUsize, Ordering::{AcqRel, Acquire, Relaxed, Release}};
use std::sync::Mutex;
use std::thread::Thread;

struct Job<'a> {
    call: &'a (dyn Fn(usize, usize) + Sync),
}

/// The open stage: a number that is never used twice (32 bits), how many blocks it has (16), the next to take (16).
static TICKET: AtomicU64 = AtomicU64::new(0);
static JOB: AtomicPtr<Job> = AtomicPtr::new(std::ptr::null_mut());
static STAGE: AtomicUsize = AtomicUsize::new(0);
static DONE: AtomicUsize = AtomicUsize::new(0);
/// How many helpers may work; 0 between jobs.
static WANTED: AtomicUsize = AtomicUsize::new(0);
static HELPERS: Mutex<Vec<Thread>> = Mutex::new(Vec::new());

/// Takes and does one block of the open stage; false if none is left.
fn help() -> bool {
    let ticket = TICKET.load(Acquire);
    let (blocks, block) = (ticket >> 16 & 0xffff, ticket & 0xffff);
    if block >= blocks {
        return false;
    }
    if TICKET.compare_exchange(ticket, ticket + 1, AcqRel, Relaxed).is_ok() {
        // Safe: the caller now waits for this block, so its job lives until DONE counts it.
        unsafe { ((*JOB.load(Relaxed)).call)(STAGE.load(Relaxed), block as usize) };
        DONE.fetch_add(1, Release);
    }
    true
}

fn helper(index: usize) {
    let mut idle = 0;
    loop {
        if index < WANTED.load(Acquire) {
            if help() {
                idle = 0;
                continue;
            }
            idle += 1;
            if idle < 200 { std::hint::spin_loop() } else { std::thread::yield_now() }
        } else {
            std::thread::park();
        }
    }
}

/// So many threads as asked for; with 0, as many as are worth having.
pub fn threads(asked: usize) -> usize {
    match asked {
        _ if cfg!(target_family = "wasm") => 1,
        0 => std::thread::available_parallelism().map_or(1, |n| n.get() / 2).clamp(1, 6),
        asked => asked,
    }
}

/// Calls `call(stage, block)` for every block of each stage, one stage after another, on up to so many threads.
pub fn run(threads: usize, stages: impl Iterator<Item = usize>, call: &(dyn Fn(usize, usize) + Sync)) {
    let helpers = if threads > 1 { HELPERS.try_lock().ok() } else { None };
    let Some(mut helpers) = helpers else {
        stages.enumerate().for_each(|(stage, blocks)| (0..blocks).for_each(|block| call(stage, block)));
        return;
    };
    while helpers.len() < threads - 1 {
        let index = helpers.len();
        match std::thread::Builder::new().name("physics".into()).spawn(move || helper(index)) {
            Ok(thread) => helpers.push(thread.thread().clone()),
            Err(_) => break,
        }
    }
    let job = Job { call };
    JOB.store((&raw const job).cast_mut().cast(), Relaxed);
    WANTED.store(threads - 1, Release);
    helpers.iter().take(threads - 1).for_each(Thread::unpark);
    for (stage, blocks) in stages.enumerate() {
        if blocks < 2 {
            (0..blocks).for_each(|block| call(stage, block));
            continue;
        }
        debug_assert!(blocks < 0xffff);
        STAGE.store(stage, Relaxed);
        DONE.store(0, Relaxed);
        let number = (TICKET.load(Relaxed) >> 32) + 1;
        TICKET.store((number & 0xffff_ffff) << 32 | (blocks as u64) << 16, Release);
        while help() {}
        let mut tries = 0;
        while DONE.load(Acquire) < blocks {
            tries += 1;
            if tries < 500 { std::hint::spin_loop() } else { std::thread::yield_now() }
        }
    }
    WANTED.store(0, Release);
}

/// How many blocks of `size` so many things make.
pub fn blocks(count: usize, size: usize) -> usize {
    count.div_ceil(size.max(count / 60_000 + 1))
}

pub fn block(count: usize, size: usize, block: usize) -> Range<usize> {
    let size = size.max(count / 60_000 + 1);
    block * size..count.min((block + 1) * size)
}

/// The same list whatever the number of threads: blocks make their parts, joined in order.
pub fn gather<T: Send>(count: usize, threads: usize, part: impl Fn(Range<usize>) -> Vec<T> + Sync) -> Vec<T> {
    const SIZE: usize = 128;
    if threads == 1 {
        return part(0..count);
    }
    let parts: Vec<Mutex<Vec<T>>> = (0..blocks(count, SIZE)).map(|_| Mutex::new(Vec::new())).collect();
    run(threads, std::iter::once(parts.len()), &|_, i| *parts[i].lock().unwrap() = part(block(count, SIZE, i)));
    let mut all = Vec::with_capacity(count * 2);
    parts.into_iter().for_each(|part| all.append(&mut part.into_inner().unwrap()));
    all
}
