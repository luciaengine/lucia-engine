import { DataArrayTexture, LinearFilter, LinearMipmapLinearFilter, SRGBColorSpace } from 'three'
import { layers, paintPanels, size } from './panels.js'

export const panelBytes = size * size * 4 * layers.count

function checked(data) {
  if (!(data instanceof Uint8Array) || data.length !== panelBytes)
    throw new TypeError('panels must be the ' + panelBytes + ' bytes of paintRoomPanels() from konstruktjs/rooms, or a promise of them.')
  return data
}

function arrayTexture(data) {
  const map = new DataArrayTexture(data, size, size, layers.count)
  map.name = 'KonstruktJS room panels'
  map.colorSpace = SRGBColorSpace
  map.magFilter = LinearFilter
  map.minFilter = LinearMipmapLinearFilter
  map.generateMipmaps = map.needsUpdate = true
  return map
}

// One set for the whole town for each kind of lamp or supplied painting, even
// when different streets have different lighting controls. The materials
// borrow it until the last dispose().
const shared = new Map()

export function roomPanels(material, light = 'electric', source) {
  const key = source ?? light
  let set = shared.get(key)
  if (!set) {
    set = { users: 0, ready: Promise.resolve() }
    if (typeof source?.then === 'function') {
      // Empty rooms until the bytes are there. Deep recesses are dark anyway.
      set.map = arrayTexture(new Uint8Array(panelBytes))
      set.ready = Promise.resolve(source).then(data => {
        set.map.image.data = checked(data)
        set.map.needsUpdate = true
      })
      // The host sees a failure through material.ready.
      set.ready.catch(() => {})
    } else set.map = arrayTexture(source === undefined ? paintPanels({ lamp: light }) : checked(source))
    shared.set(key, set)
  }
  set.users++
  function release() {
    material.removeEventListener('dispose', release)
    if (--set.users === 0) { set.map.dispose(); shared.delete(key) }
  }
  material.addEventListener('dispose', release)
  return set
}
