use crate::math::*;
use bytemuck::{Pod, Zeroable};
pub const STONE: u8 = 0;
pub const SOIL: u8 = 1;
pub const WOOD: u8 = 2;
pub const ROOT: u8 = 3;
pub const DRIFTWOOD: u8 = 4;
pub const AERIAL: u8 = 5;
pub const CULM: u8 = 6;
pub const CAMBIUM: u8 = 7;
pub const WOUND: u8 = 10;
// Foliage and solids have independent material tags.
pub const PALM: u8 = 0;
pub const AROID: u8 = 1;
// Large aroids and bamboo split a tag. Both retain four bits of
// variation for leaf age, markings and surface detail.
pub const BAMBOO: u8 = AROID | 128;
pub const RIBBON: u8 = 2;
// Submerged, broad blades branch their veins out from the midrib.
pub const RIPPLE_LEAF: u8 = RIBBON | 128;
pub const LEAF: u8 = 3;
pub const PINNA: u8 = 4;
pub const ASPLENIUM: u8 = 5;
pub const PETAL: u8 = 6;
pub const LITTER: u8 = 7;
pub const FALL: u8 = 8;

#[derive(Clone, Copy, PartialEq, Eq)]
#[repr(i8)]
pub enum Shoot {
    Whorl = 0,
    Feather = 1,
    Capsule = 2,
}

pub const CELL_COUNT: usize = 32 * 16 * 48;
pub fn cell_index(p: V) -> usize {
    let c = ((p + v(32., 8., 48.)) / 2.)
        .clamp(V::ZERO, v(31., 15., 47.))
        .as_uvec3();
    (c.x + 32 * c.y + 512 * c.z) as usize
}

#[repr(C)]
#[derive(Clone, Copy, Pod, Zeroable)]
pub struct Vertex {
    pub p: [f32; 3],
    normal: [i8; 4],
    pub tint: [u8; 4],
    pub uv: [u16; 2],
}
impl Vertex {
    pub fn new(p: V, n: V, tint: V, mat: u8, u: f32, v: f32, wind: f32) -> Self {
        Self {
            p: p.to_array(),
            normal: [
                (n.x * 127.) as i8,
                (n.y * 127.) as i8,
                (n.z * 127.) as i8,
                // Preserve millimetre bends on small organs using the same
                // byte as the full excursion of a palm leaf.
                (wind.sqrt() * 127. + 0.5) as i8,
            ],
            tint: [
                (tint.x * 255.) as u8,
                (tint.y * 255.) as u8,
                (tint.z * 255.) as u8,
                mat,
            ],
            uv: [(u * 65535.) as u16, (v * 65535.) as u16],
        }
    }
    pub fn plain(p: V, n: V, tint: V, mat: u8) -> Self {
        Self::new(p, n, tint, mat, 0., 0., 0.)
    }
    pub fn pos(&self) -> V {
        V::from_array(self.p)
    }
    pub fn set_normal(&mut self, n: V) {
        self.normal[0] = (n.x * 127.) as i8;
        self.normal[1] = (n.y * 127.) as i8;
        self.normal[2] = (n.z * 127.) as i8;
    }
    // At a fork the longitudinal coordinates of the two branches
    // disagree. Use the sign of the radius to fade to unaligned bark.
    pub fn junction(mut self) -> Self {
        debug_assert_eq!(self.tint[3], CAMBIUM);
        self.normal[3] = -self.normal[3].abs();
        self
    }
    pub fn radius(&self) -> f32 {
        debug_assert_eq!(self.tint[3], CAMBIUM);
        (self.normal[3] as f32 / 127.).powi(2)
    }
    // The fourth signed byte is free on rigid limestone. Measure the
    // opening along the nearest fracture, shared with the rock shader.
    pub fn opening(&self) -> f32 {
        debug_assert_eq!(self.tint[3], STONE);
        self.normal[3] as f32 / 127.
    }
    // The ordinary whorl needs the moisture in the fourth byte of
    // the packed normal. The two taller forms occupy its negative range.
    pub fn shoot(mut self, form: Shoot) -> Self {
        self.normal[3] = -(form as i8);
        self
    }
    pub fn form(&self) -> Shoot {
        match self.normal[3] {
            -1 => Shoot::Feather,
            -2 => Shoot::Capsule,
            _ => Shoot::Whorl,
        }
    }

    pub fn norm(&self) -> V {
        v(
            self.normal[0] as f32,
            self.normal[1] as f32,
            self.normal[2] as f32,
        ) / 127.
    }
}

pub struct Part {
    pub full: std::ops::Range<u32>,
    pub outline: std::ops::Range<u32>,
    pub root: u32,
}

#[derive(Default)]
pub struct Mesh {
    pub verts: Vec<Vertex>,
    pub shoots: Vec<Vertex>,
    pub idx: Vec<u32>,
    pub proxy: Vec<u32>,
    pub parts: Vec<Part>,
    pub stems: Vec<crate::camera::Stem>,
    pub seepage: Vec<crate::seepage::Drip>,
    synced: usize,
}
impl Mesh {
    // Wasm memory grows in pages and cannot shrink. Pre-size the large
    // streams so the temporary backing allocations don't accumulate.
    pub fn sized(vertices: usize, triangles: usize) -> Self {
        Self {
            verts: Vec::with_capacity(vertices),
            idx: Vec::with_capacity(3 * triangles),
            ..Self::default()
        }
    }
    pub fn base(&self) -> u32 {
        self.verts.len() as u32
    }
    pub fn push(&mut self, a: Vertex) -> u32 {
        let i = self.base();
        self.verts.push(a);
        i
    }
    // The reflection pass reuses the vertex stream but can skip entire
    // features or retain just their silhouette. Untagged indices are shared.
    pub fn reduce(&mut self, start: usize, outline: &[u32]) {
        self.proxy.extend_from_slice(&self.idx[self.synced..start]);
        // Keep all triangles on a curved leaf in the same spatial bin as
        // its outline. Otherwise distant silhouettes split across cells.
        if start < self.idx.len() && self.idx.len() - start < 2400 {
            self.parts.push(Part {
                full: start as u32..self.idx.len() as u32,
                outline: self.proxy.len() as u32..(self.proxy.len() + outline.len()) as u32,
                root: self.idx[start],
            });
        }
        self.proxy.extend_from_slice(outline);
        self.synced = self.idx.len();
    }
    pub fn finish(&mut self) {
        self.reduce(self.idx.len(), &[]);
    }
    pub fn quad(&mut self, a: u32, b: u32, c: u32, d: u32) {
        self.idx.extend([a, b, c, c, d, a])
    }
    pub fn strip(&mut self, i: u32, step: u32) {
        self.quad(i, i + 1, i + 1 + step, i + step)
    }
}
