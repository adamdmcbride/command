//! A world as it was a moment ago, for games that play steps again: quicker than a save, and only for the same world.
use super::{box3d, joint::Joint, land::Land, math::{Turn, V}, soft::Soft, water, Body, Kept, World};
use std::ffi::c_void;
use std::sync::Arc;

/// All of a world that changes but what Box3D has.
type Own = (V, Vec<Body>, Vec<u32>, Vec<Arc<Land>>, Vec<u32>, Vec<Joint>, Vec<(u32, u32)>, Vec<(u32, u32)>, Vec<Kept>, Vec<Option<Box<Soft>>>, Option<u32>, (V, V, f64, Vec<(u32, V, Turn)>));

pub struct Moment {
    own: Own,
    water: water::Moment,
    saved: *mut c_void,
    data: *const u8,
    size: usize,
}
impl Drop for Moment {
    fn drop(&mut self) {
        // Safe: it is this one's alone.
        unsafe { box3d::pb_drop(self.saved) };
    }
}

impl World {
    pub fn moment(&mut self) -> Moment {
        let own = (
            self.gravity, self.bodies.clone(), self.ours.clone(), self.lands.clone(), self.edged.clone(), self.joints.clone(), self.began.clone(),
            self.met.clone(), self.kept.clone(), self.softs.clone(), self.anchor, (self.wind, self.air, self.blown, self.put.clone()),
        );
        let (mut data, mut size) = (std::ptr::null(), 0);
        // Safe: the world is alive, and `saved` keeps the bytes.
        let saved = unsafe { box3d::pb_save(self.native, &mut data, &mut size, true) };
        Moment { own, water: self.water.moment(), saved, data, size }
    }

    /// Only for a moment of this same world.
    pub fn go_back(&mut self, to: &Moment) {
        // Safe: what its shapes look at is in `to`'s own list.
        let slots = unsafe { box3d::pb_load(self.native, to.data, to.size, true) };
        assert!(!slots.is_null(), "a moment can always be gone back to");
        unsafe { box3d::pb_drop_slots(slots) };
        (
            self.gravity, self.bodies, self.ours, self.lands, self.edged, self.joints, self.began, self.met, self.kept, self.softs, self.anchor,
            (self.wind, self.air, self.blown, self.put),
        ) = to.own.clone();
        self.water.go_back(&to.water);
    }
}

#[no_mangle]
pub unsafe extern "C" fn cp_moment(world: *mut World) -> *mut Moment {
    Box::into_raw(Box::new((*world).moment()))
}
#[no_mangle]
pub unsafe extern "C" fn cp_go_back(world: *mut World, to: *const Moment) {
    (*world).go_back(&*to);
}
#[no_mangle]
pub unsafe extern "C" fn cp_forget(moment: *mut Moment) {
    drop(Box::from_raw(moment));
}
