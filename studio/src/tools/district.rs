//! Architecture and street furniture share the landmark atlas and metre scale.
use super::*;

const LEAF: usize = 8;
const WATER: usize = 9;
const RED: usize = 10;
const PANE: usize = 11;

impl Mesh {
    // Rotate a solid in the facade plane, keeping its pivot fixed.
    fn bar(&mut self, pivot: Point, offset: Point, size: Point, angle: f32, paint: usize) {
        let (s, c) = angle.sin_cos();
        let [w, h, d] = size.map(|v| v * 0.5);
        let corners = |z: f32| {
            [[-w, -h], [w, -h], [w, h], [-w, h]].map(|[x, y]| {
                let (u, v) = (x + offset[0], y + offset[1]);
                [pivot[0] + u * c - v * s, pivot[1] + u * s + v * c, pivot[2] + offset[2] + z]
            })
        };
        let (p, q) = (corners(d), corners(-d));
        self.face(p, paint);
        self.face([q[3], q[2], q[1], q[0]], paint);
        for i in 0..4 {
            let j = (i + 1) % 4;
            self.face([p[i], q[i], q[j], p[j]], paint);
        }
    }

    fn lantern(&mut self, x: f32, y: f32, z: f32) {
        for (up, w, h, mat) in [
            (0., 0.18, 0.13, BRASS),
            (0.13, 0.37, 0.12, BEAM),
            (0.25, 0.44, 0.08, RED),
            (0.33, 0.52, 0.36, LAMP),
            (0.69, 0.44, 0.08, RED),
            (0.77, 0.37, 0.12, BEAM),
            (0.89, 0.06, 0.3, BRASS),
        ] {
            self.block([x, y + up, z], [w, h, w], mat);
        }
    }

    fn eaves(&mut self, y: f32, r: f32) {
        let rings = [
            [0.06, y, 0.],
            [r, y, 0.65],
            [r, y + 0.17, 0.65],
            [r * 0.6, y + 0.54, 0.1],
            [0.06, y + 2.1, 0.],
        ];
        for (pair, mat) in rings.windows(2).zip([BEAM, BRASS, ROOF, ROOF]) {
            self.band(pair[0], pair[1], false, mat);
        }
        self.block([0., y + 2., 0.], [0.26, 0.74, 0.26], BRASS);
    }

    fn gate(&mut self, h: f32, n: u8) {
        for s in [-1., 1.] {
            for (y, w, t, mat) in [
                (0., 1.15, 0.44, STONE),
                (0.44, 0.88, 0.85, BEAM),
                (1.29, 0.68, h - 1.29, RED),
                (1.29, 0.77, 0.13, BRASS),
                (h - 0.3, 1., 0.3, BEAM),
            ] {
                self.block([2.47 * s, y, 0.], [w, t, w], mat);
            }
            self.lantern(3.19 * s, h - 1.17, 0.);
            self.bar([3.48 * s, h + 0.38, 0.], [0.; 3], [1.59, 0.32, 1.15], s * 0.26, BEAM);
        }
        self.block([0., h, 0.], [7.69, 0.27, 0.89], RED);
        self.block([0., h + 0.26, 0.], [5.55, 0.29, 1.15], BEAM);
        self.block([0., h - 1.36, 0.], [7.1, 0.32, 0.44], RED);
        self.block([0., h - 1.04, 0.], [0.84, 1.04, 0.32], BRASS);
        self.block([0., h - 0.99, 0.], [0.72, 0.94, 0.35], WALL);
        for i in 0..16 {
            let x = (i as f32 - 7.5) * 0.3;
            self.bar(
                [x, h - 1.87 + x * x * 0.086, 0.],
                [0.; 3],
                [0.35, 0.105, 0.1],
                x * 0.172,
                BRASS,
            );
        }
        for i in 0..n {
            let x = 3.65 * (i as f32 / (n - 1) as f32 - 0.5);
            for k in 0..3 {
                self.bar(
                    [x + 0.07 * (k % 2) as f32, h - 1.95 + x * x * 0.086 - k as f32 * 0.15, 0.],
                    [0.; 3],
                    [0.14, 0.23, 0.04],
                    0.41,
                    PLASTER,
                );
            }
        }
    }

    fn stall(&mut self, bays: u8) {
        for x in [-3., 3.] {
            for z in [-1.5, 1.5] {
                self.block([x, 0., z], [0.19, 3.15, 0.19], BEAM);
                self.block([x, 0., z], [0.32, 0.34, 0.32], STONE);
            }
            self.lantern(x, 1.79, -2.);
        }
        for i in 0..13 {
            let x = (i as f32 - 6.) * 0.56;
            let cloth = if i % 2 == 0 { ROOF } else { PLASTER };
            for s in [-1., 1.] {
                let mut panel = [
                    [x - 0.28, 2.97, s * 2.45],
                    [x + 0.28, 2.97, s * 2.45],
                    [x + 0.28, 4., 0.],
                    [x - 0.28, 4., 0.],
                ];
                if s < 0. {
                    panel.reverse();
                }
                self.face(panel, cloth);
                panel.reverse();
                self.face(panel, BEAM);
                self.block([x, 2.53, 2.45 * s], [0.56, 0.45, 0.07], cloth);
            }
        }
        self.block([0., 3.95, 0.], [7.4, 0.16, 0.18], BEAM);
        self.block([0., 0., -1.38], [5.83, 0.91, 1.1], WALL);
        self.block([0., 0.91, -1.38], [6., 0.14, 1.31], BEAM);
        let pitch = 5.4 / bays as f32;
        for i in 0..bays {
            let x = (i as f32 + 0.5) * pitch - 2.7;
            self.block([x, 1.05, -1.38], [pitch - 0.08, 0.19, 1.12], STONE);
            for k in 0..9 {
                self.block(
                    [x + ((k % 3) as f32 - 1.) * 0.3, 1.24, -1.68 + (k / 3) as f32 * 0.3],
                    [0.26, 0.23, 0.26],
                    [LEAF, RED, BRASS][i as usize % 3],
                );
            }
        }
        self.block([0., 2.21, -2.51], [2.42, 0.84, 0.12], BRASS);
        self.block([0., 2.28, -2.53], [2.28, 0.7, 0.14], WALL);
        for x in [-0.6, 0., 0.6] {
            self.bar(
                [x, 2.63, -2.62],
                [0.; 3],
                [0.32, 0.32, 0.06],
                std::f32::consts::FRAC_PI_4,
                PLASTER,
            );
        }
    }

    fn basin(&mut self, well: bool) {
        let r = if well { 1.68 } else { 3.6 };
        for (a, b, paint) in [
            ([r, 0., 0.], [r, 0.94, 0.], STONE),
            ([r, 0.94, 0.], [r - 0.26, 0.94, 0.], PLASTER),
            ([r - 0.26, 0.94, 0.], [r - 0.26, 0.68, 0.], STONE),
            ([r - 0.26, 0.68, 0.], [0.02, 0.68, 0.], WATER),
        ] {
            self.band(a, b, true, paint);
        }
        if well {
            for x in [-1.53, 1.53] {
                self.block([x, 0.94, 0.], [0.25, 2.55, 0.25], WALL);
            }
            self.block([0., 2.31, 0.], [3.97, 0.23, 0.23], BEAM);
            self.block([0.55, 1.23, 0.], [0.06, 1.1, 0.06], BRASS);
            self.block([0.55, 1., 0.], [0.44, 0.49, 0.44], BEAM);
            self.eaves(3.41, 2.17);
        } else {
            for i in 0..3 {
                let y = 0.68 + i as f32 * 1.25;
                let r = 2.22 - 0.77 * i as f32;
                self.band([0.31, y, 0.], [0.29, y + 0.63, 0.], true, STONE);
                self.band([0.29, y + 0.63, 0.], [r, y + 1.25, 0.], true, WALL);
                self.band([r, y + 1.25, 0.], [0.02, y + 1.25, 0.], true, WATER);
                for k in 0..8 {
                    let (s, c) = (std::f32::consts::FRAC_PI_4 * k as f32).sin_cos();
                    self.block([r * s, y, r * c], [0.09, 1.25, 0.09], WATER);
                }
            }
        }
    }
}

impl Design {
    pub(super) fn district(&self, m: &mut Mesh) -> bool {
        let h = 4.62 + 0.42 * self.stories as f32;
        match self.kind {
            "torii" => m.gate(h, self.bays),
            "market" => m.stall(self.bays),
            "well" | "fountain" => m.basin(self.kind == "well"),
            "shrine" | "pavilion" | "machiya" => {
                for (r, y, dy, paint) in [(3.43, 0., 0.34, STONE), (3.2, 0.34, 0.32, BEAM), (3.27, 0.66, 0.14, WALL)] {
                    m.block([0., y, 0.], [2. * r, dy, 2. * r], paint);
                }
                for i in 0..3 {
                    m.block([0., 0., -3.43 - i as f32 * 0.3], [2.65, 0.6 - i as f32 * 0.2, 0.35], STONE);
                }
                for s in [-1., 1.] {
                    for t in [-1., 1.] {
                        m.block([2.7 * s, 0.8, 2.7 * t], [0.36, h - 0.8, 0.36], RED);
                        m.block([2.7 * s, h - 0.52, 2.7 * t], [0.66, 0.34, 0.66], BRASS);
                        m.lantern(2.15 * s, h - 1.18, 3.1 * t);
                    }
                    m.block([0., h - 0.24, 2.7 * s], [7., 0.28, 0.37], BEAM);
                    m.block([2.7 * s, h - 0.24, 0.], [0.37, 0.28, 7.], BEAM);
                    for k in 0..12 {
                        m.block([3.15 * s, 0.8, k as f32 * 0.55 - 3.025], [0.1, 1., 0.1], RED);
                    }
                    m.block([3.15 * s, 1.78, 0.], [0.2, 0.14, 6.42], RED);
                }
                if self.kind != "pavilion" {
                    m.block([0., 0.8, 0.], [4.28, h - 0.8, 4.28], PLASTER);
                    for i in -2..=2 {
                        let x = i as f32 * 0.82;
                        m.block([x, 0.81, -2.18], [0.8, h - 1., 0.16], BEAM);
                        m.block([x, 1., -2.28], [0.68, h - 1.6, 0.08], if i == 0 { WALL } else { GLASS });
                    }
                    for s in [-1., 1.] {
                        for i in -1..=1 {
                            let t = i as f32 * 1.34;
                            m.block([2.15 * s, 1.34, t], [0.15, h - 2., 1.28], BEAM);
                            m.block([2.23 * s, 1.51, t], [0.07, h - 2.34, 1.12], GLASS);
                            if s > 0. {
                                m.block([t, 1.34, 2.15], [1.28, h - 2., 0.15], BEAM);
                                m.block([t, 1.51, 2.23], [1.12, h - 2.34, 0.07], GLASS);
                            }
                        }
                    }
                    if self.kind == "shrine" {
                        m.eaves(h + 1.64, 2.12);
                    } else {
                        // Split shop curtain and laundry on a sagging line facing the lane.
                        m.block([0., 3.83, -2.71], [4.5, 0.12, 0.24], BEAM);
                        for i in -3..=3 {
                            let x = i as f32 * 0.57;
                            m.block([x, 2.78, -2.71], [0.53, 1.06, 0.08], if i % 2 == 0 { ROOF } else { WALL });
                            m.bar(
                                [x, 3.32, -2.77],
                                [0.; 3],
                                [0.23, 0.23, 0.04],
                                std::f32::consts::FRAC_PI_4,
                                PLASTER,
                            );
                        }
                        for i in -4..=4 {
                            let x = i as f32 * 0.6;
                            let y = 3.36 + x * x * 0.085;
                            let a = 0.17 * x;
                            m.bar([x, y, 2.76], [0.; 3], [0.67, 0.046, 0.04], a, BEAM);
                            if i % 2 == 0 {
                                m.bar(
                                    [x, y, 2.76],
                                    [0., -0.49, 0.],
                                    [0.73, 1., 0.06],
                                    a,
                                    [ROOF, PLASTER, RED, WALL, PLASTER][((i + 4) / 2) as usize],
                                );
                            }
                        }
                    }
                }
                m.eaves(h, 4.16);
            }
            "cottage" | "greenhouse" => {
                let glass = self.kind == "greenhouse";
                let paint = if glass { PANE } else { WALL };
                let rise: f32 = if glass { 1.55 } else { 2.85 };
                let angle = (rise / 3.5).atan();
                m.block([0., 0., 0.], [6.5, 0.52, 5.85], STONE);
                m.block([0., 0.52, 0.], [6.32, 3., 5.68], paint);
                for i in 0..18 {
                    let t = i as f32 / 18.;
                    m.block([0., 3.52 + t * rise, 0.], [6.32 * (1. - t), rise / 18., 5.68], paint);
                }
                for s in [-1., 1.] {
                    let p = [s * 1.75, 3.49 + rise * 0.5, 0.];
                    m.bar(
                        p,
                        [0.; 3],
                        [3.5 / angle.cos() + 0.45, 0.26, 6.46],
                        -s * angle,
                        if glass { PANE } else { ROOF },
                    );
                    for i in 0..=self.bays {
                        let z = 5.62 * (i as f32 / self.bays as f32 - 0.5);
                        m.block([s * 3.16, 0.5, z], [0.17, 3., 0.16], BEAM);
                        m.bar(p, [0., 0.12, z], [3.5 / angle.cos() + 0.53, 0.15, 0.15], -s * angle, BEAM);
                    }
                    for t in [-1., 1.] {
                        m.block([s * 1.97, 1.21, t * 2.86], [1.58, 1.7, 0.17], BEAM);
                        m.block([s * 1.97, 1.33, t * 2.95], [1.34, 1.46, 0.1], GLASS);
                        m.block([s * 1.97, 1.11, t * 3.04], [1.71, 0.25, 0.41], LEAF);
                    }
                }
                m.block([0., 0., -2.96], [1.5, 2.72, 0.21], BEAM);
                m.block([0., 3.44, 0.], [6.95, 0.21, 6.14], BEAM);
                if !glass {
                    m.block([2., 4.2, 1.32], [0.76, 2.54, 0.76], STONE);
                    m.block([2., 6.74, 1.32], [0.94, 0.24, 0.94], ROOF);
                }
            }
            "clocktower" | "windmill" => {
                let mill = self.kind == "windmill";
                let y = h + 2.;
                m.band([2.75, 0., 0.], [1.99, y, 0.], mill, WALL);
                m.band([1.99, y, 0.], [2.41, y + 0.21, 0.], mill, BEAM);
                m.band([2.41, y + 0.21, 0.], [0.04, y + 2.86, 0.], mill, ROOF);
                m.block([0., 0., -2.57], [1.32, 2.45, 0.48], BEAM);
                let hub = [0., y - 1.75, -2.65];
                if mill {
                    for k in 0..4 {
                        let a = k as f32 * std::f32::consts::FRAC_PI_2 + 0.53;
                        m.bar(hub, [0., 2.17, 0.], [0.17, 4.34, 0.18], a, BEAM);
                        m.bar(hub, [0.56, 2.79, 0.], [1., 3.1, 0.1], a, PLASTER);
                        for j in 0..6 {
                            m.bar(hub, [0.51, 1.27 + j as f32 * 0.61, -0.06], [1.11, 0.07, 0.1], a, BEAM);
                        }
                    }
                    m.block([0., y - 2., -2.29], [0.53, 0.53, 1.25], BRASS);
                } else {
                    m.block([0., y - 3.3, -2.25], [3.17, 3.17, 0.93], PLASTER);
                    for k in 0..12 {
                        m.bar(
                            hub,
                            [0., 1.26, -0.12],
                            [0.13, 0.32, 0.09],
                            k as f32 * std::f32::consts::PI / 6.,
                            BEAM,
                        );
                    }
                    m.bar(hub, [0., 0.54, -0.19], [0.08, 1.35, 0.12], 1.1, BEAM);
                    m.bar(hub, [0., 0.36, -0.28], [0.12, 0.96, 0.12], -0.97, BEAM);
                }
            }
            _ => return false,
        }
        true
    }
}
