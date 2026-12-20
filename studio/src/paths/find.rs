//! Finding the way: one search for each who asks (A*, on the coarse map), and fields that lead everyone to one place (Dijkstra's, on
//! the cells).
use super::{coarse, Map, Node, NOWHERE};
use crate::physics::{math::V, pool};
use std::cmp::Reverse;
use std::collections::{BinaryHeap, VecDeque};

/// Searches at work at the same time.
const SLOTS: usize = 8;
/// The fewest places a search looks at in one go.
const SHARE: usize = 256;
/// What a way costs besides its search, as places looked at.
const ENDS: usize = 300;
pub const NO_LINK: u32 = u32::MAX;

/// A place on the way, and the link that leads to it, if one does.
#[derive(Clone, Copy, Debug, PartialEq)]
pub struct Point {
    pub at: V,
    pub link: u32,
}

/// `whole`: it gets there. If not, it leads as near as one can get.
#[derive(Clone, Debug, PartialEq)]
pub struct Route {
    pub points: Vec<Point>,
    pub whole: bool,
}

impl Route {
    pub fn len(&self) -> f32 {
        self.points.windows(2).map(|pair| (pair[1].at - pair[0].at).len()).sum()
    }
    pub fn is_empty(&self) -> bool {
        self.points.is_empty()
    }
}

/// No more than any way between two floors costs: 10 for a cell, 14 cornerwise.
pub fn guess(map: &Map, a: Node, b: Node) -> u32 {
    let ((ax, az), (bx, bz)) = (map.column(a), map.column(b));
    let (x, z) = (ax.abs_diff(bx) as u32, az.abs_diff(bz) as u32);
    10 * x.max(z) + 4 * x.min(z)
}

#[derive(Clone, Copy, Debug, PartialEq)]
enum Kind {
    /// From gate to gate of the coarse map.
    Coarse,
    /// From cell to cell.
    Fine,
}

/// A search: from a floor to another, or, with no target, from a place to everywhere (and then links are taken backwards).
#[derive(Clone)]
struct Search {
    kind: Kind,
    size: usize,
    begin: Node,
    target: Node,
    target_block: usize,
    cost: Vec<u32>,
    from: Vec<Node>,
    seen: Vec<Node>,
    heap: BinaryHeap<Reverse<(u32, u32, Node)>>,
    best: (u32, Node),
    /// The cost to the target from each gate of its block, in their order.
    last: Vec<u32>,
    /// The map that was for.
    version: u32,
    /// The blocks it was, for all it knows, the first to come to.
    made: Vec<usize>,
    done: bool,
}

impl Search {
    fn new() -> Search {
        Search { kind: Kind::Fine, size: 0, begin: 0, target: 0, target_block: 0, cost: Vec::new(), from: Vec::new(), seen: Vec::new(), heap: BinaryHeap::new(), best: (0, 0), last: Vec::new(), version: 0, made: Vec::new(), done: false }
    }

    fn start(&mut self, map: &Map, kind: Kind, size: usize, begin: Node, target: Node) {
        for &n in &self.seen {
            self.cost[n as usize] = u32::MAX;
        }
        self.cost.resize(map.floors.len(), u32::MAX);
        self.from.resize(map.floors.len(), NOWHERE);
        self.seen.clear();
        self.heap.clear();
        (self.kind, self.size, self.begin, self.target, self.done) = (kind, size, begin, target, false);
        self.best = (u32::MAX, begin);
        if kind == Kind::Coarse {
            self.aim(map);
        }
        self.offer(map, begin, 0, NOWHERE);
    }

    /// Finds how far the target is from the gates round it.
    fn aim(&mut self, map: &Map) {
        self.target_block = map.block_of(self.target);
        let block = map.block(self.size, self.target_block);
        self.last = map.ways(self.size, self.target_block, block, self.target, &block.gates);
        self.version = map.version;
    }

    fn offer(&mut self, map: &Map, n: Node, cost: u32, from: Node) {
        let old = &mut self.cost[n as usize];
        if cost < *old {
            if *old == u32::MAX {
                self.seen.push(n);
            }
            *old = cost;
            self.from[n as usize] = from;
            let left = match self.kind {
                _ if self.target == NOWHERE => 0,
                Kind::Coarse => coarse::guess(map, n, self.target) / 10 * 11,
                Kind::Fine => guess(map, n, self.target),
            };
            self.heap.push(Reverse((cost + left, left, n)));
        }
    }

    fn run(&mut self, map: &Map, most: usize) -> usize {
        match self.kind {
            Kind::Coarse => self.run_coarse(map, most),
            Kind::Fine => self.run_fine(map, most),
        }
    }

    /// Looks at so many gates; returns how many, each counted as four places. A way is a list of the gates it comes into blocks by.
    fn run_coarse(&mut self, map: &Map, most: usize) -> usize {
        let mut looked = 0;
        if self.version != map.version {
            self.aim(map);
        }
        while looked < most {
            let Some(Reverse((sum, left, n))) = self.heap.pop() else {
                self.done = true;
                break;
            };
            let cost = sum - left;
            if cost > self.cost[n as usize] {
                continue;
            }
            looked += 4;
            if n == self.target {
                self.done = true;
                break;
            }
            let b = map.block_of(n);
            let block = map.block(self.size, b);
            if !block.known {
                looked += coarse::MADE;
                self.made.push(b);
            }
            let gate = block.gates.binary_search(&n);
            let whole: Vec<u32>;
            let far = match gate {
                Ok(gate) => block.far(gate),
                Err(_) => {
                    whole = map.ways(self.size, b, block, n, &block.gates);
                    &whole
                }
            };
            for &(gate, to, price) in &block.across {
                if far[gate as usize] != u32::MAX && cost + far[gate as usize] + price < self.cost[to as usize] {
                    self.offer(map, to, cost + far[gate as usize] + price, n);
                }
            }
            if b == self.target_block {
                let price = match gate {
                    Ok(gate) => self.last.get(gate).copied().unwrap_or(u32::MAX),
                    Err(_) => map.ways(self.size, b, block, n, &[self.target])[0],
                };
                if price != u32::MAX {
                    self.offer(map, self.target, cost + price, n);
                }
            }
        }
        looked
    }

    /// After a search that found no way: the floor nearest the target of all that one can come to.
    fn nearest(&self, map: &Map) -> Node {
        let mut blocks: Vec<(u32, usize, Node)> = self.seen.iter().map(|&n| (map.block_of(n), n)).map(|(b, n)| (map.least(b, self.target), b, n)).collect();
        blocks.sort_unstable();
        let mut best = (u32::MAX, self.begin);
        for all in blocks.chunk_by(|p, q| p.1 == q.1) {
            if all[0].0 > best.0 {
                break;
            }
            for n in map.reached(self.size, all[0].1, all.iter().map(|one| one.2)) {
                best = best.min((coarse::guess(map, n, self.target), n));
            }
        }
        best.1
    }

    /// Looks at so many places; returns how many it did.
    fn run_fine(&mut self, map: &Map, most: usize) -> usize {
        let sized = &map.sizes[self.size];
        let open = |n: &Node| sized.open[*n as usize] > 0;
        let mut looked = 0;
        while looked < most {
            let Some(Reverse((sum, left, n))) = self.heap.pop() else {
                self.done = true;
                break;
            };
            let cost = sum - left;
            if cost > self.cost[n as usize] {
                continue;
            }
            looked += 1;
            if left < self.best.0 {
                self.best = (left, n);
            }
            if n == self.target {
                self.done = true;
                break;
            }
            let price = |m: Node| u32::from(map.cost[n as usize / map.layers]) + u32::from(map.cost[m as usize / map.layers]);
            let step = |n: Node, dx: i32, dz: i32| map.next(&sized.size, n, dx, dz).filter(open);
            let sides = [step(n, 1, 0), step(n, 0, 1), step(n, -1, 0), step(n, 0, -1)];
            for m in sides.into_iter().flatten() {
                self.offer(map, m, cost + 5 * price(m), n);
            }
            for (i, j, dx, dz) in [(0, 1, 1, 1), (2, 1, -1, 1), (2, 3, -1, -1), (0, 3, 1, -1)] {
                let (Some(a), Some(b)) = (sides[i], sides[j]) else { continue };
                if let Some(m) = step(a, 0, dz).filter(|m| step(b, dx, 0) == Some(*m)) {
                    self.offer(map, m, cost + 7 * price(m), n);
                }
            }
            let hops = if self.target == NOWHERE { &sized.hops_back } else { &sized.hops };
            let first = hops.partition_point(|hop| hop.0 < n);
            for &(_, to, _, price) in hops[first..].iter().take_while(|hop| hop.0 == n) {
                self.offer(map, to, cost + price, n);
            }
        }
        looked
    }

    /// The floors on the way to the target, or as near as it got.
    fn way(&self) -> (Vec<Node>, bool) {
        let whole = self.cost[self.target as usize] != u32::MAX;
        let mut way = vec![if whole { self.target } else { self.best.1 }];
        while let Some(&from) = self.from.get(way[way.len() - 1] as usize).filter(|_| way[way.len() - 1] != self.begin) {
            way.push(from);
        }
        way.reverse();
        (way, whole)
    }

    /// The same with what is between the gates, as floors; None if the map has changed and one cannot go there now.
    fn way_between(&self, map: &Map) -> Option<Vec<Node>> {
        let (gates, _) = self.way();
        let mut way = vec![gates[0]];
        for pair in gates.windows(2) {
            let b = map.block_of(pair[0]);
            let block = map.block(self.size, b);
            let whole: Vec<u32>;
            let far = match block.gates.binary_search(&pair[0]) {
                Ok(gate) => block.far(gate),
                Err(_) => {
                    whole = map.ways(self.size, b, block, pair[0], &block.gates);
                    &whole
                }
            };
            let out = block.across.iter().filter(|gate| gate.1 == pair[1] && far[gate.0 as usize] != u32::MAX);
            let out = out.min_by_key(|gate| far[gate.0 as usize] + gate.2);
            let inside = if pair[1] == self.target && b == self.target_block { map.ways(self.size, b, block, pair[0], &[pair[1]])[0] } else { u32::MAX };
            let to = match out {
                Some(gate) if far[gate.0 as usize] + gate.2 < inside => block.gates[gate.0 as usize],
                _ if inside < u32::MAX => pair[1],
                _ => return None,
            };
            if to != pair[0] && !map.way_inside(self.size, b, pair[0], to, &mut way) {
                return None;
            }
            if to != pair[1] {
                way.push(pair[1]);
            }
        }
        Some(way)
    }
}

/// The link from one floor to another, if one does not just step there.
fn link(map: &Map, s: usize, a: Node, b: Node) -> Option<u32> {
    let sized = &map.sizes[s];
    let ((ax, az), (bx, bz)) = (map.column(a), map.column(b));
    if ax.abs_diff(bx) <= 1 && az.abs_diff(bz) <= 1 && map.follow(s, a, map.place(b)) == Some(b) {
        return None;
    }
    let first = sized.hops.partition_point(|hop| (hop.0, hop.1) < (a, b));
    sized.hops.get(first).filter(|hop| (hop.0, hop.1) == (a, b)).map(|hop| hop.2)
}

/// How far along a list of floors one sees from a place: the last of them one can walk straight to.
fn sees(map: &Map, s: usize, n: Node, p: V, count: usize, place: impl Fn(usize) -> V) -> usize {
    let clear = |i: usize| map.line(s, n, p, place(i)).is_some();
    let (mut good, mut step) = (0, 1);
    while good + step < count && clear(good + step) {
        good += step;
        step *= 2;
    }
    step = step.min(count - 1 - good);
    while step > 0 {
        if good + step < count && clear(good + step) {
            good += step;
        }
        step /= 2;
    }
    good
}

/// A way over floors pulled straight, as a string is.
fn pull(map: &Map, s: usize, way: &[Node], from: V, to: V) -> Vec<Point> {
    let mut points = vec![Point { at: from, link: NO_LINK }];
    let mut i = 0;
    while i + 1 < way.len() {
        // the floors up to the next link
        let end = (i + 1..way.len()).find(|&k| link(map, s, way[k - 1], way[k]).is_some()).unwrap_or(way.len());
        let place = |k: usize| if k + 1 == way.len() { to } else { map.place(way[k]) };
        let mut at = points[points.len() - 1].at;
        while i + 1 < end {
            let far = sees(map, s, way[i], at, end - i, |k| place(i + k)).max(1);
            i += far;
            at = place(i);
            points.push(Point { at, link: NO_LINK });
        }
        if end < way.len() {
            points.push(Point { at: place(end), link: link(map, s, way[end - 1], way[end]).unwrap_or(NO_LINK) });
            i = end;
        }
    }
    if way.len() == 1 {
        points.push(Point { at: to, link: NO_LINK });
    }
    // again from the other end, corner by corner: what can be left out is
    let mut k = 1;
    while k + 1 < points.len() {
        let (a, b) = (points[k - 1].at, points[k + 1].at);
        let seen = points[k].link == NO_LINK && points[k + 1].link == NO_LINK
            && map.floor_at(s, a).is_some_and(|n| map.line(s, n, a, b).is_some_and(|end| Some(end) == map.floor_at(s, b)));
        if seen { _ = points.remove(k) } else { k += 1 }
    }
    points
}

#[derive(Clone)]
struct Job {
    ticket: u32,
    size: usize,
    from: V,
    to: V,
    /// The field it is for.
    field: Option<u32>,
    search: Option<Search>,
    begun: bool,
    /// It goes only as near as one can get.
    short: bool,
    route: Option<Route>,
}

impl Job {
    fn begin(&mut self, map: &Map, search: &mut Search) {
        let floor = map.floor_at(self.size, self.from);
        let begin = floor.and_then(|n| map.nearest_from(self.size, n)).or_else(|| map.nearest(self.size, self.from, 2.0));
        let target = map.nearest(self.size, self.to, 2.0);
        match (begin, target, self.field) {
            (_, Some(target), Some(_)) => search.start(map, Kind::Fine, self.size, target, NOWHERE),
            (Some(begin), Some(target), None) => {
                // straight there, if nothing is in the way
                let end = self.end(map, target);
                if let Some(n) = floor.filter(|n| map.cost[*n as usize / map.layers] == 1 && map.line(self.size, *n, self.from, end) == Some(target)) {
                    search.start(map, Kind::Fine, self.size, n, n);
                    search.done = true;
                    self.route = Some(Route { points: vec![Point { at: self.from, link: NO_LINK }, Point { at: end, link: NO_LINK }], whole: true });
                } else {
                    search.start(map, Kind::Coarse, self.size, begin, target);
                }
            }
            _ => {
                search.start(map, Kind::Fine, self.size, 0, 0);
                search.done = true;
                self.route = Some(Route { points: vec![Point { at: self.from, link: NO_LINK }], whole: false });
            }
        }
        self.begun = true;
    }

    /// The very place asked for, where one can stand there; else the middle of the floor.
    fn end(&self, map: &Map, n: Node) -> V {
        let sized = &map.sizes[self.size];
        if map.floor_at(self.size, self.to) == Some(n) && map.gap(sized, n, self.to) >= sized.size.radius {
            V { y: map.height(self.size, n, self.to), ..self.to }
        } else {
            map.place(n)
        }
    }

    fn run(&mut self, map: &Map, most: usize) -> usize {
        let Some(mut search) = self.search.take() else { return 0 };
        let mut looked = 0;
        if !self.begun {
            self.begin(map, &mut search);
            looked = ENDS;
        }
        while !search.done && looked < most {
            looked += search.run(map, most - looked);
            if search.done && search.kind == Kind::Coarse {
                let (begin, target) = (search.begin, search.target);
                if search.cost[target as usize] == u32::MAX {
                    // no way: then as near as one can get
                    search.start(map, Kind::Coarse, self.size, begin, search.nearest(map));
                    self.short = true;
                } else if let Some(way) = search.way_between(map) {
                    self.route = Some(Route { points: pull(map, self.size, &way, self.from, if self.short { map.place(target) } else { self.end(map, target) }), whole: !self.short });
                } else {
                    search.start(map, Kind::Coarse, self.size, begin, target);
                }
            }
        }
        if search.done && self.field.is_none() && self.route.is_none() {
            let (way, whole) = search.way();
            let last = way[way.len() - 1];
            let end = if whole { self.end(map, last) } else { map.place(last) };
            self.route = Some(Route { points: pull(map, self.size, &way, self.from, end), whole });
        }
        self.search = Some(search);
        looked
    }
}

/// Leads everyone of a size to one place.
#[derive(Clone)]
struct Field {
    size: usize,
    goal: V,
    users: u32,
    made: Option<Search>,
}

#[derive(Clone)]
pub struct Paths {
    pub map: Map,
    /// The most threads to use; 0 to choose. It changes nothing but the time.
    pub most_threads: usize,
    /// The places looked at so far.
    pub looked: usize,
    jobs: VecDeque<Job>,
    spare: Vec<Search>,
    found: Vec<(u32, Route)>,
    fields: Vec<Option<Field>>,
    seen: u32,
    tickets: u32,
}

impl Paths {
    pub fn new(map: Map) -> Paths {
        Paths { map, most_threads: 0, looked: 0, jobs: VecDeque::new(), spare: Vec::new(), found: Vec::new(), fields: Vec::new(), seen: 0, tickets: 0 }
    }

    pub fn threads(&self) -> usize {
        pool::threads(self.most_threads)
    }

    /// Finds a way now, however long it takes.
    pub fn find(&mut self, size: u32, from: V, to: V) -> Option<Route> {
        self.map.fresh();
        self.map.size(size)?;
        let mut job = Job { ticket: 0, size: size as usize, from, to, field: None, search: None, begun: false, short: false, route: None };
        job.search = Some(self.spare.pop().unwrap_or_else(Search::new));
        self.looked += job.run(&self.map, usize::MAX);
        if let Some(mut search) = job.search {
            search.made.drain(..).for_each(|b| self.map.know(job.size, b));
            self.spare.push(search);
        }
        job.route
    }

    /// Asks for a way; `work` finds it, and `take` gives it.
    pub fn ask(&mut self, size: u32, from: V, to: V) -> u32 {
        self.tickets += 1;
        self.jobs.push_back(Job { ticket: self.tickets, size: size as usize, from, to, field: None, search: None, begun: false, short: false, route: None });
        self.tickets
    }

    pub fn take(&mut self, ticket: u32) -> Option<Route> {
        self.found.iter().position(|found| found.0 == ticket).map(|i| self.found.swap_remove(i).1)
    }

    pub fn forget(&mut self, ticket: u32) {
        self.jobs.retain(|job| job.field.is_some() || job.ticket != ticket);
        self.found.retain(|found| found.0 != ticket);
    }

    /// Those who ask and have no answer yet.
    pub fn waiting(&self) -> usize {
        self.jobs.len()
    }

    /// A field that leads to a place; the same one for all who ask for it. `drop_field` once for each.
    pub fn field(&mut self, size: u32, goal: V) -> u32 {
        let same = |field: &Option<Field>| field.as_ref().is_some_and(|field| field.size == size as usize && (field.goal - goal).len2() < 1e-6);
        let id = self.fields.iter().position(same).unwrap_or_else(|| {
            let id = self.fields.iter().position(Option::is_none).unwrap_or(self.fields.len());
            if id == self.fields.len() {
                self.fields.push(None);
            }
            self.fields[id] = Some(Field { size: size as usize, goal, users: 0, made: None });
            self.make_field(id as u32);
            id
        });
        if let Some(field) = &mut self.fields[id] {
            field.users += 1;
        }
        id as u32
    }

    pub fn drop_field(&mut self, id: u32) {
        let Some(Some(field)) = self.fields.get_mut(id as usize) else { return };
        field.users -= 1;
        if field.users == 0 {
            self.spare.extend(self.fields[id as usize].take().and_then(|field| field.made));
            self.jobs.retain(|job| job.field != Some(id));
        }
    }

    pub fn fields(&self) -> usize {
        self.fields.iter().flatten().count()
    }

    fn make_field(&mut self, id: u32) {
        // one that has begun finishes, so that a map that always changes still gets its fields
        if self.jobs.iter().any(|job| job.field == Some(id) && !job.begun) {
            return;
        }
        if let Some(field) = &self.fields[id as usize] {
            self.jobs.push_back(Job { ticket: 0, size: field.size, from: field.goal, to: field.goal, field: Some(id), search: None, begun: false, short: false, route: None });
        }
    }

    /// Goes on with what was asked for, looking at no more than so many places.
    pub fn work(&mut self, mut most: usize) {
        self.map.fresh();
        if self.seen != self.map.version {
            self.seen = self.map.version;
            (0..self.fields.len() as u32).for_each(|id| self.make_field(id));
        }
        let threads = if self.jobs.len() > 1 && most > 0 { self.threads() } else { 1 };
        let mut jobs = Vec::new();
        while most > 0 && !self.jobs.is_empty() {
            let at_work = self.jobs.len().min(SLOTS);
            jobs.extend(self.jobs.drain(..at_work));
            for job in jobs.iter_mut().filter(|job| job.search.is_none()) {
                job.search = Some(self.spare.pop().unwrap_or_else(Search::new));
            }
            let share = (most / at_work).max(SHARE);
            let map = &self.map;
            // a search costs something even if it looks at nothing
            let looked: usize = if threads == 1 || at_work == 1 {
                jobs.iter_mut().map(|job| job.run(map, share).max(16)).sum()
            } else {
                let cells: Vec<_> = jobs.iter_mut().map(|job| std::sync::Mutex::new((job, 0))).collect();
                pool::run(threads, std::iter::once(at_work), &|_, i| {
                    let mut cell = cells[i].lock().unwrap();
                    cell.1 = cell.0.run(map, share);
                });
                cells.into_iter().map(|cell| cell.into_inner().unwrap().1.max(16)).sum()
            };
            self.looked += looked;
            most = most.saturating_sub(looked);
            for job in &mut jobs {
                job.search.iter_mut().for_each(|search| search.made.drain(..).for_each(|b| self.map.know(job.size, b)));
            }
            for mut job in jobs.drain(..).rev() {
                match job.search.take() {
                    Some(search) if search.done => self.finish(job, search),
                    search => self.jobs.push_front(Job { search, ..job }),
                }
            }
        }
    }

    fn finish(&mut self, job: Job, search: Search) {
        if let Some(field) = job.field {
            let old = match self.fields.get_mut(field as usize) {
                Some(Some(field)) => field.made.replace(search),
                _ => Some(search),
            };
            self.spare.extend(old);
        } else {
            self.spare.push(search);
            self.found.extend(job.route.map(|route| (job.ticket, route)));
        }
        self.spare.truncate(SLOTS);
    }

    /// The next places to go to from a place, as a field leads: the farthest one sees and, if a link is there, where it leads. None: not
    /// known yet. Empty: no way.
    pub(super) fn lead(&self, id: u32, n: Node, p: V) -> Option<Vec<Point>> {
        let field = self.fields.get(id as usize)?.as_ref()?;
        let made = field.made.as_ref()?;
        let (map, s) = (&self.map, field.size);
        let Some(first) = map.nearest_from(s, n).filter(|&n| made.cost[n as usize] != u32::MAX) else { return Some(Vec::new()) };
        let mut way = vec![first];
        let mut hop = None;
        while way.len() < 64 {
            let last = way[way.len() - 1];
            if last == made.begin {
                break;
            }
            let next = made.from[last as usize];
            hop = link(map, s, last, next).map(|link| Point { at: map.place(next), link });
            if hop.is_some() {
                break;
            }
            way.push(next);
        }
        let place = |k: usize| if way[k] == made.begin && map.floor_at(s, field.goal) == Some(way[k]) { field.goal } else { map.place(way[k]) };
        let far = sees(map, s, n, p, way.len(), place);
        let mut points = vec![Point { at: place(far), link: NO_LINK }];
        points.extend(hop.filter(|_| far + 1 == way.len()));
        Some(points)
    }

    /// What is left of the way from a place to a field's goal, in cells; None if it does not lead there.
    pub fn field_cost(&self, id: u32, p: V) -> Option<f32> {
        let field = self.fields.get(id as usize)?.as_ref()?;
        let n = self.map.floor_at(field.size, p).and_then(|n| self.map.nearest_from(field.size, n))?;
        field.made.as_ref().map(|made| made.cost[n as usize]).filter(|cost| *cost != u32::MAX).map(|cost| cost as f32 * 0.1)
    }
}
