import { vec } from '../crossings/geometry.js'

function rowAt(path,s) {
  const p = path.at(s), q = path.at(s,1)
  return {s,center:vec(p.x,0,p.z),across:vec(q.x-p.x,0,q.z-p.z).normalize()}
}
const point = (r,t,y) => r.center.clone().addScaledVector(r.across,t).setY(y)
function verifyRoute(rows, half) {
  // Any inverted offset triangle would fold the wearing course over itself.
  for (let i=1;i<rows.length;i++) {
    const a=rows[i-1], b=rows[i]
    for (const sign of [-1,1]) {
      const along=point(b,half*sign,0).sub(point(a,half*sign,0))
      for (const {across} of [a,b]) if (along.x*across.z-along.z*across.x<1e-6)
        throw new RangeError('The edges fold into the bend. Widen the turn or use a narrower profile.')
    }
  }
}

// Top triangles and the navigation quads use the same diagonal even when the
// four corners of a tile lie on a warped stretch of road.
function face(batch,a,b,c,d,u,v,tone,u0=0,v0=0) {
  const diagonal=c.clone().sub(a)
  const n=b.clone().sub(a).cross(diagonal).normalize()
  const m=diagonal.cross(d.clone().sub(a)).normalize()
  if (!n.lengthSq() || !m.lengthSq()) throw new RangeError('Degenerate strip section.')
  const i=batch.vertex(a,n,u0,v0,tone)
  batch.vertex(b,n,u0+u,v0,tone)
  batch.vertex(c,n,u0+u,v0+v,tone)
  if (n.dot(m)>.99999999) {
    batch.vertex(d,n,u0,v0+v,tone)
    batch.quad(i,i+1,i+2,i+3)
  } else {
    batch.vertex(a,m,u0,v0,tone)
    batch.vertex(c,m,u0+u,v0+v,tone)
    batch.vertex(d,m,u0,v0+v,tone)
    batch.indices.push(i,i+1,i+2,i+3,i+4,i+5)
  }
}

// Add the rear and four returns of an oriented quad. Keep the same diagonal
// on a warped bed so the underside cannot cross the walking surface.
export function backAndEdges(batch, front, offset) {
  const back = front.map(p => p.clone().add(offset))
  const [a, b, c, d] = back
  face(batch, a, d, c, b, a.distanceTo(d), a.distanceTo(b), .76)
  for (let i = 0; i < 4; i++) {
    const j = (i + 1) % 4
    face(batch, front[i], back[i], back[j], front[j], offset.length(), front[i].distanceTo(front[j]), .87)
  }
}

export { rowAt, point, verifyRoute, face }
