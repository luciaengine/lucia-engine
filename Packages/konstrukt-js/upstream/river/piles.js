import { member, xyz } from '../crossings/geometry.js'
import { heart } from './parts.js'

// A driven post keeps its surveyed end below the exposed joint, even
// where the bank rises into the first frame.
export function drivePile(m, f, role, x, z, top, size, depth, bevel = .024, color = heart) {
  const { at, u, v, waterY, bed } = f, ground = bed(x, z)
  if (ground < waterY - 16 || ground > waterY + 12) throw new RangeError('Check the river bed at the pile.')
  const base = Math.min(ground, waterY - .15, top - .33) - depth
  const head = at(x, z, top), foot = at(x, z, base)
  const levels = [base]
  if (m.full) for (const y of [waterY - .14, waterY + .07, waterY + .29])
    if (y > base + .04 && y < top - .04) levels.push(y)
  levels.push(top)
  const pile = member(m, role, 'wood', color, levels.map(y => ({ center: at(x, z, y), across: u, vertical: v })),
    size, size, { bevel })
  m.plan.footings.push({ id: pile.id, position: xyz(at(x, z, ground)), embed: ground - base, waterY })
  const post = { id: pile.id, foot: xyz(foot), head: xyz(head), width: size, bedY: ground }
  if (base < waterY && top > waterY) post.waterline = xyz(at(x, z, waterY))
  return post
}

export function pileSite(frame, waterY, heightAt, depth) {
  const { at } = frame
  const bed = (x, z) => {
    const p = at(x, z)
    return heightAt ? heightAt(p.x, p.z) : waterY - depth
  }
  return { ...frame, bed, waterY }
}
