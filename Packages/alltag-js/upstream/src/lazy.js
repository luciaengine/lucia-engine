import { familyOf, collectionOf, checkPlan } from './plan.js'
import { coreBuilder, collectionBuilder } from './lazy-builders.js'
import loaders from './generated/lazy.js'

// Use this entry point for a mixed library with no eager geometry imports.
// loadFamily returns a whole family module, including its collections.
export async function loadFamily(kind) {
  switch(familyOf(kind)) {
    case 'garden': return import('./garden.js')
    case 'market': return import('./market.js')
    case 'street': return import('./street.js')
    default: throw new RangeError('Unknown object '+kind)
  }
}
// loadObject imports only the shared renderer plus either the core emitters of
// the plan's family or exactly one collection emitter.
export async function loadObject(plan,options) {
  checkPlan(plan)
  const slug=collectionOf(plan.kind)
  const buildObject=!slug?await coreBuilder(plan.family):
    Object.hasOwn(loaders,slug)?await collectionBuilder(slug):(await loadFamily(plan.kind)).buildObject
  return buildObject(plan,options)
}
