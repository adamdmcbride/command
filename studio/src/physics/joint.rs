//! What ties two bodies together.
#[derive(Clone, Copy, Debug, PartialEq)]
pub enum Kind {
    /// One point of each stays together; they turn freely about it.
    Ball,
    /// As a ball, and turning only about one axis.
    Hinge,
    /// As if glued.
    Weld,
    /// No farther apart than this.
    Rope(f32),
    /// Just this far apart.
    Rod(f32),
}

#[derive(Clone)]
pub struct Joint {
    pub a: u32,
    pub b: u32,
    /// A hinge's motor: radians a second, and the most it can twist (N m; 0 for none).
    pub motor_speed: f32,
    pub motor_twist: f32,
    /// What Box3D knows of it.
    pub(super) told: (f32, f32),
    pub(super) native: u64,
    pub(super) alive: bool,
}
