//! The coarse map that ways are first looked for on: the ground in blocks of 16 by 16 cells, the gates between blocks, and how far it is
//! from each gate of a block to each other. (Hierarchical A*: Botea, Müller and Schaeffer, 2004.) A block is made when a search first
//! comes to it; a change to the ground only throws the blocks it touches away.
use super::{Map, Node, NOWHERE};
use std::{cmp::Reverse, collections::BinaryHeap};

pub const BLOCK: usize = 16;
/// The cost of a cell, finer than a search of cells counts it, for distances as the crow flies.
pub const CELL: u32 = 100;
/// What making a block costs, as places looked at.
pub const MADE: usize = 300;
const FAR: u32 = u32::MAX;
const NO: u16 = u16::MAX;
/// Right, down, left, up, and between each and the next.
const WAYS: [(i32, i32); 8] = [(1, 0), (0, 1), (-1, 0), (0, -1), (1, 1), (-1, 1), (-1, -1), (1, -1)];

/// Both the steps and the terrain cost stay valid until the block is discarded.
#[derive(Clone)]
struct Steps {
    to: [u16; 8],
    cost: u8,
}

#[derive(Clone)]
pub struct Block {
    /// In order.
    pub gates: Vec<Node>,
    /// The cost from each gate to each.
    far: Vec<u32>,
    /// Out of the block by a gate or a link: which gate, to where, the cost. In order.
    pub across: Vec<(u32, Node, u32)>,
    /// Where one steps from each floor of the block, the eight ways; none if all of it is one open floor.
    sides: Vec<Steps>,
    cost: u32,
    pub known: bool,
}

impl Block {
    pub fn far(&self, gate: usize) -> &[u32] {
        &self.far[gate * self.gates.len()..][..self.gates.len()]
    }
}

/// No more than any way between two floors costs.
pub fn guess(map: &Map, a: Node, b: Node) -> u32 {
    let ((ax, az), (bx, bz)) = (map.column(a), map.column(b));
    let (x, z) = (ax.abs_diff(bx) as f32, az.abs_diff(bz) as f32);
    ((x * x + z * z).sqrt() * CELL as f32) as u32
}

impl Map {
    pub(super) fn blocks(&self) -> usize {
        self.wide.div_ceil(BLOCK) * self.deep.div_ceil(BLOCK)
    }

    pub(super) fn block_of(&self, n: Node) -> usize {
        let (x, z) = self.column(n);
        z / BLOCK * self.wide.div_ceil(BLOCK) + x / BLOCK
    }

    pub(super) fn block(&self, s: usize, b: usize) -> &Block {
        self.sizes[s].blocks[b].get_or_init(|| self.make_block(s, b))
    }

    /// Says that a block is made, once all threads are done: so each counts the same work, whichever of them made it.
    pub(super) fn know(&mut self, s: usize, b: usize) {
        self.sizes[s].blocks[b].get_mut().into_iter().for_each(|block| block.known = true);
    }

    /// No place of a block is nearer to a floor.
    pub(super) fn least(&self, b: usize, n: Node) -> u32 {
        let [x0, z0, x1, z1] = self.cells_of(b);
        let (x, z) = self.column(n);
        let near = (z.clamp(z0, z1 - 1) * self.wide + x.clamp(x0, x1 - 1)) * self.layers;
        guess(self, near as Node, n)
    }

    /// The floors of a block that one comes to inside it from others.
    pub(super) fn reached(&self, s: usize, b: usize, from: impl Iterator<Item = Node>) -> Vec<Node> {
        let block = self.block(s, b);
        if block.sides.is_empty() {
            let [x0, z0, x1, z1] = self.cells_of(b);
            return (0..(x1 - x0) * (z1 - z0)).map(|i| self.global(b, i * self.layers)).collect();
        }
        let (far, _) = self.inside(b, block, from, None);
        (0..far.len()).filter(|i| far[*i] != FAR).map(|i| self.global(b, i)).collect()
    }

    /// Throws away the blocks that a part of the ground reaches into.
    pub(super) fn drop_blocks(&mut self, s: usize, [x0, z0, x1, z1]: [usize; 4]) {
        let across = self.wide.div_ceil(BLOCK);
        for z in z0.saturating_sub(1) / BLOCK..=(z1 + 1).min(self.deep - 1) / BLOCK {
            for x in x0.saturating_sub(1) / BLOCK..=(x1 + 1).min(self.wide - 1) / BLOCK {
                self.sizes[s].blocks[z * across + x].take();
            }
        }
    }

    /// The cells of a block: its low corner, and the one past its high one.
    fn cells_of(&self, b: usize) -> [usize; 4] {
        let across = self.wide.div_ceil(BLOCK);
        let (x, z) = (b % across * BLOCK, b / across * BLOCK);
        [x, z, (x + BLOCK).min(self.wide), (z + BLOCK).min(self.deep)]
    }

    fn step_open(&self, s: usize, n: Node, dx: i32, dz: i32) -> Option<Node> {
        let sized = &self.sizes[s];
        self.next(&sized.size, n, dx, dz).filter(|m| sized.open[*m as usize] > 0)
    }

    fn cost_at(&self, n: Node) -> u32 {
        u32::from(self.cost[n as usize / self.layers])
    }

    fn make_block(&self, s: usize, b: usize) -> Block {
        let [x0, z0, x1, z1] = self.cells_of(b);
        let floors = || (z0..z1).flat_map(move |z| (z * self.wide + x0) * self.layers..(z * self.wide + x1) * self.layers).map(|n| n as Node);
        let sized = &self.sizes[s];
        let mut across: Vec<(Node, Node, u32)> = Vec::new();
        for (x, z, dx, dz) in [(x0, z0, -1, 0), (x1 - 1, z0, 1, 0), (x0, z0, 0, -1), (x0, z1 - 1, 0, 1)] {
            self.find_gates(s, [x, z, if dx == 0 { x1 } else { x + 1 }, if dz == 0 { z1 } else { z + 1 }], dx, dz, &mut across);
        }
        let mut gates: Vec<Node> = across.iter().map(|gate| gate.0).collect();
        for &(from, to, _, cost) in &sized.hops {
            if self.block_of(from) == b {
                across.push((from, to, cost * CELL / 10));
                gates.push(from);
            }
            if self.block_of(to) == b {
                gates.push(to);
            }
        }
        across.sort_unstable();
        gates.sort_unstable();
        gates.dedup();
        // one open floor, all of it?
        let first = (z0 * self.wide + x0) * self.layers;
        let cost = self.cost_at(first as Node);
        let plain = floors().all(|n| {
            let layer = n as usize % self.layers;
            if layer > 0 {
                return sized.open[n as usize] == 0;
            }
            let (x, z) = self.column(n);
            sized.open[n as usize] == 2 && self.cost_at(n) == cost
                && (x + 1 == x1 || self.next(&sized.size, n, 1, 0) == Some(n + self.layers as Node))
                && (z + 1 == z1 || self.next(&sized.size, n, 0, 1) == Some(n + (self.wide * self.layers) as Node))
        });
        let across = across.into_iter().map(|(from, to, cost)| (gates.binary_search(&from).unwrap_or(0) as u32, to, cost)).collect();
        let mut block = Block { gates, far: Vec::new(), across, sides: Vec::new(), cost, known: false };
        if !plain {
            block.sides = floors().map(|n| Steps {
                to: if sized.open[n as usize] > 0 { self.sides(s, b, n) } else { [NO; 8] },
                cost: self.cost[n as usize / self.layers],
            }).collect();
        }
        let count = block.gates.len();
        block.far = vec![FAR; count * count];
        for i in 0..count {
            // there is as far as back
            let row = self.ways(s, b, &block, block.gates[i], &block.gates[i..]);
            for (k, cost) in row.into_iter().enumerate() {
                (block.far[i * count + i + k], block.far[(i + k) * count + i]) = (cost, cost);
            }
        }
        block
    }

    /// The gates from the cells of one side of a block to the block beside it.
    fn find_gates(&self, s: usize, [x0, z0, x1, z1]: [usize; 4], dx: i32, dz: i32, gates: &mut Vec<(Node, Node, u32)>) {
        let (along_x, along_z) = (dz.abs(), dx.abs());
        // each opening, as the pairs of floors across it
        let mut openings: Vec<Vec<(usize, Node, Node)>> = Vec::new();
        for z in z0..z1 {
            for x in x0..x1 {
                let first = (z * self.wide + x) * self.layers;
                for a in (first..first + self.layers).map(|n| n as Node).filter(|n| self.sizes[s].open[*n as usize] > 0) {
                    let Some(b) = self.step_open(s, a, dx, dz).filter(|b| self.next(&self.sizes[s].size, *b, -dx, -dz) == Some(a)) else { continue };
                    let k = x - x0 + z - z0;
                    let goes_on = |opening: &&mut Vec<(usize, Node, Node)>| opening.last().is_some_and(|&(last, p, q)| {
                        last + 1 == k && self.step_open(s, p, along_x, along_z) == Some(a) && self.step_open(s, q, along_x, along_z) == Some(b)
                    });
                    match openings.iter_mut().find(goes_on) {
                        Some(opening) => opening.push((k, a, b)),
                        None => openings.push(vec![(k, a, b)]),
                    }
                }
            }
        }
        for opening in openings {
            let (low, high) = (opening[0].0, opening[opening.len() - 1].0);
            let mut put = |k: usize| {
                let (_, a, b) = opening[k - low];
                gates.push((a, b, (self.cost_at(a) + self.cost_at(b)) * CELL / 2));
            };
            // at its ends, where one turns round a wall, and now and then between
            if high - low < 3 {
                put((low + high) / 2);
                continue;
            }
            let (end, start) = (high + 1 < BLOCK, low > 0);
            if start {
                put(low);
            }
            if end {
                put(high);
            }
            (low..=high).filter(|k| k % 5 == 2 && (!start || *k > low + 1) && (!end || *k + 1 < high)).for_each(put);
        }
    }

    fn local(&self, b: usize, n: Node) -> usize {
        let [x0, z0, x1, _] = self.cells_of(b);
        let (x, z) = self.column(n);
        ((z - z0) * (x1 - x0) + x - x0) * self.layers + n as usize % self.layers
    }

    fn global(&self, b: usize, i: usize) -> Node {
        let [x0, z0, x1, _] = self.cells_of(b);
        let (column, layer) = (i / self.layers, i % self.layers);
        (((z0 + column / (x1 - x0)) * self.wide + x0 + column % (x1 - x0)) * self.layers + layer) as Node
    }

    fn sides(&self, s: usize, b: usize, n: Node) -> [u16; 8] {
        let [x0, z0, x1, z1] = self.cells_of(b);
        let mut sides = [NOWHERE; 8];
        for i in 0..8 {
            let (dx, dz) = WAYS[i];
            sides[i] = if i < 4 { self.step_open(s, n, dx, dz) } else {
                // cornerwise only where one can go round both ways
                let (p, q) = (sides[i - 4], sides[(i - 3) % 4]);
                let ((px, pz), (qx, qz)) = (WAYS[i - 4], WAYS[(i - 3) % 4]);
                if p == NOWHERE || q == NOWHERE { None } else {
                    self.step_open(s, p, qx, qz).filter(|m| self.step_open(s, q, px, pz) == Some(*m))
                }
            }.unwrap_or(NOWHERE);
        }
        sides.map(|m| {
            if m == NOWHERE {
                return NO;
            }
            let (x, z) = self.column(m);
            if x < x0 || x >= x1 || z < z0 || z >= z1 { NO } else { self.local(b, m) as u16 }
        })
    }

    /// Dijkstra's inside a block: the cost from some floors to each, or until it is at `to`, and where each is come to from.
    fn inside(&self, b: usize, block: &Block, from: impl Iterator<Item = Node>, to: Option<Node>) -> (Vec<u32>, Vec<u16>) {
        let mut far = vec![FAR; block.sides.len()];
        let mut back = if to.is_some() { vec![NO; block.sides.len()] } else { Vec::new() };
        let mut heap = BinaryHeap::new();
        let to = to.map(|n| self.local(b, n) as u16);
        for n in from {
            let start = self.local(b, n);
            far[start] = 0;
            heap.push(Reverse((0, start as u16)));
        }
        while let Some(Reverse((sum, i))) = heap.pop() {
            if to == Some(i) {
                break;
            }
            let i = i as usize;
            if sum > far[i] {
                continue;
            }
            let steps = &block.sides[i];
            for (k, &m) in steps.to.iter().enumerate().filter(|(_, m)| **m != NO) {
                let cost = u32::from(steps.cost) + u32::from(block.sides[m as usize].cost);
                let price = if k < 4 { CELL / 2 } else { CELL * 7 / 10 } * cost;
                if sum + price < far[m as usize] {
                    far[m as usize] = sum + price;
                    if to.is_some() {
                        back[m as usize] = i as u16;
                    }
                    heap.push(Reverse((sum + price, m)));
                }
            }
        }
        (far, back)
    }

    /// The cost inside a block from one floor to others; `u32::MAX`: no way.
    pub(super) fn ways(&self, s: usize, b: usize, block: &Block, from: Node, to: &[Node]) -> Vec<u32> {
        let cost = self.cost_at(from);
        if block.sides.is_empty() {
            return to.iter().map(|&m| guess(self, from, m) * block.cost).collect();
        }
        let mut far: Option<Vec<u32>> = None;
        to.iter().map(|&m| {
            if self.walk(s, from, self.place(from), self.place(m), true) == Some(m) {
                return guess(self, from, m) * cost;
            }
            far.get_or_insert_with(|| self.inside(b, block, [from].into_iter(), None).0)[self.local(b, m)]
        }).collect()
    }

    /// The floors on the way from one to another inside a block, without the first; false if there is no way.
    pub(super) fn way_inside(&self, s: usize, b: usize, from: Node, to: Node, way: &mut Vec<Node>) -> bool {
        let block = self.block(s, b);
        if block.sides.is_empty() || self.walk(s, from, self.place(from), self.place(to), false) == Some(to) {
            way.push(to);
            return true;
        }
        let (far, back) = self.inside(b, block, [from].into_iter(), Some(to));
        let mut i = self.local(b, to);
        if far[i] == FAR {
            return false;
        }
        let first = way.len();
        while far[i] > 0 {
            way.push(self.global(b, i));
            i = back[i] as usize;
        }
        way[first..].reverse();
        true
    }
}
