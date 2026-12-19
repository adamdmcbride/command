//! Walking picked from recordings (motion matching): five times a second, of all that was recorded, the moment whose feet are
//! most as a character's are now and that goes next most as it is to go. After Daniel Holden's (THIRD_PARTY.md).
use super::body::Rig;
use super::clip::Clip;
use super::retarget::{fit, retarget};
use super::{Bone, Place, Skeleton};
use crate::physics::math::{v, Turn, V};

/// O3DE's recordings of people (THIRD_PARTY.md), as `recorded/make.gd` writes them.
static PEOPLE: &[u8] = include_bytes!("recorded/people.bin");
const RATE: f32 = 20.0;
/// How long until a character looks for a better moment.
pub const WAIT: f32 = 0.2;
/// Frames from now that say where it goes: a third, two thirds and a whole second.
const AHEAD: [usize; 3] = [7, 13, 20];

const FEET: usize = 12;
const ALL: usize = FEET + 12;
/// What a moment is found by: where the feet are and how fast they go; where it stands at `AHEAD`, and which way it faces.
pub type Row = [f32; ALL];

struct Bytes(&'static [u8]);

impl Bytes {
    fn take<const N: usize>(&mut self) -> [u8; N] {
        let (first, rest) = self.0.split_at(N);
        self.0 = rest;
        first.try_into().unwrap()
    }
    fn byte(&mut self) -> usize {
        self.take::<1>()[0].into()
    }
    fn short(&mut self) -> f32 {
        f32::from(i16::from_le_bytes(self.take()))
    }
    fn float(&mut self) -> f32 {
        f32::from_le_bytes(self.take())
    }
}

/// The recordings, as clips for a person's bones.
pub fn people(skeleton: &Skeleton, rig: &Rig) -> Result<Vec<Clip>, String> {
    let mut bytes = Bytes(PEOPLE);
    let bones = (0..bytes.byte()).map(|_| {
        let name = (0..bytes.byte()).map(|_| bytes.byte() as u8 as char).collect();
        let parent = usize::try_from(i8::from_le_bytes(bytes.take())).ok();
        let [x, y, z, a, b, c, w] = std::array::from_fn(|_| bytes.float());
        Bone { name, parent, rest: Place { at: v(x, y, z), turn: Turn { v: v(a, b, c), w } }, thick: 0.05 }
    }).collect();
    let theirs = Skeleton::new(bones)?;
    let (about, size) = fit(&theirs, skeleton)?;
    (0..bytes.byte()).map(|i| {
        let frames = usize::from(u16::from_le_bytes(bytes.take()));
        let slowest = bytes.short() * 0.001 * size;
        let (mut poses, mut root) = (Vec::with_capacity(frames * theirs.bones.len()), Vec::with_capacity(frames));
        for _ in 0..frames {
            for (bone, its) in theirs.bones.iter().enumerate() {
                let at = if bone < 2 { v(bytes.short(), bytes.short(), bytes.short()) * 0.001 } else { its.rest.at };
                let turn = v(bytes.short(), bytes.short(), bytes.short()) * (1.0 / 32767.0);
                let place = Place { at, turn: Turn { v: turn, w: (1.0 - turn.len2()).max(0.0).sqrt() }.unit() };
                if bone == 0 {
                    root.push(Place { at: about.apply(v(at.x, 0.0, at.z)) * size, turn: about.after(place.turn).after(about.back()) });
                    poses.push(Place::NONE);
                } else {
                    poses.push(place);
                }
            }
        }
        let mut poses = retarget(&theirs, skeleton, &poses)?;
        // legs of other lengths: their feet are to come down to the ground
        let mut model = Vec::new();
        let mut lows: Vec<f32> = poses.chunks_exact(skeleton.bones.len()).map(|pose| {
            skeleton.model(pose, &mut model);
            rig.legs.iter().map(|leg| model[leg.end].at.y - skeleton.rest[leg.end].at.y).fold(f32::MAX, f32::min)
        }).collect();
        let rank = lows.len() / 5;
        let low = *lows.select_nth_unstable_by(rank, f32::total_cmp).1;
        poses.iter_mut().skip(rig.hips).step_by(skeleton.bones.len()).for_each(|hips| hips.at.y -= low);
        let mut clip = Clip::new(&format!("recorded {i}"), (frames - 1) as f32 / RATE, false, skeleton.bones.len(), poses)?;
        clip.set_root(root);
        clip.slowest = slowest;
        clip.find_planted(skeleton, rig);
        clip.say_steps();
        clip.thin(skeleton);
        Ok(clip)
    }).collect()
}

/// All moments that can be picked.
#[derive(Clone, Debug, Default)]
pub struct Book {
    /// The clip of each, and when in it.
    pub moments: Vec<(usize, f32)>,
    rows: Vec<Row>,
    /// In metres a second.
    pub fastest: f32,
    /// What evens out the parts of a row.
    scale: [f32; PARTS.len()],
}

const PARTS: [(std::ops::Range<usize>, f32); 4] = [(0..6, 1.0), (6..12, 1.0), (FEET..FEET + 6, 2.5), (FEET + 6..ALL, 2.0)];

/// Where the feet are and how they go, from two poses `dt` apart.
pub fn feet(rig: &Rig, now: &[Place], before: &[Place], dt: f32) -> [f32; FEET] {
    let mut row = [0.0; FEET];
    for (i, leg) in rig.legs.iter().take(2).enumerate() {
        let (at, going) = (now[leg.end].at, (now[leg.end].at - before[leg.end].at) * (1.0 / dt));
        row[i * 3..][..3].copy_from_slice(&[at.x, at.y, at.z]);
        row[6 + i * 3..][..3].copy_from_slice(&[going.x, going.y, going.z]);
    }
    row
}

impl Book {
    pub fn new(clips: &[Clip], picked: &[usize], skeleton: &Skeleton, rig: &Rig) -> Book {
        let mut book = Book::default();
        for &clip in picked {
            let (which, clip) = (clip, &clips[clip]);
            let last = clip.frames().saturating_sub(AHEAD[2] + 1);
            let frame_seconds = clip.seconds / (clip.frames() - 1).max(1) as f32;
            let model = |frame: usize| {
                let (mut pose, mut model) = (skeleton.pose(), Vec::new());
                clip.lay(clip.time(frame), 1.0, None, &mut pose);
                skeleton.model(&pose, &mut model);
                model
            };
            let mut now = model(0);
            for frame in 0..last {
                let next = model(frame + 1);
                let mut row = [0.0; ALL];
                row[..FEET].copy_from_slice(&feet(rig, &now, &now, frame_seconds));
                row[6..FEET].copy_from_slice(&feet(rig, &next, &now, frame_seconds)[6..]);
                for (i, ahead) in AHEAD.into_iter().enumerate() {
                    let gone = clip.moved(clip.time(frame), clip.time(frame + ahead));
                    let faces = gone.turn.apply(rig.front);
                    row[FEET + i * 2..][..2].copy_from_slice(&[gone.at.x, gone.at.z]);
                    row[FEET + 6 + i * 2..][..2].copy_from_slice(&[faces.x, faces.z]);
                }
                let fast = v(row[FEET + 4], 0.0, row[FEET + 5]).len();
                // nor what hands do at a face between two walks
                let busy = rig.arms.iter().any(|arm| next[arm.end].at.y > skeleton.rest[arm.top].at.y * 0.92);
                if fast >= clip.slowest && !busy {
                    book.rows.push(row);
                    book.moments.push((which, clip.time(frame)));
                    book.fastest = book.fastest.max(fast);
                }
                now = next;
            }
        }
        let count = book.rows.len().max(1) as f32;
        for (scale, (part, weight)) in book.scale.iter_mut().zip(PARTS) {
            let mut sum = 0.0;
            for k in part.clone() {
                let mean = book.rows.iter().map(|row| row[k]).sum::<f32>() / count;
                sum += book.rows.iter().map(|row| (row[k] - mean) * (row[k] - mean)).sum::<f32>() / count;
            }
            *scale = weight / sum.max(1e-6).sqrt();
        }
        for row in &mut book.rows {
            even(row, &book.scale);
        }
        book
    }

    /// The moment to go on from: `None`, where it is. `on`: the clip it plays, and when in it. `way` (metres a second) and `face`: told from
    /// where it stands.
    pub fn find(&self, feet: [f32; FEET], way: V, face: V, on: Option<(usize, f32)>) -> Option<(usize, f32)> {
        let here = on.and_then(|(clip, at)| self.near(clip, at));
        let mut want = [0.0; ALL];
        want[..FEET].copy_from_slice(&feet);
        for (i, ahead) in AHEAD.into_iter().enumerate() {
            let there = way * (ahead as f32 / RATE);
            want[FEET + i * 2..][..2].copy_from_slice(&[there.x, there.z]);
            want[FEET + 6 + i * 2..][..2].copy_from_slice(&[face.x, face.z]);
        }
        even(&mut want, &self.scale);
        if let Some(here) = here {
            want[..FEET].copy_from_slice(&self.rows[here][..FEET]);
        }
        let cost = |row: &Row| row.iter().zip(&want).map(|(a, b)| (a - b) * (a - b)).sum::<f32>();
        // what goes on as it was is worth a little
        let mut least = here.map_or(f32::MAX, |here| cost(&self.rows[here]) * 0.9 - 0.05);
        let mut best = None;
        for (i, row) in self.rows.iter().enumerate() {
            // where it goes first: that rules most out
            let mut sum = 0.0;
            for k in FEET..ALL {
                sum += (row[k] - want[k]) * (row[k] - want[k]);
            }
            if sum >= least {
                continue;
            }
            for k in 0..FEET {
                sum += (row[k] - want[k]) * (row[k] - want[k]);
            }
            if sum < least {
                (least, best) = (sum, Some(i));
            }
        }
        let best = best?;
        // a blink away is no better
        let blink = here.is_some_and(|here| self.moments[here].0 == self.moments[best].0 && here.abs_diff(best) < 4);
        if blink { None } else { Some(self.moments[best]) }
    }

    /// The row of a moment, if there is enough left of its clip.
    fn near(&self, clip: usize, at: f32) -> Option<usize> {
        let first = self.moments.partition_point(|one| *one < (clip, at));
        // a hundredth: less than a second of any
        self.moments.get(first).filter(|next| next.0 == clip && next.1 - at < 0.01).map(|_| first)
    }
}

fn even(row: &mut Row, scale: &[f32; PARTS.len()]) {
    for ((part, _), scale) in PARTS.into_iter().zip(scale) {
        row[part].iter_mut().for_each(|x| *x *= scale);
    }
}
