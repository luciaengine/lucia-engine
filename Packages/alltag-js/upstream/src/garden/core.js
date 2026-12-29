import { wheelbarrow } from './wheelbarrow.js'
import { wateringCan } from './can.js'
import { tool } from './tools.js'
import { crate, foldingChair } from './furniture.js'
import { equipment } from './workshop.js'
import { isTool } from '../catalog.js'
import { collectionOf } from '../plan.js'

// Core garden kinds only. src/garden.js adds the collection kinds, so the lazy
// loader can build a core kind without any supplemental geometry.
export function emit(builder,plan) {
  if (plan.family!=='garden') throw new RangeError('Expected a garden plan')
  if (collectionOf(plan.kind)) throw new RangeError('Unknown garden object '+plan.kind)
  const make=isTool(plan.kind)?tool:({wheelbarrow,wateringCan,crate,foldingChair})[plan.kind]??equipment
  make(builder,plan)
}
