/*
 * Where the pressure equations are stored. Shared by matrix.wgsl, which writes them, and sor.wgsl, which reads them again
 * and again.
 *
 * There are four lists: for red and for black cells, each split in two kinds.
 *   plain   cells with water on all sides and no rock near: all six couplings are 1, so only the cell and the right-hand
 *           side are kept, 2 words
 *   full    all others, 9 words
 * Most rows are plain. Keeping them short halves what the solver has to read, and that is what limits it on graphics
 * chips that share their memory with the processor.
 *
 * All lists sit in one buffer after their four lengths, because phones allow only eight buffers per shader.
 */

const PLAIN_WORDS = 2u;
const FULL_WORDS = 9u;

/// The equations are those of the coarse grid of the adaptive solver (coarsen.wgsl).
override COARSE: bool = false;

/// Size of the grid that the equations are for.
fn level_size() -> vec3u {
  return select(params.gridSize, (params.gridSize + 1u) / 2u, COARSE);
}

/// Rows that fit into each list: a quarter of all cells. On the coarse grid half of them, because every cell can hold
/// water there: at the finest level, rock and air always take up more than that.
fn list_capacity() -> u32 {
  let size = level_size();
  let cells = size.x * size.y * size.z;
  return select((cells + 3u) / 4u, (cells + 1u) / 2u, COARSE);
}

/// Number of a list: 0 red plain, 1 black plain, 2 red full, 3 black full.
fn list_of(color: u32, full: bool) -> u32 {
  return color + select(0u, 2u, full);
}

/// First word of a plain row.
fn plain_row(color: u32, i: u32) -> u32 {
  return (color * list_capacity() + i) * PLAIN_WORDS;
}

/// First word of a full row.
fn full_row(color: u32, i: u32) -> u32 {
  return list_capacity() * 2u * PLAIN_WORDS + (color * list_capacity() + i) * FULL_WORDS;
}
