import loaders from './generated/lazy.js'

// Cached buildObject functions behind dynamic imports, shared by src/lazy.js and
// the demo. A core family loads the renderer and its core emitters only; a
// collection loads the renderer and exactly its own emitter. A failed chunk is
// forgotten so that a later call can retry.
const cores={
  garden:()=>import('./garden/core.js'),
  market:()=>import('./market/core.js'),
  street:()=>import('./street/core.js')
}
const ready=new Map()
function cached(key,load,name) {
  if (!ready.has(key)) {
    const build=Promise.all([import('./render.js'),load()]).then(([{builders},{emit}])=>{
      if (typeof emit!=='function') throw new TypeError(name+' has no emitter')
      return builders(emit).buildObject
    })
    build.catch(()=>ready.delete(key))
    ready.set(key,build)
  }
  return ready.get(key)
}
/** buildObject for the core kinds of one family, without any collection geometry. */
export function coreBuilder(family) {
  if (!Object.hasOwn(cores,family)) return Promise.reject(new RangeError('Unknown family '+family))
  return cached('core:'+family,cores[family],'Family '+family)
}
/** buildObject for the kinds of one registered collection. */
export function collectionBuilder(slug) {
  if (!Object.hasOwn(loaders,slug)) return Promise.reject(new RangeError('Unknown collection '+slug))
  return cached('collection:'+slug,loaders[slug],'Collection '+slug)
}
