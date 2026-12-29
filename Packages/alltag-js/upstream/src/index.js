import { builders } from './render.js'
import { emitGarden } from './garden.js'
import { emitStreet } from './street.js'
import { emitMarket } from './market.js'

export * from './plan.js'
export { placeSet, movePlacement } from './placement.js'
export { effectsBetween, stack, fitBicycle } from './use.js'
export { createMaterials, finishes } from './materials.js'
export { createGraphics } from './signs.js'
export { loadFamily, loadObject } from './lazy.js'
export { fromKonstrukt } from './konstrukt.js'

const emitters={garden:emitGarden,street:emitStreet,market:emitMarket}
export const {buildObject,prepareObject}=builders((b,p)=>emitters[p.family](b,p))
