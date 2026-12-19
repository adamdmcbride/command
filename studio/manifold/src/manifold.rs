// Copyright 2026 Lars Brubaker
//
// Licensed under the Apache License, Version 2.0 (the "License");
// you may not use this file except in compliance with the License.
// You may obtain a copy of the License at
//
//      http://www.apache.org/licenses/LICENSE-2.0
//
// Unless required by applicable law or agreed to in writing, software
// distributed under the License is distributed on an "AS IS" BASIS,
// WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
// See the License for the specific language governing permissions and
// limitations under the License.

// manifold.rs: the public `Manifold` handle, cut down for the Command Engine Studio to what a boolean needs: in from a
// mesh (manifold_meshgl.rs), the boolean, and out to one (manifold_meshgl_export.rs). Upstream's has much more.

use crate::impl_mesh::ManifoldImpl;
use crate::types::{BooleanEngine, Error, OpType};

#[derive(Clone)]
pub struct Manifold {
    imp: ManifoldImpl,
}

impl Manifold {
    /// Create an empty manifold with a specific error status.
    pub fn make_empty(status: Error) -> Self {
        let mut imp = ManifoldImpl::new();
        imp.make_empty(status);
        Self { imp }
    }

    pub fn empty() -> Self {
        Self::from_impl(ManifoldImpl::new())
    }

    pub fn is_empty(&self) -> bool {
        self.imp.is_empty()
    }

    pub fn from_impl(imp: ManifoldImpl) -> Self {
        Self { imp }
    }

    pub fn into_impl(self) -> ManifoldImpl {
        self.imp
    }

    pub fn status(&self) -> Error {
        self.imp.status
    }

    /// (Not in upstream.) The caller knows that it does not pass through itself.
    pub fn is_clean(&self) {
        self.imp.self_intersects.set(false);
    }

    pub fn boolean_with_engine(&self, other: &Self, op: OpType, engine: BooleanEngine) -> Self {
        Self::from_impl(crate::boolean3::boolean_dispatch(&self.imp, &other.imp, op, engine, None))
    }
}

#[path = "manifold_meshgl.rs"]
mod meshgl;
pub(crate) use meshgl::AssembledRefs;

#[path = "manifold_meshgl_export.rs"]
mod meshgl_export;
