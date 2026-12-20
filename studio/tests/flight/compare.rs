use std::process::Command;
fn frame(folder: &str, i: u32) -> Vec<u8> {
    let file = format!("{folder}/view-{i}.png");
    let o = Command::new("ffmpeg")
        .args([
            "-nostdin", "-v", "error", "-i", &file, "-pix_fmt", "rgb24", "-f", "rawvideo", "-",
        ])
        .output()
        .unwrap();
    assert!(o.status.success());
    assert_eq!(o.stdout.len(), 1920 * 1080 * 3);
    o.stdout
}
fn main() {
    let args: Vec<_> = std::env::args().collect();
    println!("view\tpixels_changed\tmax_channel_delta\trgb_psnr_db");
    for i in [1, 3, 5, 7] {
        let a = frame(&args[1], i);
        let b = frame(&args[2], i);
        let count = a
            .chunks_exact(3)
            .zip(b.chunks_exact(3))
            .filter(|(x, y)| x != y)
            .count();
        let mut peak = 0;
        let mut sq = 0;
        for (x, y) in a.iter().zip(b.iter()) {
            let d = x.abs_diff(*y);
            peak = peak.max(d);
            sq += u64::from(d).pow(2);
        }
        let psnr = 10. * (65025. * a.len() as f64 / sq as f64).log10();
        println!("{i}\t{count}\t{peak}\t{psnr:.3}");
    }
}
