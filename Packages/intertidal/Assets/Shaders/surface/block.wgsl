/*
 * Shared by the passes that run only on listed blocks (resolve, surfblur); blocks.wgsl makes the list.
 * Those passes are dispatched indirectly with (number of blocks, 2, 1) workgroups: two workgroups share one block of
 * 8 x 8 x 8 voxels, each taking a half that is 4 voxels high.
 */

/// Blocks near water. Each entry packs the block's x, y and z into 10 bits each.
@group(0) @binding(9) var<storage, read> blockList: array<u32>;

/// First voxel that a workgroup is responsible for. `workgroup.x` picks the block, `workgroup.y` its lower or upper
/// half.
fn block_origin(workgroup: vec3u) -> vec3u {
  let packed = blockList[workgroup.x];
  return vec3u(packed & 1023u, (packed >> 10u) & 1023u, packed >> 20u) * 8u + vec3u(0, 0, workgroup.y * 4u);
}
