//! Root and shelter conditions for the travelling gust field. Use the actual
//! wood radii and rock volume, so two plants at the same elevation need not
//! receive the same load. A joint and everything attached to it sample one
//! continuous displacement even when they were grown by different systems.
use crate::{
    geology::{Stone, bed},
    math::*,
    mesh::{CAMBIUM, Mesh},
};

pub const SIZE: [u32; 3] = [64, 80, 224];
pub const ORIGIN: V = V::new(-8., -4., -31.);
pub const STEP: f32 = 0.25;
pub const DRIFT: V = V::new(0.541, 0., 0.841);
const X: usize = SIZE[0] as usize;
const Y: usize = SIZE[1] as usize;
const Z: usize = SIZE[2] as usize;

fn index(x: usize, y: usize, z: usize) -> usize {
    x + X * (y + Y * z)
}

fn centre(x: usize, y: usize, z: usize) -> V {
    ORIGIN + (v(x as f32, y as f32, z as f32) + V::splat(0.5)) * STEP
}

fn rigidity(timber: &Mesh) -> Vec<u8> {
    let mut wood = vec![0u8; X * Y * Z];
    for a in &timber.verts {
        if a.tint[3] != CAMBIUM {
            continue;
        }
        let p = (a.pos() - ORIGIN) / STEP;
        if p.min_element() < 0. || p.x >= X as f32 || p.y >= Y as f32 || p.z >= Z as f32 {
            continue;
        }
        let i = index(p.x as usize, p.y as usize, p.z as usize);
        let mass = (255. * smooth(0.014, 0.184, a.radius())) as u8;
        wood[i] = wood[i].max(mass);
    }
    // Spread the stiffness of a supporting limb into the first few
    // decimetres of its children. The separable kernel keeps the
    // deflection continuous through the collars of the branches.
    for (n, stride) in [(X, 1), (Y, X), (Z, X * Y)] {
        for start in (0..wood.len()).step_by(n * stride) {
            for j in start..start + stride {
                let mut prev = wood[j];
                for h in 0..n - 1 {
                    let i = j + h * stride;
                    let here = wood[i];
                    let side = prev.max(wood[i + stride]);
                    wood[i] = here.max((side as f32 * 0.614) as u8);
                    prev = here;
                }
                let i = j + (n - 1) * stride;
                wood[i] = wood[i].max((prev as f32 * 0.614) as u8);
            }
        }
    }
    wood
}

pub fn survey(stone: &Stone, timber: &Mesh) -> Vec<[u8; 4]> {
    let wood = rigidity(timber);
    let mut field = vec![[0u8; 4]; wood.len()];
    let upwind = V::Y * 0.115 - DRIFT;
    for z in 0..Z {
        for x in 0..X {
            let origin = centre(x, 0, z);
            let floor = bed(origin.x, origin.z);
            let mut height = 0.;
            for y in 0..Y {
                let p = centre(x, y, z);
                let d = stone.dist(p).min(p.y - floor);
                let gap = d.clamp(0., 1.);
                let mut lee = 0.;
                if d > 0. {
                    // A wall casts a wind shadow down the canyon. The
                    // faster canopy flow mixes back into the sheltered air.
                    for (reach, weight) in [(0.56, 0.43), (1.42, 0.31), (3.24, 0.26)] {
                        let space = stone.dist(p + reach * upwind);
                        lee += weight * smooth(-0.11, 0.17 + 0.203 * reach, space);
                    }
                }
                height = (height + STEP) * smooth(-0.065, 0.31, d);
                let i = index(x, y, z);
                field[i] = [
                    (gap * 255.) as u8,
                    (lee * 255.) as u8,
                    wood[i],
                    (255. * smooth(0.16, 5.86, height)) as u8,
                ];
            }
        }
    }
    field
}

#[test]
fn an_attached_shoot_inherits_its_limb_stiffness() {
    use crate::mesh::Vertex;
    let mut m = Mesh::default();
    for (x, radius) in [(12, 0.16), (39, 0.071), (X - 2, 0.18)] {
        let p = centre(x, 19, 76);
        m.push(Vertex::new(p, V::Y, V::ONE, CAMBIUM, 0., 0., radius));
    }
    let grid = rigidity(&m);
    let at = |x, y, z| grid[index(x, y, z)];
    let core = at(12, 19, 76);
    let adjacent = at(13, 19, 76);
    assert!(core > adjacent && adjacent > at(39, 19, 76));
    assert_eq!(adjacent, at(11, 19, 76));
    assert_eq!(adjacent, at(12, 20, 76));
    assert_eq!(adjacent, at(12, 19, 75));
    assert_eq!(at(14, 19, 76), 0);
    assert_eq!(at(X - 1, 19, 76), at(X - 3, 19, 76));
    assert_eq!(at(0, 20, 76), 0);
}
