import { DataTexture, RepeatWrapping, LinearFilter, LinearMipmapLinearFilter, Color } from 'three'
import { finishMaterial } from './resources.js'

const tau = Math.PI * 2
// Untinted colours, shared by all sets so that a second set does not tint a tinted colour.
const originals = new WeakMap()
const surfaces = new Map()
const smooth = t => t*t*(3-2*t)
const lerp = (a,b,t) => a+(b-a)*t
function periodicNoise(seed) {
  const values = new Float32Array(65536)
  let state = seed | 0
  for (let i=0;i<values.length;i++) {
    state = Math.imul(state,1664525) + 1013904223 | 0
    values[i] = (state >>> 0) / 4294967296 - .5
  }
  const v = (i,j) => values[(i & 255) + ((j & 255) << 8)]
  return (u,w,n,m=n) => {
    const x = (u - Math.floor(u))*n, y = (w - Math.floor(w))*m
    const a = Math.floor(x), b = Math.floor(y), c = (a+1)%n, d = (b+1)%m
    return lerp(lerp(v(a,b),v(c,b),smooth(x-a)),lerp(v(a,d),v(c,d),smooth(x-a)),smooth(y-b))
  }
}

// Metric texture coordinates. A latewood band is darker, denser and less rough.
// Keep the colour data linear so the same relief can drive the height channel.
function surface(name, size, noise) {
  const bytes = new Uint8Array(size*size*4)
  for (let j=0;j<size;j++) for (let i=0;i<size;i++) {
    const u=i/size, v=j/size, k=(j*size+i)*4
    let value
    if (name==='limestone') {
      // Fine calcite, fossil grains and a few dark pinholes. The larger
      // streaks, sheltered cuts and earth stain follow the actual carving.
      const grit = noise(u,v,241), pore = Math.max(0, noise(u,v,137)-.315)
      value = .838 + .084*noise(u,v,48) + .156*noise(u,v,116) + .262*grit - 1.36*pore
    } else if (name==='stone') {
      const field = noise(u,v,4)*.26 + noise(u,v,11)*.19 + noise(u,v,32)*.15 +
        noise(u,v,86)*.19 + noise(u,v,241)*.28
      value = .83 + field - .19*Math.max(0,noise(u,v,126)-.32)*5
    } else {
      const drift = noise(u,v,4,6)*.042 + noise(u,v,11,18)*.006
      const x = Math.sin(tau*(u-.31))*.56, y = Math.sin(tau*(v-.58))
      const knot = Math.exp(-13*x*x-42*y*y)
      const w = name==='endgrain' ? Math.hypot(u-.5,v-.5) + drift :
        v + drift + .022*y*knot + .012*Math.sin(tau*u)
      const stripe = .5+.5*Math.sin(tau*(w*29 + noise(u,w,3,32)*.6))
      const fibre = noise(u,w,19,247)
      value = .865 + .21*noise(u,w,5,71) + .25*fibre - .23*stripe**5 - .28*knot +
        .08*noise(u,w,86,250)
    }
    const b = Math.min(255,Math.max(0,Math.round(value*255)))
    const rock=name==='stone'||name==='limestone'
    bytes[k]=b
    bytes[k+1]=rock ? b : b*.98
    bytes[k+2]=rock ? b : b*.93
    bytes[k+3]=255
  }
  const texture = new DataTexture(bytes,size,size)
  texture.name = 'KonstruktJS '+name
  texture.wrapS=texture.wrapT=RepeatWrapping
  texture.magFilter=LinearFilter
  texture.minFilter=LinearMipmapLinearFilter
  texture.generateMipmaps=true
  texture.anisotropy=4
  texture.repeat.set(...(name==='wood' ? [.55,2.4] : name==='stone' ? [1.32,1.32] : name==='limestone' ? [.96,.96] : [3,3]))
  texture.needsUpdate=true
  return texture
}

/** Share one set across builds. Dispose it separately after the last group. */
export function createFinishes({size=512,seed=7}={}) {
  if (![128,256,512,1024].includes(size)) throw new RangeError('Choose 128, 256, 512 or 1024 texels.')
  if (!Number.isInteger(seed)) throw new TypeError('Expected an integer grain seed.')
  const textures = new Map(), borrowed = new Set()
  let noise
  function texture(finish) {
    const key = [seed, size, finish].join('/')
    if (!textures.has(key)) {
      let entry = surfaces.get(key)
      if (!entry) {
        entry = { map: surface(finish, size, noise ??= periodicNoise(seed)), users: 0 }
        surfaces.set(key, entry)
      }
      entry.users++
      textures.set(key, entry)
    }
    return textures.get(key).map
  }
  return {
    apply(group, {wood=0xffffff,stone=0xffffff,relief=1}={}) {
      if (!Number.isFinite(relief) || relief < 0) throw new RangeError('Relief must be finite and non-negative.')
      group.traverse(mesh=>{
        if (!mesh.isMesh || !mesh.geometry.attributes.uv) return
        const role=mesh.material.name
        if (!['wood','stone','endgrain'].includes(role)) return
        const m=finishMaterial(mesh, borrowed)
        const finish=role==='stone' && m.userData.finish==='limestone' ? 'limestone' : role
        if (!originals.has(m)) originals.set(m,m.color.clone())
        const rock=role==='stone'
        m.color.copy(originals.get(m)).multiply(new Color(rock ? stone : wood)).multiplyScalar(rock?1.12:1.28)
        m.map=m.bumpMap=m.roughnessMap=texture(finish)
        m.bumpScale=(finish==='stone' ? .016 : .004)*relief
        m.roughness=rock?1:.88
        m.needsUpdate=true
      })
      return group
    },
    dispose() {
      for (const material of borrowed) material.dispose()
      borrowed.clear()
      for (const [key, entry] of textures) {
        if (--entry.users) continue
        surfaces.delete(key)
        entry.map.dispose()
      }
      textures.clear()
      noise = undefined
    }
  }
}
