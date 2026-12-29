// Rounded rectangle in plan. The die draws the high, flared nose farther
// forward than the tail. The return skin follows the very same stations.
export function rim(a,t,inset=0) {
  const x=Math.sin(a),z=Math.cos(a),r=(x**5*x+z**5*z)**(-1/6)
  const w=.207+.114*t+.009*Math.sin(t*Math.PI)-inset
  const d=.266+.227*t-inset
  return [x*r*w*(.981+.022*z),.336+t*(.293+.039*r*z),.006+.066*t+z*r*d]
}

// The inner skin is a family of rings, with non-horizontal edges. Cut each
// meridian at the same elevation. The extra half millimetre seats the
// perimeter in the wall and keeps the soil watertight at the rim.
export function section(a,h) {
  const x=Math.sin(a),z=Math.cos(a),r=(x**6+z**6)**(-1/6)
  return rim(a,h/(.293+.039*r*z),.00175)
}
const heap=.305,step=.002,levels=123
let volumes
function calibration() {
  // Integrate the measured cross sections in litres, then add a paraboloid.
  // Cache a single calibration for all placements and all levels of detail.
  let previous=0,cylinder=0
  const table=[]
  for(let i=0;i<levels;i++) {
    const h=.003+i*step
    let area=0,last=section(0,h)
    for(let j=1;j<=72;j++) {
      const p=section(j*Math.PI/36,h)
      area+=.5*(last[2]*p[0]-last[0]*p[2])
      last=p
    }
    if(i>0)cylinder+=(previous+area)*.5*step
    table.push(1000*(cylinder+.5*area*(h-.003)*heap))
    previous=area
  }
  return table
}
export function cargoLevel(litres) {
  if(litres<=0)return {litres:0,depth:0,heap:0}
  volumes??=calibration()
  let lo=0,hi=volumes.length-1
  while(hi>lo+1) {
    const mid=(lo+hi)>>1
    if(volumes[mid]<litres)lo=mid
    else hi=mid
  }
  const depth=step*(lo+(litres-volumes[lo])/(volumes[hi]-volumes[lo]))
  return {litres,depth,heap:depth*heap}
}
