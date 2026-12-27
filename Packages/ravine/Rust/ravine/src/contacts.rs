//! Acceleration structure for spray and short reflected rays at the
//! plunge pool. Both can hit either side of displaced cliff faces.
use crate::{
    hydraulics::IMPACT,
    math::*,
    mesh::{Mesh, STONE},
};

const LEAF: usize = 6;
pub const COUNT: u32 = 10_400;
pub const STRIDE: u32 = 2 * 64 + 3 * 16;

/// Preorder tree shared with cliff.wgsl. A box records the first node
/// beyond its subtree. Leaves also store their triangles immediately
/// after the box, with one corner and two precomputed edges per face.
#[repr(C)]
#[derive(Clone, Copy, bytemuck::Pod, bytemuck::Zeroable)]
pub struct Node {
    a: [f32; 3],
    after: u32,
    b: [f32; 3],
    faces: u32,
    c: [f32; 3],
    pad: u32,
}

type Face = [V; 3];

fn bounds(f: &Face) -> (V, V) {
    (f[0].min(f[1]).min(f[2]), f[0].max(f[1]).max(f[2]))
}

fn subtree(nodes: &mut Vec<Node>, faces: &mut [Face]) {
    let (lo, hi) = faces
        .iter()
        .map(bounds)
        .reduce(|(a, b), (c, d)| (a.min(c), b.max(d)))
        .unwrap();
    let at = nodes.len();
    let leaf = faces.len() <= LEAF;
    nodes.push(Node {
        a: lo.to_array(),
        after: 0,
        b: hi.to_array(),
        faces: if leaf { faces.len() as u32 } else { 0 },
        c: [0.; 3],
        pad: 0,
    });
    if leaf {
        nodes.extend(faces.iter().map(|&[a, b, c]| Node {
            a: a.to_array(),
            b: (b - a).to_array(),
            c: (c - a).to_array(),
            after: 0,
            faces: 0,
            pad: 0,
        }));
    } else {
        let span = hi - lo;
        let axis = if span.x >= span.y && span.x >= span.z {
            0
        } else if span.y > span.z {
            1
        } else {
            2
        };
        let center = |q: &Face| q[0][axis] + q[1][axis] + q[2][axis];
        let split = faces.len() / 2;
        faces.select_nth_unstable_by(split, |l, r| center(l).total_cmp(&center(r)));
        let (l, r) = faces.split_at_mut(split);
        subtree(nodes, l);
        subtree(nodes, r);
    }
    nodes[at].after = nodes.len() as u32;
}

pub fn build(m: &Mesh) -> Vec<Node> {
    // At most 4.1 m/s vertically gives less than 0.86 m of rise
    // and 0.84 s aloft. Include the launch footprint and a margin
    // for the wave and for both signs of the horizontal velocity.
    // The rays visible by internal reflection can turn back toward
    // the riverbed. Include their entire 1.36 m segment below water.
    let lo = IMPACT - v(3.125, 1.63, 3.125);
    let hi = IMPACT + v(3.125, 1.173, 3.125);
    let mut faces = Vec::new();
    for &tri in m.idx.as_chunks::<3>().0 {
        if m.verts[tri[0] as usize].tint[3] != STONE {
            continue;
        }
        let f = tri.map(|i| m.verts[i as usize].pos());
        let (a, b) = bounds(&f);
        if a.cmple(hi).all() && b.cmpge(lo).all() {
            faces.push(f);
        }
    }
    let mut nodes = Vec::with_capacity(faces.len() * 2);
    if !faces.is_empty() {
        subtree(&mut nodes, &mut faces);
    }
    nodes
}

#[cfg(test)]
pub fn validate_cliff(rock: &Mesh) {
    let nodes = build(rock);
    assert!(!nodes.is_empty() && std::mem::size_of_val(nodes.as_slice()) < 128 * 1024 * 1024);
    assert_eq!(nodes[0].after as usize, nodes.len());
    fn walk(nodes: &[Node], i: usize) -> usize {
        let n = nodes[i];
        let lo = V::from_array(n.a);
        let hi = V::from_array(n.b);
        let encloses = |p: V| p.cmpge(lo - 1e-5).all() && p.cmple(hi + 1e-5).all();
        let mut j = i + 1;
        if n.faces == 0 {
            for _ in 0..2 {
                let child = nodes[j];
                assert!(encloses(V::from_array(child.a)) && encloses(V::from_array(child.b)));
                j = walk(nodes, j);
            }
        } else {
            for _ in 0..n.faces {
                let f = nodes[j];
                let a = V::from_array(f.a);
                assert!(
                    encloses(a)
                        && encloses(a + V::from_array(f.b))
                        && encloses(a + V::from_array(f.c))
                );
                j += 1;
            }
        }
        assert_eq!(j, n.after as usize);
        j
    }
    walk(&nodes, 0);
    // The flight record holds the current drop and the last splash
    // of two out of every five particle instances.
    assert_eq!(COUNT, 26000 / 5 * 2);
}
