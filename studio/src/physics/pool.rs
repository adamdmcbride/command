//! Helper threads. Work comes in stages of blocks. The caller takes blocks too, and waits only for blocks a helper has
//! begun: a helper the system has not woken yet holds nothing up.
use std::ops::Range;
use std::sync::atomic::{AtomicPtr, AtomicU64, AtomicUsize, Ordering::{AcqRel, Acquire, Relaxed, Release}};
use std::sync::Mutex;
use std::thread::Thread;

struct Job<'a> {
    stage: usize,
    call: &'a (dyn Fn(usize, usize) + Sync),
}

/// Stage sequence (32 bits), number of blocks (16), next block (16).
static TICKET: AtomicU64 = AtomicU64::new(0);
static JOB: AtomicPtr<Job> = AtomicPtr::new(std::ptr::null_mut());
static DONE: AtomicUsize = AtomicUsize::new(0);
/// How many helpers may work; 0 between jobs.
static WANTED: AtomicUsize = AtomicUsize::new(0);
static HELPERS: Mutex<Vec<Thread>> = Mutex::new(Vec::new());

/// Takes and does one block of the open stage; false if none is left.
fn help(worker: usize) -> bool {
    let ticket = TICKET.load(Acquire);
    let (blocks, block) = (ticket >> 16 & 0xffff, ticket & 0xffff);
    // A helper can wake up after another stage with fewer workers has started.
    if block >= blocks || worker > WANTED.load(Relaxed) {
        return false;
    }
    if TICKET.compare_exchange(ticket, ticket + 1, AcqRel, Relaxed).is_ok() {
        // Safe: the caller now waits for this block, so its job lives until DONE counts it.
        let job = unsafe { &*JOB.load(Relaxed) };
        (job.call)(job.stage, block as usize);
        DONE.fetch_add(1, Release);
    }
    true
}

fn helper(index: usize) {
    let mut idle = 0;
    loop {
        if index < WANTED.load(Acquire) {
            if help(index + 1) {
                idle = 0;
                continue;
            }
            if idle < 200 {
                idle += 1;
                std::hint::spin_loop();
            } else {
                std::thread::yield_now();
            }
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
    for (stage, blocks) in stages.enumerate() {
        // Never truncate a count to fit a ticket. Small or nested jobs need no helpers.
        let workers = threads.min(blocks);
        let helpers = if workers > 1 && blocks <= u16::MAX as usize { HELPERS.try_lock().ok() } else { None };
        let Some(mut helpers) = helpers else {
            (0..blocks).for_each(|block| call(stage, block));
            continue;
        };
        while helpers.len() < workers - 1 {
            let index = helpers.len();
            match std::thread::Builder::new().name("physics".into()).spawn(move || helper(index)) {
                Ok(thread) => helpers.push(thread.thread().clone()),
                Err(_) => break,
            }
        }
        // No callback may unwind past a borrowed job. Keep even secondary panic payloads
        // alive until the last helper finishes, since dropping one can itself panic.
        #[cfg(panic = "unwind")]
        let errors = Mutex::new(Vec::new());
        #[cfg(panic = "unwind")]
        let call = &|stage, block| {
            if let Err(error) = std::panic::catch_unwind(std::panic::AssertUnwindSafe(|| call(stage, block))) {
                errors.lock().unwrap().push(error);
            }
        };
        let job = Job { stage, call };
        JOB.store((&raw const job).cast_mut().cast(), Relaxed);
        DONE.store(0, Relaxed);
        let sequence = (TICKET.load(Relaxed) >> 32).wrapping_add(1);
        WANTED.store(workers - 1, Release);
        TICKET.store((sequence << 32) | (blocks as u64) << 16, Release);
        helpers.iter().take(workers - 1).for_each(Thread::unpark);
        while help(0) {}
        let mut tries = 0;
        while DONE.load(Acquire) < blocks {
            if tries < 500 {
                tries += 1;
                std::hint::spin_loop();
            } else {
                std::thread::yield_now();
            }
        }
        WANTED.store(0, Release);
        drop(helpers);
        #[cfg(panic = "unwind")]
        {
            let mut errors = errors.into_inner().unwrap();
            if let Some(error) = errors.pop() {
                drop(errors);
                std::panic::resume_unwind(error);
            }
        }
    }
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
    if threads == 1 || (1..=128).contains(&count) {
        return part(0..count);
    }
    // Share medium jobs across the available workers without waking a helper for tiny slices.
    let size = count.div_ceil(threads.max(1)).clamp(64, 128);
    let mut parts: Vec<Mutex<Vec<T>>> = (0..blocks(count, size)).map(|_| Mutex::new(Vec::new())).collect();
    run(threads, std::iter::once(parts.len()), &|_, i| *parts[i].lock().unwrap() = part(block(count, size, i)));
    let mut all = Vec::with_capacity(parts.iter_mut().map(|part| part.get_mut().unwrap().len()).sum());
    parts.into_iter().for_each(|part| all.append(&mut part.into_inner().unwrap()));
    all
}
