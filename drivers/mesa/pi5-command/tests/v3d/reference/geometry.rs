// Independent accounting for the eight bounded integer quad cases.
// Compare counts and winding. This does not replace driver-side checks.
fn main() {
    let cases = [
        [0u32; 4],
        [1, 2, 3, 4],
        [0, 5, 0, 9],
        [15, 16, 17, 31],
        [64, 63, 32, 1],
        [4, 0, 2, 0],
        [64; 4],
        [1, 2, 3, 4],
    ];
    let mut culls = 0;
    let mut xy = 0;
    let mut indices = 0;
    for (case, levels) in cases.into_iter().enumerate() {
        let mut draw = 0;
        for (patch, level) in levels.into_iter().enumerate() {
            let base = patch as u32 * 8192;
            if level == 0 {
                culls += 1;
                continue;
            }
            let width = level + 1;
            let q = |n: u32| (2 * n * 65536 + level) / (2 * level);
            let vertex = |x: u32, y: u32| base + y * width + x;
            let decode = |id: u32| {
                assert_eq!(id / 8192, patch as u32);
                assert!(id - base < width * width);
                (
                    i64::from(q((id - base) % width)),
                    i64::from(q((id - base) / width)),
                )
            };
            let mut area = 0;
            for y in 0..level {
                for x in 0..level {
                    let a = vertex(x, y);
                    let b = vertex(x + 1, y);
                    let c = vertex(x + 1, y + 1);
                    let d = vertex(x, y + 1);
                    for triangle in [[a, b, c], [c, d, a]] {
                        let [(ax, ay), (bx, by), (cx, cy)] = triangle.map(decode);
                        let twice = (bx - ax) * (cy - ay) - (cx - ax) * (by - ay);
                        assert!(twice > 0);
                        area += twice;
                        draw += 3;
                    }
                }
            }
            assert_eq!(area, 2i64 << 32);
            xy += 2 * width * width;
        }
        assert!(draw <= 98304);
        indices += draw;
        let [a, b, c, d] = levels;
        println!(
            "case={} levels={a},{b},{c},{d} indices={draw} pixels=4096",
            case + 1
        );
    }
    let patches = cases.len() * 4;
    let controls = patches * (6 + 4 + 32 * 2 * 4);
    println!("POLY_PASS cases={} patches={patches} culls={culls} controls={controls} coordinates={xy} indices={indices} pixels={}",cases.len(),cases.len()*64*64);
}
