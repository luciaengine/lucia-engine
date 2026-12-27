/*
 * What bake.wgsl and clearance.wgsl work on: a few horizontal slices of the rock volume at a time (see rock.ts).
 */

/// Which part of the volume is being worked on.
struct Slab {
  /// World position of the volume's lower corner, in metres (ROCK_ORIGIN). Only used by bake.wgsl.
  origin: vec3f,
  /// Edge length of a voxel, in metres.
  voxel: f32,
  /// Number of voxels of the whole volume along x, y and z.
  size: vec3u,
  /// Index of the slab's lowest slice within the whole volume.
  firstSlice: u32,
}

@group(0) @binding(0) var<uniform> slab: Slab;
