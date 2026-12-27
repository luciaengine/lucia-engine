//! Each shoot carries its own size and maximum visible distance.
//! Neighbouring groups can share a draw, with their smaller shoots
//! receding into the continuous mat before they leave the draw list.
use super::*;

struct Colony {
    form: Shoot,
    center: V,
    radius: V,
    start: u32,
    ends: [u32; 24],
}

pub(super) struct Cushions {
    roots: Buffer,
    blades: Buffer,
    colonies: Vec<Colony>,
}

const LEAVES: u16 = 9;
const SIMPLIFIED: u32 = LEAVES as u32 * 12;
const DETAILED: u32 = LEAVES as u32 * 30;

// A 12-internode rachis and two rows of 12 curved leaves, then
// the spore stalk, neck and capsule. Each uses a different contiguous
// range of vertex IDs in moss.wgsl. All three are instanced from roots.
const PLUME: u32 = SIMPLIFIED + DETAILED;
const POD: u32 = PLUME + 12 * 3 * 6 + 24 * 6 * 3;
const END: u32 = POD + 13 * 5 * 6;
fn tube(indices: &mut Vec<u16>, start: u16, rings: u16, sides: u16) {
    for j in 0..rings - 1 {
        let row = start + j * sides;
        for i in 0..sides {
            let a = row + i;
            let b = row + (i + 1) % sides;
            indices.extend([a, b, a + sides, b, b + sides, a + sides]);
        }
    }
}

impl Cushions {
    pub(super) fn new(d: &Device, mut points: Vec<Vertex>) -> Self {
        let grid = |v: &Vertex| {
            let [x, y, z] = (v.pos() * 2.5).floor().as_ivec3().to_array();
            ((v.form() as u32) << 18) | (x + 24 + 64 * (y + 4 + 32 * (z + 74))) as u32
        };
        points.sort_unstable_by_key(|v| (grid(v) << 8) | (255 - v.tint[3]) as u32);
        let mut colonies = vec![];
        let mut start = 0;
        for cell in points.chunk_by(|a, b| grid(a) == grid(b)) {
            let mut lo = cell[0].pos();
            let mut hi = lo;
            for v in cell {
                lo = lo.min(v.pos());
                hi = hi.max(v.pos());
            }
            let ends = std::array::from_fn(|i| {
                let min = (i as f32 * (255. / 24.)).floor() as u8;
                start + cell.partition_point(|v| v.tint[3] >= min) as u32
            });
            colonies.push(Colony {
                form: cell[0].form(),
                center: (lo + hi) * 0.5,
                radius: (hi - lo) * 0.5 + V::splat(0.105),
                start,
                ends,
            });
            start += cell.len() as u32;
        }
        let roots = d.create_buffer_init(&util::BufferInitDescriptor {
            label: Some("Moss roots"),
            contents: bytemuck::cast_slice(&points),
            usage: BufferUsages::VERTEX,
        });
        let mut shape = Vec::with_capacity(END as usize);
        // Keep the base, tip and two rows along the blade at all distances.
        // Three intermediate rows open in the last eighty centimetres.
        for i in 0..LEAVES {
            shape.extend([0, 3, 4, 4, 3, 7, 4, 7, 8, 8, 7, 11].map(|j| i * 12 + j));
        }
        for i in 0..LEAVES {
            for j in 0..10 {
                let a = i * 12 + j;
                let b = a + 1;
                if j % 2 == 0 {
                    shape.extend([a, b, a + 2]);
                } else {
                    shape.extend([b, a, a + 2]);
                }
            }
        }
        debug_assert_eq!(shape.len(), PLUME as usize);
        tube(&mut shape, 108, 13, 3);
        for i in 0..24 {
            for j in 0..6 {
                let a = 147 + i * 8 + j;
                let b = a + 1;
                if j % 2 == 0 {
                    shape.extend([a, b, a + 2]);
                } else {
                    shape.extend([b, a, a + 2]);
                }
            }
        }
        debug_assert_eq!(shape.len(), POD as usize);
        tube(&mut shape, 339, 14, 5);
        debug_assert_eq!(shape.len(), END as usize);
        let blades = d.create_buffer_init(&util::BufferInitDescriptor {
            label: Some("Moss spiral"),
            contents: bytemuck::cast_slice(&shape),
            usage: BufferUsages::INDEX,
        });
        Self {
            roots,
            blades,
            colonies,
        }
    }

    pub(super) fn draw(&self, pass: &mut RenderPass, vp: Mat4, eye: V) {
        pass.set_index_buffer(self.blades.slice(..), IndexFormat::Uint16);
        pass.set_vertex_buffer(0, self.roots.slice(..));
        let [x, y, z, w] = vp.transpose().to_cols_array_2d().map(Vec4::from_array);
        let planes = [w + x, w - x, w + y, w - y, z, w - z];
        let mut run = 0..0;
        let mut indices = 0..SIMPLIFIED;
        for clump in &self.colonies {
            let c = clump.center;
            let h = clump.radius;
            let nearest = ((c - eye).abs() - h).max(V::ZERO).length_squared();
            if nearest > 3.67 * 3.67 {
                continue;
            }
            let end = clump.ends[(nearest.sqrt() * 6.) as usize];
            if end == clump.start
                || planes
                    .iter()
                    .any(|p| p.dot(c.extend(1.)) + p.truncate().abs().dot(h) < 0.)
            {
                continue;
            }
            let shape = match clump.form {
                Shoot::Capsule => POD..END,
                Shoot::Feather => PLUME..POD,
                Shoot::Whorl if nearest < 0.81 * 0.81 => SIMPLIFIED..PLUME,
                Shoot::Whorl => 0..SIMPLIFIED,
            };
            if run.end != clump.start || indices != shape {
                if !run.is_empty() {
                    pass.draw_indexed(indices, 0, run.clone());
                }
                indices = shape;
                run.start = clump.start;
            }
            run.end = end;
        }
        if !run.is_empty() {
            pass.draw_indexed(indices, 0, run);
        }
    }
}
