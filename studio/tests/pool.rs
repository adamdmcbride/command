use command::physics::pool;
use std::sync::atomic::{AtomicUsize, Ordering::Relaxed};

// A simultaneous caller deliberately takes the serial path.
static SERIAL: std::sync::Mutex<()> = std::sync::Mutex::new(());

#[test]
fn every_stage_finishes_before_the_next() {
    let _guard = SERIAL.lock().unwrap();
    let blocks = [0, 1, 17, 65_535, 65_536, 65_537, 3];
    let marks = blocks.map(|n| (0..n).map(|_| AtomicUsize::new(0)).collect::<Vec<_>>());
    let done = blocks.map(|_| AtomicUsize::new(0));
    pool::run(4, blocks.into_iter(), &|stage, block| {
        if stage > 0 {
            assert_eq!(done[stage - 1].load(Relaxed), blocks[stage - 1]);
        }
        marks[stage][block].fetch_add(1, Relaxed);
        done[stage].fetch_add(1, Relaxed);
    });
    assert!(marks.iter().flatten().all(|mark| mark.load(Relaxed) == 1));
}

#[test]
fn gathered_results_stay_in_order() {
    let _guard = SERIAL.lock().unwrap();
    for n in [0, 1, 64, 128, 129, 383, 384, 511, 512, 513, 767, 768, 2048] {
        let part = |range: std::ops::Range<usize>| range.filter(|i| i % 3 == 0).collect::<Vec<_>>();
        for threads in [0, 1, 2, 4, 6, 8] {
            assert_eq!(pool::gather(n, threads, part), part(0..n));
        }
    }
}

#[test]
fn a_panicking_block_returns_control_to_the_caller() {
    let _guard = SERIAL.lock().unwrap();
    let later = AtomicUsize::new(0);
    let result = std::panic::catch_unwind(|| {
        pool::run(4, [32, 2].into_iter(), &|stage, block| {
            if stage > 0 { later.fetch_add(1, Relaxed); }
            assert!(block != 7 && block != 17, "stopped");
        });
    });
    assert!(result.is_err());
    assert_eq!(later.load(Relaxed), 0);
    assert_eq!(pool::gather(256, 4, |r| r.collect::<Vec<_>>()), (0..256).collect::<Vec<_>>());
}
