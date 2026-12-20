//! Reading id Tech 2 worlds (IBSP version 38 maps inside PACK archives) from a player's own game files, for the
//! renderer to draw. Nothing of any game is stored here: the files are read where the player keeps them.
//! Map units and axes are kept as the file has them (z up); `Mesh::to_metres` turns them into the studio's y-up metres.
mod c;

use std::collections::HashMap;
use std::fs::File;
use std::io::{Read, Seek, SeekFrom};
use std::path::Path;

/// One PACK archive: the names and places of its files.
pub struct Pack {
    file: File,
    entries: HashMap<String, (u64, usize)>,
}

fn u32le(b: &[u8], at: usize) -> u32 {
    u32::from_le_bytes([b[at], b[at + 1], b[at + 2], b[at + 3]])
}
fn i32le(b: &[u8], at: usize) -> i32 {
    u32le(b, at) as i32
}
fn u16le(b: &[u8], at: usize) -> u16 {
    u16::from_le_bytes([b[at], b[at + 1]])
}
fn f32le(b: &[u8], at: usize) -> f32 {
    f32::from_bits(u32le(b, at))
}
fn name(b: &[u8]) -> String {
    let end = b.iter().position(|&c| c == 0).unwrap_or(b.len());
    String::from_utf8_lossy(&b[..end]).to_ascii_lowercase()
}

impl Pack {
    pub fn open(path: &Path) -> Result<Pack, String> {
        let mut file = File::open(path).map_err(|e| format!("{}: {e}", path.display()))?;
        let mut head = [0u8; 12];
        file.read_exact(&mut head).map_err(|e| e.to_string())?;
        if &head[..4] != b"PACK" {
            return Err("not a PACK archive".into());
        }
        let (at, len) = (u32le(&head, 4) as u64, u32le(&head, 8) as usize);
        if len % 64 != 0 {
            return Err("bad PACK directory".into());
        }
        let mut dir = vec![0u8; len];
        file.seek(SeekFrom::Start(at)).map_err(|e| e.to_string())?;
        file.read_exact(&mut dir).map_err(|e| e.to_string())?;
        let entries = dir
            .chunks_exact(64)
            .map(|e| (name(&e[..56]), (u32le(e, 56) as u64, u32le(e, 60) as usize)))
            .collect();
        Ok(Pack { file, entries })
    }
    pub fn names(&self) -> impl Iterator<Item = &str> {
        self.entries.keys().map(String::as_str)
    }
    pub fn read(&mut self, name: &str) -> Option<Vec<u8>> {
        let &(at, len) = self.entries.get(&name.to_ascii_lowercase())?;
        let mut out = vec![0u8; len];
        self.file.seek(SeekFrom::Start(at)).ok()?;
        self.file.read_exact(&mut out).ok()?;
        Some(out)
    }
}

/// Surface flags of the format.
pub mod surface {
    pub const LIGHT: u32 = 0x1;
    pub const SKY: u32 = 0x4;
    pub const WARP: u32 = 0x8;
    pub const TRANS33: u32 = 0x10;
    pub const TRANS66: u32 = 0x20;
    pub const NODRAW: u32 = 0x80;
}

/// A texture a surface uses, by name, with the size it has in the archive (for its coordinates).
#[derive(Clone, Debug, PartialEq)]
pub struct Texture {
    pub name: String,
    pub size: [u32; 2],
    pub flags: u32,
    /// For light-giving surfaces, how bright.
    pub value: i32,
}

/// The drawable part of a map, batched by texture and material flags.
#[derive(Clone, Debug, Default)]
pub struct Mesh {
    pub positions: Vec<[f32; 3]>,
    pub normals: Vec<[f32; 3]>,
    /// In texels / texture size, so 0..1 across one copy of the texture.
    pub uvs: Vec<[f32; 2]>,
    /// Into `lightmap`, 0..1 across the atlas.
    pub lightmap_uvs: Vec<[f32; 2]>,
    pub indices: Vec<u32>,
    /// (texture, first index, index count)
    pub batches: Vec<(usize, u32, u32)>,
    pub textures: Vec<Texture>,
    pub lightmap: Lightmap,
    /// The sky's faces, not drawn: three corners per triangle, each followed by the face's normal (into the map).
    pub sky: Vec<[f32; 3]>,
    /// The sky's light value (Quake II's light compiler lights a map from sky faces that carry one), and its texture.
    pub sky_value: i32,
    pub sky_texture: String,
}

/// The map's own baked light (every lamp, with its shadows and bounces, as the map's compiler left it): one
/// atlas of RGB8, one texel per 16 map units. Texel (0, 0) is neutral grey for faces without light of their own.
#[derive(Clone, Debug, Default, PartialEq)]
pub struct Lightmap {
    pub size: [u32; 2],
    pub rgb: Vec<u8>,
    /// Every texel of every lit face: where on the wall it stands, so its light can be traced again.
    pub texels: Vec<Texel>,
}

/// One lightmap texel's place: a point one map unit off the wall (z up, map units until `to_metres`), the wall's
/// normal, and the texel in the atlas.
#[derive(Clone, Copy, Debug, Default, PartialEq)]
pub struct Texel {
    pub position: [f32; 3],
    pub normal: [f32; 3],
    pub at: [u32; 2],
    /// Which face's tile it is in (from 0), so filtering keeps to one face.
    pub face: u32,
}

/// The point on plane `n.p = d` whose texture coordinates are `st` under axes `sv`, `tv` (with offsets), by
/// Cramer's rule.
fn on_plane(sv: [f64; 4], tv: [f64; 4], n: [f64; 3], d: f64, st: [f64; 2]) -> Option<[f64; 3]> {
    let rows = [[sv[0], sv[1], sv[2]], [tv[0], tv[1], tv[2]], n];
    let r = [st[0] - sv[3], st[1] - tv[3], d];
    let det = |m: [[f64; 3]; 3]| {
        m[0][0] * (m[1][1] * m[2][2] - m[1][2] * m[2][1]) - m[0][1] * (m[1][0] * m[2][2] - m[1][2] * m[2][0])
            + m[0][2] * (m[1][0] * m[2][1] - m[1][1] * m[2][0])
    };
    let whole = det(rows);
    if whole.abs() < 1e-9 {
        return None;
    }
    let mut out = [0.0; 3];
    for c in 0..3 {
        let mut m = rows;
        for (row, value) in m.iter_mut().zip(r) {
            row[c] = value;
        }
        out[c] = det(m) / whole;
    }
    Some(out)
}

/// The grey a lightmap holds for "lit as the texture is" (the renderer doubles lightmaps, as Quake II's did).
pub const LIGHTMAP_NEUTRAL: u8 = 128;
const LIGHTMAP_WIDTH: u32 = 1024;

/// Places rectangles in rows, left to right, a new row when one is full.
struct Shelves {
    x: u32,
    y: u32,
    row: u32,
}

impl Shelves {
    fn place(&mut self, w: u32, h: u32) -> [u32; 2] {
        if self.x + w > LIGHTMAP_WIDTH {
            self.x = 0;
            self.y += self.row;
            self.row = 0;
        }
        let at = [self.x, self.y];
        self.x += w;
        self.row = self.row.max(h);
        at
    }
}

/// A point light from the map's entities.
#[derive(Clone, Debug, PartialEq)]
pub struct Light {
    pub origin: [f32; 3],
    pub colour: [f32; 3],
    pub intensity: f32,
}

pub struct World {
    pub mesh: Mesh,
    pub lights: Vec<Light>,
    /// Where a player starts, if the map says.
    pub start: Option<([f32; 3], f32)>,
    /// Every place a player may start (single, deathmatch and co-op): origin and facing in degrees.
    pub starts: Vec<([f32; 3], f32)>,
    pub entities: Vec<HashMap<String, String>>,
    /// The map's own visibility: which places can see which, for drawing or tracing only what may be seen.
    pub vis: Vis,
}

/// The node tree, leafs and potentially visible sets the map's compiler left (map units, z up), as read.
#[derive(Clone, Debug, Default)]
pub struct Vis {
    /// Plane normal and distance.
    planes: Vec<([f32; 3], f32)>,
    /// Plane and the two children (front, back); a negative child is leaf -1 - child.
    nodes: Vec<(u32, [i32; 2])>,
    /// Each leaf's cluster (-1 in solid).
    leafs: Vec<i16>,
    /// The cluster count, then per cluster where its compressed PVS starts in `bits`.
    clusters: usize,
    pvs: Vec<usize>,
    bits: Vec<u8>,
    /// Per BSP face, the clusters it stands in (empty: unknown, always seen).
    face_clusters: Vec<Vec<i16>>,
    /// The BSP face of each lightmap tile (`Texel::face`).
    tile_faces: Vec<u32>,
}

impl Vis {
    fn read(bytes: &[u8]) -> Result<Vis, String> {
        let (planes, vis, nodes, leafs) = (lump(bytes, 1)?, lump(bytes, 3)?, lump(bytes, 4)?, lump(bytes, 8)?);
        let (leaf_faces, faces, models) = (lump(bytes, 9)?, lump(bytes, 6)?, lump(bytes, 13)?);
        let mut v = Vis {
            planes: planes.chunks_exact(20).map(|p| ([f32le(p, 0), f32le(p, 4), f32le(p, 8)], f32le(p, 12))).collect(),
            nodes: nodes.chunks_exact(28).map(|n| (u32le(n, 0), [i32le(n, 4), i32le(n, 8)])).collect(),
            // dleaf_t: contents, cluster, area, mins[3], maxs[3], first leaf face, leaf face count, brushes.
            leafs: leafs.chunks_exact(28).map(|l| u16le(l, 4) as i16).collect(),
            face_clusters: vec![Vec::new(); faces.len() / 20],
            ..Vis::default()
        };
        // dvis_t: cluster count, then a PVS and a PHS offset per cluster, from the lump's start.
        if vis.len() >= 4 {
            let n = i32le(vis, 0).max(0) as usize;
            if vis.len() >= 4 + n * 8 {
                v.clusters = n;
                v.pvs = (0..n).map(|c| u32le(vis, 4 + c * 8) as usize).collect();
                v.bits = vis.to_vec();
            }
        }
        // dmodel_t: mins[3], maxs[3], origin[3], head node, first face, face count. The world's faces stand in the
        // world leafs that list them (doors' own leafs list theirs too, without clusters, so only the world's count).
        let range = |m: &[u8]| i32le(m, 40).max(0) as usize..(i32le(m, 40) + i32le(m, 44)).max(0) as usize;
        let world = models.get(..48).map_or(0..0, range);
        for (l, &c) in leafs.chunks_exact(28).zip(&v.leafs) {
            let (first, count) = (u16le(l, 20) as usize, u16le(l, 22) as usize);
            for f in (first..first + count).filter_map(|i| leaf_faces.get(i * 2..i * 2 + 2)).map(|f| u16le(f, 0) as usize) {
                if c >= 0 && world.contains(&f) {
                    v.face_clusters[f].push(c);
                }
            }
        }
        // Doors, lifts and the like: the clusters of the world leafs their box (where they rest) touches.
        for m in models.chunks_exact(48).skip(1) {
            let lo = [0, 4, 8].map(|k| f32le(m, k) - 1.0);
            let hi = [12, 16, 20].map(|k| f32le(m, k) + 1.0);
            let mut found = Vec::new();
            v.box_leafs(0, lo, hi, &mut found, 0);
            let mut clusters: Vec<i16> = found.iter().filter_map(|&l| v.leafs.get(l)).copied().filter(|&c| c >= 0).collect();
            clusters.sort_unstable();
            clusters.dedup();
            for f in range(m) {
                if let Some(fc) = v.face_clusters.get_mut(f) {
                    fc.extend(&clusters);
                }
            }
        }
        for fc in &mut v.face_clusters {
            fc.sort_unstable();
            fc.dedup();
        }
        Ok(v)
    }

    /// The leafs a box touches, from `node` down.
    fn box_leafs(&self, node: i32, lo: [f32; 3], hi: [f32; 3], out: &mut Vec<usize>, depth: usize) {
        if node < 0 {
            return out.push((-1 - node) as usize);
        }
        let Some(&(plane, child)) = self.nodes.get(node as usize) else { return };
        let Some(&(n, d)) = self.planes.get(plane as usize) else { return };
        if depth > self.nodes.len() {
            return;
        }
        // The box's corners nearest and farthest along the normal.
        let (mut near, mut far) = (0.0, 0.0);
        for k in 0..3 {
            let (a, b) = if n[k] >= 0.0 { (lo[k], hi[k]) } else { (hi[k], lo[k]) };
            near += n[k] * a;
            far += n[k] * b;
        }
        if far >= d {
            self.box_leafs(child[0], lo, hi, out, depth + 1);
        }
        if near < d {
            self.box_leafs(child[1], lo, hi, out, depth + 1);
        }
    }

    /// The leaf holding a point in map units.
    fn leaf(&self, p: [f32; 3]) -> Option<usize> {
        let mut node = 0i32;
        for _ in 0..self.nodes.len() + 1 {
            if node < 0 {
                return Some((-1 - node) as usize);
            }
            let &(plane, child) = self.nodes.get(node as usize)?;
            let (n, d) = *self.planes.get(plane as usize)?;
            node = child[usize::from(n[0] * p[0] + n[1] * p[1] + n[2] * p[2] - d < 0.0)];
        }
        None
    }

    /// Per lightmap tile, whether a camera at `p` (metres, y up, as `Mesh::to_metres` with `scale` left it) may
    /// see it: the tile's face stands in a cluster of the camera's PVS. All tiles outside the map or without
    /// visibility data.
    pub fn visible_tiles(&self, p: [f32; 3], scale: f32) -> Vec<bool> {
        let all = vec![true; self.tile_faces.len()];
        let at = [p[0] / scale, -p[2] / scale, p[1] / scale];
        let Some(&cluster) = self.leaf(at).and_then(|l| self.leafs.get(l)) else { return all };
        if cluster < 0 || cluster as usize >= self.clusters {
            return all;
        }
        // Run-length decompression: a zero byte is followed by how many zero bytes it stands for.
        let row = self.clusters.div_ceil(8);
        let mut seen = Vec::with_capacity(row);
        let mut i = self.pvs[cluster as usize];
        while seen.len() < row && i < self.bits.len() {
            if self.bits[i] != 0 {
                seen.push(self.bits[i]);
                i += 1;
            } else {
                let n = self.bits.get(i + 1).copied().unwrap_or(0) as usize;
                seen.extend(std::iter::repeat_n(0, n.min(row - seen.len())));
                i += 2;
            }
        }
        seen.resize(row, 0);
        let visible = |c: i16| (c as usize) < self.clusters && seen[c as usize / 8] & (1 << (c % 8)) != 0;
        self.tile_faces
            .iter()
            .map(|&f| self.face_clusters.get(f as usize).is_none_or(|fc| fc.is_empty() || fc.iter().any(|&c| visible(c))))
            .collect()
    }
}

fn lump(b: &[u8], i: usize) -> Result<&[u8], String> {
    let (at, len) = (u32le(b, 8 + i * 8) as usize, u32le(b, 12 + i * 8) as usize);
    b.get(at..at + len).ok_or_else(|| format!("lump {i} outside the file"))
}

fn vector(s: &str) -> Option<[f32; 3]> {
    let mut it = s.split_whitespace().map(|x| x.parse::<f32>().ok());
    Some([it.next()??, it.next()??, it.next()??])
}

/// The entity text: `{ "key" "value" ... }` blocks.
pub fn entities(text: &str) -> Vec<HashMap<String, String>> {
    let mut out = Vec::new();
    let mut current: Option<HashMap<String, String>> = None;
    let mut quoted = Vec::new();
    let mut chars = text.chars().peekable();
    while let Some(c) = chars.next() {
        match c {
            '{' => current = Some(HashMap::new()),
            '}' => {
                if let Some(e) = current.take() {
                    out.push(e);
                }
                quoted.clear();
            }
            '"' => {
                let s: String = chars.by_ref().take_while(|&c| c != '"').collect();
                quoted.push(s);
                if quoted.len() == 2 {
                    if let Some(e) = current.as_mut() {
                        e.insert(quoted[0].clone(), quoted[1].clone());
                    }
                    quoted.clear();
                }
            }
            _ => {}
        }
    }
    out
}

/// Reads a map. `size_of` gives a texture's size by name (from its .wal header, or a replacement picture), as
/// coordinates are in texels.
pub fn read(bytes: &[u8], mut size_of: impl FnMut(&str) -> Option<[u32; 2]>) -> Result<World, String> {
    if bytes.len() < 8 + 19 * 8 || &bytes[..4] != b"IBSP" || u32le(bytes, 4) != 38 {
        return Err("not an IBSP version 38 map".into());
    }
    let ents = entities(&String::from_utf8_lossy(lump(bytes, 0)?));
    let planes = lump(bytes, 1)?;
    let verts = lump(bytes, 2)?;
    let texinfo = lump(bytes, 5)?;
    let faces = lump(bytes, 6)?;
    let edges = lump(bytes, 11)?;
    let surfedges = lump(bytes, 12)?;
    let models = lump(bytes, 13)?;
    let light = lump(bytes, 7)?;
    let vertex = |i: usize| [f32le(verts, i * 12), f32le(verts, i * 12 + 4), f32le(verts, i * 12 + 8)];

    // Model 0 is the world; the others are doors, lifts and the like, drawn where they rest. Models that only mark
    // places (triggers, area portals, clip volumes) are never seen in the game, so they are left out.
    let hidden: std::collections::HashSet<usize> = ents
        .iter()
        .filter(|e| {
            let c = e.get("classname").map(String::as_str).unwrap_or("");
            c.starts_with("trigger_") || c == "func_areaportal" || c == "func_clipwall"
        })
        .filter_map(|e| e.get("model")?.strip_prefix('*')?.parse().ok())
        .collect();
    let mut wanted = Vec::new();
    for (index, m) in models.chunks_exact(48).enumerate() {
        if hidden.contains(&index) {
            continue;
        }
        let (first, count) = (i32le(m, 40) as usize, i32le(m, 44) as usize);
        wanted.extend(first..first + count);
    }
    wanted.sort_unstable();
    wanted.dedup();

    let mut textures: Vec<Texture> = Vec::new();
    let mut by_name: HashMap<(String, u32, i32), usize> = HashMap::new();
    let mut per_texture: Vec<Vec<u32>> = Vec::new();
    let mut mesh = Mesh::default();
    // Lightmaps are placed first, then copied once the atlas height is known.
    let mut shelves = Shelves { x: 1, y: 0, row: 1 };
    let mut tiles: Vec<([u32; 2], [u32; 2], usize)> = Vec::new(); // where, size, offset into the light lump
    let mut texels = Vec::new();
    let mut vis = Vis::read(bytes)?;
    for f in wanted {
        let Some(face) = faces.get(f * 20..f * 20 + 20) else { continue };
        let plane = u16le(face, 0) as usize;
        let side = u16le(face, 2) != 0;
        let (first, count) = (i32le(face, 4) as usize, u16le(face, 8) as usize);
        let ti = u16le(face, 10) as usize;
        let Some(t) = texinfo.get(ti * 76..ti * 76 + 76) else { continue };
        let flags = u32le(t, 32); // texinfo: vecs[2][4] floats, flags, value, texture[32], next
        if flags & surface::SKY != 0 && flags & surface::NODRAW == 0 && count >= 3 {
            let mut n = [f32le(planes, plane * 20), f32le(planes, plane * 20 + 4), f32le(planes, plane * 20 + 8)];
            if side {
                n = [-n[0], -n[1], -n[2]];
            }
            let corner = |k: usize| {
                let e = surfedges.get((first + k) * 4..(first + k) * 4 + 4).map(|se| i32le(se, 0))?;
                Some(vertex(if e >= 0 { u16le(edges, e as usize * 4) } else { u16le(edges, (-e) as usize * 4 + 2) } as usize))
            };
            if let Some(ring) = (0..count).map(corner).collect::<Option<Vec<_>>>() {
                for k in 1..count - 1 {
                    mesh.sky.extend([ring[0], ring[k], ring[k + 1], n]);
                }
                if (flags & surface::LIGHT != 0 && i32le(t, 36) > mesh.sky_value) || mesh.sky_texture.is_empty() {
                    mesh.sky_value = if flags & surface::LIGHT != 0 { i32le(t, 36).max(mesh.sky_value) } else { mesh.sky_value };
                    mesh.sky_texture = name(&t[40..72]);
                }
            }
            continue;
        }
        if flags & surface::NODRAW != 0 || count < 3 {
            continue;
        }
        let tex_name = name(&t[40..72]);
        // A single texture can appear on both depth-writing and blended faces.
        let material = flags & (surface::LIGHT | surface::TRANS33 | surface::TRANS66 | surface::WARP);
        let value = i32le(t, 36);
        let key = (tex_name.clone(), material, if flags & surface::LIGHT != 0 { value } else { 0 });
        let slot = *by_name.entry(key).or_insert_with(|| {
            textures.push(Texture {
                size: size_of(&tex_name).unwrap_or([64, 64]),
                name: tex_name.clone(),
                flags,
                value,
            });
            per_texture.push(Vec::new());
            textures.len() - 1
        });
        let size = textures[slot].size;
        let mut n = [f32le(planes, plane * 20), f32le(planes, plane * 20 + 4), f32le(planes, plane * 20 + 8)];
        if side {
            n = [-n[0], -n[1], -n[2]];
        }
        let base = mesh.positions.len() as u32;
        let mut st = Vec::with_capacity(count);
        for k in 0..count {
            let Some(se) = surfedges.get((first + k) * 4..(first + k) * 4 + 4) else { break };
            let e = i32le(se, 0);
            let v = if e >= 0 { u16le(edges, e as usize * 4) } else { u16le(edges, (-e) as usize * 4 + 2) } as usize;
            let p = vertex(v);
            // As the map compiler computed them (in double), so the lightmap extents match its data.
            let (pd, td) = (p.map(f64::from), |i: usize| f64::from(f32le(t, i)));
            let s = pd[0] * td(0) + pd[1] * td(4) + pd[2] * td(8) + td(12);
            let u = pd[0] * td(16) + pd[1] * td(20) + pd[2] * td(24) + td(28);
            st.push([s, u]);
            mesh.positions.push(p);
            mesh.normals.push(n);
            mesh.uvs.push([(s / f64::from(size[0])) as f32, (u / f64::from(size[1])) as f32]);
        }
        if st.len() < 3 {
            mesh.positions.truncate(base as usize);
            mesh.normals.truncate(base as usize);
            mesh.uvs.truncate(base as usize);
            continue;
        }
        let offset = i32le(face, 16);
        let style = face[12];
        // As Quake II drew them: every face but warped (water, slime) ones has its lightmap, glowing ones too.
        let lit = offset >= 0 && style != 255 && flags & surface::WARP == 0;
        let mut lo = [f64::MAX; 2];
        let mut hi = [f64::MIN; 2];
        for c in &st {
            for a in 0..2 {
                lo[a] = lo[a].min(c[a]);
                hi[a] = hi[a].max(c[a]);
            }
        }
        let bmin = lo.map(|v| (v / 16.0).floor());
        let extent = [0, 1].map(|a| ((hi[a] / 16.0).ceil() - bmin[a]) as u32 + 1);
        let need = (extent[0] * extent[1] * 3) as usize;
        if lit && extent[0] <= 18 * 16 && extent[1] <= 18 * 16 && (offset as usize) + need <= light.len() {
            let at = shelves.place(extent[0], extent[1]);
            tiles.push((at, extent, offset as usize));
            vis.tile_faces.push(f as u32);
            let mut d = f64::from(f32le(planes, plane * 20 + 12));
            if side {
                d = -d;
            }
            let nd = n.map(f64::from);
            let axis = |o: usize| [0, 4, 8, 12].map(|k| f64::from(f32le(t, o + k)));
            let (sv, tv) = (axis(0), axis(16));
            for j in 0..extent[1] {
                for i in 0..extent[0] {
                    let st = [(bmin[0] + f64::from(i)) * 16.0, (bmin[1] + f64::from(j)) * 16.0];
                    let Some(p) = on_plane(sv, tv, nd, d, st) else { continue };
                    texels.push(Texel {
                        position: [0, 1, 2].map(|k| (p[k] + nd[k]) as f32),
                        normal: n,
                        at: [at[0] + i, at[1] + j],
                        face: tiles.len() as u32 - 1,
                    });
                }
            }
            for c in &st {
                mesh.lightmap_uvs.push([
                    (f64::from(at[0]) + c[0] / 16.0 - bmin[0] + 0.5) as f32,
                    (f64::from(at[1]) + c[1] / 16.0 - bmin[1] + 0.5) as f32,
                ]);
            }
        } else {
            mesh.lightmap_uvs.extend(std::iter::repeat_n([0.5, 0.5], st.len()));
        }
        let count = st.len();
        let list = &mut per_texture[slot];
        for k in 1..count as u32 - 1 {
            list.extend([base, base + k, base + k + 1]);
        }
    }
    for (slot, list) in per_texture.into_iter().enumerate() {
        if list.is_empty() {
            continue;
        }
        mesh.batches.push((slot, mesh.indices.len() as u32, list.len() as u32));
        mesh.indices.extend(list);
    }
    mesh.textures = textures;
    let height = (shelves.y + shelves.row).max(1).next_power_of_two();
    let mut rgb = vec![0u8; (LIGHTMAP_WIDTH * height * 3) as usize];
    rgb[..3].fill(LIGHTMAP_NEUTRAL);
    for (at, extent, offset) in tiles {
        for row in 0..extent[1] {
            let from = offset + (row * extent[0] * 3) as usize;
            let to = (((at[1] + row) * LIGHTMAP_WIDTH + at[0]) * 3) as usize;
            let n = (extent[0] * 3) as usize;
            rgb[to..to + n].copy_from_slice(&light[from..from + n]);
        }
    }
    let scale = [LIGHTMAP_WIDTH as f32, height as f32];
    for uv in &mut mesh.lightmap_uvs {
        *uv = [uv[0] / scale[0], uv[1] / scale[1]];
    }
    mesh.lightmap = Lightmap { size: [LIGHTMAP_WIDTH, height], rgb, texels };

    let mut lights = Vec::new();
    let mut start = None;
    let mut starts = Vec::new();
    for e in &ents {
        let class = e.get("classname").map(String::as_str).unwrap_or("");
        let origin = e.get("origin").and_then(|s| vector(s));
        if class.starts_with("light") {
            if let Some(origin) = origin {
                let intensity = e.get("light").or(e.get("_light")).and_then(|s| s.parse().ok()).unwrap_or(300.0);
                let colour = e.get("_color").and_then(|s| vector(s)).unwrap_or([1.0, 1.0, 1.0]);
                lights.push(Light { origin, colour, intensity });
            }
        } else if class.starts_with("info_player_") {
            if let Some(origin) = origin {
                let place = (origin, e.get("angle").and_then(|s| s.parse().ok()).unwrap_or(0.0));
                if class == "info_player_start" && start.is_none() {
                    start = Some(place);
                }
                starts.push(place);
            }
        }
    }
    Ok(World { mesh, lights, start, starts, entities: ents, vis })
}

/// The size in a .wal texture's header.
pub fn wal_size(wal: &[u8]) -> Option<[u32; 2]> {
    (wal.len() >= 40).then(|| [u32le(wal, 32), u32le(wal, 36)])
}

/// A .wal texture as RGBA8, with the palette (768 bytes) from the archive's `pics/colormap.pcx`.
pub fn wal_rgba(wal: &[u8], palette: &[u8]) -> Option<([u32; 2], Vec<u8>)> {
    let size = wal_size(wal)?;
    let at = u32le(wal, 40) as usize;
    let count = (size[0] * size[1]) as usize;
    let pixels = wal.get(at..at + count)?;
    let mut out = Vec::with_capacity(count * 4);
    for &i in pixels {
        let p = i as usize * 3;
        out.extend([palette[p], palette[p + 1], palette[p + 2], if i == 255 { 0 } else { 255 }]);
    }
    Some((size, out))
}

/// The 256-colour palette at the end of a .pcx file.
pub fn pcx_palette(pcx: &[u8]) -> Option<&[u8]> {
    (pcx.len() >= 769 && pcx[pcx.len() - 769] == 12).then(|| &pcx[pcx.len() - 768..])
}

impl Mesh {
    /// Map units are 1/32 m by convention of the format's player height; z up becomes y up.
    pub fn to_metres(&mut self, scale: f32) {
        for p in self.positions.iter_mut().chain(self.normals.iter_mut()) {
            *p = [p[0], p[2], -p[1]];
        }
        for p in &mut self.positions {
            *p = [p[0] * scale, p[1] * scale, p[2] * scale];
        }
        for (k, p) in self.sky.iter_mut().enumerate() {
            let s = if k % 4 == 3 { 1.0 } else { scale };
            *p = [p[0] * s, p[2] * s, -p[1] * s];
        }
        for t in &mut self.lightmap.texels {
            let (p, n) = (t.position, t.normal);
            t.position = [p[0] * scale, p[2] * scale, -p[1] * scale];
            t.normal = [n[0], n[2], -n[1]];
        }
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    /// A map of one square face, written as the format lays it out.
    fn square_map() -> Vec<u8> {
        squares(&[(0, 0)])
    }

    fn squares(materials: &[(u32, i32)]) -> Vec<u8> {
        let mut lumps: Vec<Vec<u8>> = vec![Vec::new(); 19];
        lumps[0] = b"{ \"classname\" \"worldspawn\" }\n{ \"classname\" \"light\" \"origin\" \"0 0 64\" \"light\" \"200\" }\n{ \"classname\" \"info_player_start\" \"origin\" \"8 8 24\" \"angle\" \"90\" }".to_vec();
        let f = |v: f32| v.to_le_bytes();
        lumps[1] = [f(0.0), f(0.0), f(1.0), f(0.0)].concat();
        lumps[1].extend(0i32.to_le_bytes());
        for p in [[0.0, 0.0, 0.0], [64.0, 0.0, 0.0], [64.0, 64.0, 0.0], [0.0, 64.0, 0.0]] {
            for c in p {
                lumps[2].extend(f(c));
            }
        }
        let mut t = Vec::new();
        for v in [1.0, 0.0, 0.0, 0.0, 0.0, 1.0, 0.0, 0.0] {
            t.extend(f(v));
        }
        t.extend(0u32.to_le_bytes());
        t.extend(0i32.to_le_bytes());
        let mut tn = [0u8; 32];
        tn[..8].copy_from_slice(b"e1u1/flr");
        t.extend(tn);
        t.extend((-1i32).to_le_bytes());
        let mut face = Vec::new();
        face.extend(0u16.to_le_bytes());
        face.extend(0u16.to_le_bytes());
        face.extend(0i32.to_le_bytes());
        face.extend(4u16.to_le_bytes());
        face.extend(0u16.to_le_bytes());
        face.extend([0u8; 4]);
        face.extend((-1i32).to_le_bytes());
        for (index, (flags, value)) in materials.iter().enumerate() {
            t[32..36].copy_from_slice(&flags.to_le_bytes());
            t[36..40].copy_from_slice(&value.to_le_bytes());
            face[10..12].copy_from_slice(&(index as u16).to_le_bytes());
            lumps[5].extend_from_slice(&t);
            lumps[6].extend_from_slice(&face);
        }
        for e in [[0u16, 0], [0, 1], [1, 2], [2, 3], [3, 0]] {
            lumps[11].extend(e[0].to_le_bytes());
            lumps[11].extend(e[1].to_le_bytes());
        }
        for s in [1i32, 2, 3, 4] {
            lumps[12].extend(s.to_le_bytes());
        }
        let mut m = vec![0u8; 40];
        m.extend(0i32.to_le_bytes());
        m.extend((materials.len() as i32).to_le_bytes());
        lumps[13] = m;
        let mut out = b"IBSP".to_vec();
        out.extend(38u32.to_le_bytes());
        let mut at = 8 + 19 * 8;
        let mut dir = Vec::new();
        for l in &lumps {
            dir.extend((at as u32).to_le_bytes());
            dir.extend((l.len() as u32).to_le_bytes());
            at += l.len();
        }
        out.extend(dir);
        for l in lumps {
            out.extend(l);
        }
        out
    }

    #[test]
    fn same_texture_keeps_opaque_and_blended_faces_separate() {
        use surface::{LIGHT, TRANS33, TRANS66, WARP};
        let faces = [(TRANS33, 0), (0, 0), (TRANS66, 0), (WARP, 0), (LIGHT, 100), (0, 7), (LIGHT, 200)];
        let w = read(&squares(&faces), |_| Some([64, 64])).unwrap();
        let batches: Vec<_> = w.mesh.batches.iter()
            .map(|&(i, _, n)| (w.mesh.textures[i].flags, n))
            .collect();
        assert_eq!(batches, [(TRANS33, 6), (0, 12), (TRANS66, 6), (WARP, 6), (LIGHT, 6), (LIGHT, 6)]);
        assert_eq!((w.mesh.textures[4].value, w.mesh.textures[5].value), (100, 200));
    }

    #[test]
    fn reads_a_square() {
        let w = read(&square_map(), |_| Some([64, 64])).unwrap();
        assert_eq!(w.mesh.positions.len(), 4);
        assert_eq!(w.mesh.indices, vec![0, 1, 2, 0, 2, 3]);
        assert_eq!(w.mesh.batches, vec![(0, 0, 6)]);
        assert_eq!(w.mesh.textures[0].name, "e1u1/flr");
        assert_eq!(w.mesh.uvs[2], [1.0, 1.0]);
        assert_eq!(w.mesh.normals[0], [0.0, 0.0, 1.0]);
        assert_eq!(w.lights, vec![Light { origin: [0.0, 0.0, 64.0], colour: [1.0, 1.0, 1.0], intensity: 200.0 }]);
        assert_eq!(w.start, Some(([8.0, 8.0, 24.0], 90.0)));
    }

    #[test]
    fn metres_turn_z_up_into_y_up() {
        let mut w = read(&square_map(), |_| Some([64, 64])).unwrap();
        w.mesh.to_metres(1.0 / 32.0);
        assert_eq!(w.mesh.positions[2], [2.0, 0.0, -2.0]);
        assert_eq!(w.mesh.normals[0], [0.0, 1.0, 0.0]);
    }

    /// With COMMAND_BSP_PAK set to a player's own pak0.pak: every map in it reads.
    #[test]
    fn reads_a_players_archive() {
        let Ok(path) = std::env::var("COMMAND_BSP_PAK") else { return };
        let mut pack = Pack::open(Path::new(&path)).unwrap();
        let maps: Vec<String> = pack.names().filter(|n| n.ends_with(".bsp")).map(String::from).collect();
        assert!(!maps.is_empty());
        for m in maps {
            let bytes = pack.read(&m).unwrap();
            let mut sizes = HashMap::new();
            let w = read(&bytes, |t| {
                let s = pack_wal_size(&mut pack, t);
                sizes.insert(t.to_string(), s);
                s
            })
            .unwrap();
            assert!(w.mesh.indices.len() > 300, "{m}: {} indices", w.mesh.indices.len());
            assert_eq!(w.mesh.lightmap_uvs.len(), w.mesh.positions.len());
            let lm = &w.mesh.lightmap;
            assert_eq!(lm.rgb.len(), (lm.size[0] * lm.size[1] * 3) as usize);
            assert!(lm.texels.len() > 50_000, "{m}: {} texels", lm.texels.len());
            let (lo, hi) = w.mesh.positions.iter().fold(([f32::MAX; 3], [f32::MIN; 3]), |(lo, hi), p| {
                ([0, 1, 2].map(|k| lo[k].min(p[k])), [0, 1, 2].map(|k| hi[k].max(p[k])))
            });
            let inside = lm.texels.iter().filter(|t| (0..3).all(|k| t.position[k] > lo[k] - 32.0 && t.position[k] < hi[k] + 32.0)).count();
            assert!(inside * 100 > lm.texels.len() * 99, "{m}: {inside} of {} texels inside the map", lm.texels.len());
            let lit = w.mesh.lightmap_uvs.iter().filter(|uv| uv[0] * lm.size[0] as f32 > 1.0 || uv[1] * lm.size[1] as f32 > 1.0).count();
            assert!(lit * 2 > w.mesh.positions.len(), "{m}: only {lit} of {} vertices lit", w.mesh.positions.len());
            println!("{m}: {} triangles, {} textures, {} lights, lightmap {}x{}, {lit} lit vertices", w.mesh.indices.len() / 3, w.mesh.textures.len(), w.lights.len(), lm.size[0], lm.size[1]);
            let glowing: Vec<_> = w.mesh.textures.iter().filter(|t| t.flags & surface::LIGHT != 0).map(|t| (t.name.as_str(), t.value)).collect();
            println!("{m}: {} glowing textures {:?}", glowing.len(), &glowing[..glowing.len().min(6)]);
            println!("{m}: {} sky triangles, value {}, texture {:?}", w.mesh.sky.len() / 4, w.mesh.sky_value, w.mesh.sky_texture);
        }
    }

    /// With COMMAND_BSP_PAK set: from each start of demo1 the map's own PVS hides some tiles, never the floor
    /// under the player, and the C call agrees.
    #[test]
    fn visible_tiles_from_the_starts() {
        let Ok(path) = std::env::var("COMMAND_BSP_PAK") else { return };
        let mut pack = Pack::open(Path::new(&path)).unwrap();
        let bytes = pack.read("maps/demo1.bsp").unwrap();
        let mut w = read(&bytes, |t| pack_wal_size(&mut pack, t)).unwrap();
        let scale = 1.0 / 32.0;
        w.mesh.to_metres(scale);
        let map = std::ffi::CString::new("maps/demo1.bsp").unwrap();
        let pak = std::ffi::CString::new(path).unwrap();
        let c = unsafe { c::cbsp_open(pak.as_ptr(), map.as_ptr(), scale) };
        assert!(!c.is_null());
        assert!(!w.starts.is_empty());
        for (o, _) in &w.starts {
            let p = [o[0] * scale, o[2] * scale, -o[1] * scale];
            let seen = w.vis.visible_tiles(p, scale);
            let total = seen.len();
            let visible = seen.iter().filter(|&&v| v).count();
            // The floor: the nearest upward-facing texel below the start.
            let floor = w.mesh.lightmap.texels.iter().filter(|t| t.normal[1] > 0.7 && t.position[1] < p[1]).min_by(|a, b| {
                let d = |t: &Texel| (0..3).map(|k| (t.position[k] - p[k]).powi(2)).sum::<f32>();
                d(a).total_cmp(&d(b))
            });
            let floor = floor.unwrap();
            println!("demo1 start {o:?}: {visible}/{total} tiles visible, floor tile {} visible {}", floor.face, seen[floor.face as usize]);
            assert!(visible > 0 && visible < total);
            assert!(seen[floor.face as usize]);
            let mut out = vec![9u8; total];
            let n = unsafe { c::cbsp_visible_tiles(c, p[0], p[1], p[2], out.as_mut_ptr(), total) };
            assert_eq!(n, total);
            assert_eq!(unsafe { c::cbsp_visible_tiles(c, p[0], p[1], p[2], std::ptr::null_mut(), 0) }, total);
            assert!(out.iter().zip(&seen).all(|(&a, &b)| a == u8::from(b)));
        }
        unsafe { c::cbsp_free(c) };
    }

    fn pack_wal_size(pack: &mut Pack, t: &str) -> Option<[u32; 2]> {
        wal_size(&pack.read(&format!("textures/{t}.wal"))?)
    }
}
