// The survey and plan layers deliberately have no Three.js dependency.
export const X = [1, 0, 0], Y = [0, 1, 0], Z = [0, 0, 1], O = [0, 0, 0]
export const add = (a,b) => a.map((v,i) => v + b[i])
export const sub = (a,b) => a.map((v,i) => v - b[i])
export const mul = (a,k) => a.map(v => k*v)
export const dot = (a,b) => a.reduce((s,v,i) => s + v*b[i], 0)
export const cross = ([x,y,z],[a,b,c]) => [y*c-z*b,z*a-x*c,x*b-y*a]
export function unit(a) {
  const d = Math.hypot(...a)
  if (!(d > 1e-8 && Number.isFinite(d))) throw new RangeError('Expected a non-zero direction')
  return mul(a,1/d)
}
export const clamp = (x,lo=0,hi=1) => Math.min(hi,Math.max(lo,x))
export function number(value, name, lo=-Infinity, hi=Infinity) {
  if (!Number.isFinite(value) || value < lo || value > hi) {
    throw new RangeError('Invalid '+name+': expected a finite number in ['+lo+', '+hi+']')
  }
  return value
}
export function vector(p,name='position') {
  if (!Array.isArray(p) || p.length!==3 || !p.every(Number.isFinite)) throw new TypeError('Invalid '+name)
  return p.slice()
}
export function hash(...keys) {
  let h=2166136261
  for (const key of keys) {
    const s=String(key)
    for (let i=0;i<s.length;i++) h=Math.imul(h^s.charCodeAt(i),16777619)
    h=Math.imul(h^255,16777619)
  }
  h=Math.imul(h^(h>>>16),0x7feb352d)
  h=Math.imul(h^(h>>>15),0x846ca68b)
  return (h^(h>>>16))>>>0
}
export const sample = (...keys) => hash(...keys)/4294967296

// Rigid frames use columns, with Y up. A hinge carries its rest pivot to 'to'.
export function hinge(axis=Y, angle=0, pivot=O, to=pivot) {
  const s=Math.sin(angle), c=Math.cos(angle)
  const turn=v=>add(add(mul(v,c),mul(cross(axis,v),s)),mul(axis,dot(axis,v)*(1-c)))
  const frame={x:turn(X),y:turn(Y),z:turn(Z),origin:to.slice()}
  frame.origin=sub(to,dir(frame,pivot))
  return frame
}
export const identity={x:X,y:Y,z:Z,origin:O}
export const dir = (f,[x,y,z]) => [0,1,2].map(i=>x*f.x[i]+y*f.y[i]+z*f.z[i])
export const point = (f,p) => add(f.origin,dir(f,p))
export const inverseDir = (f,v) => [dot(f.x,v),dot(f.y,v),dot(f.z,v)]
export const compose = (a,b) => ({x:dir(a,b.x),y:dir(a,b.y),z:dir(a,b.z),origin:point(a,b.origin)})
export function checkFrame(f) {
  for (const key of ['origin','x','y','z']) vector(f[key],key)
  if ([f.x,f.y,f.z].some(v=>Math.abs(dot(v,v)-1)>1e-5) ||
      Math.abs(dot(f.x,f.y))>5e-4 || Math.abs(dot(cross(f.x,f.y),f.z)-1)>2e-5) throw new RangeError('Expected a right-handed rigid frame')
  return f
}
export function toMatrix(f) {
  return [...f.x,0,...f.y,0,...f.z,0,...f.origin,1]
}
