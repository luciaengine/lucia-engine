export function bed(x,y,z) {
  return y-.085*x+.04*z+.035*Math.sin(.82*x+.63*z)+.011*Math.sin(2.4*x-.71*z)
}

export function sediment(x,y,z) {
  const h=bed(x,y,z)
  return h+.022*Math.sin(h*3.1+x*.79+z*.66)+.014*Math.sin(2.2*x+z*1.41)
}

export const lithologies = {
  sandstone: {color:[.301,.143,.098], roughness:.91, tile:1.2},
  gohrisch: {color:[.166,.152,.133], roughness:.94, tile:1.58},
  limestone: {color:[.394,.371,.307], roughness:.84, tile:1.1},
  granite: {color:[.246,.235,.213], roughness:.83, tile:1.15},
  basalt: {color:[.096,.113,.137], roughness:.82, tile:1.3},
  concretion: {color:[.262,.243,.207], roughness:.9, tile:1.1},
  badland: {color:[.352,.262,.19], roughness:.95, tile:1.4},
  karst: {color:[.226,.235,.238], roughness:.88, tile:1.2},
  tufa: {color:[.3,.278,.226], roughness:.96, tile:.9}
}

// Stable across ordering, streaming boundaries and changes to other channels.
export function stream(seed,id,channel) {
  if(!Number.isFinite(seed))throw RangeError('seed must be finite')
  let s=2166136261
  for(const c of JSON.stringify([seed,id,channel])) s=Math.imul(s^c.charCodeAt(0),16777619)
  return () => {
    s=(s+0x6d2b79f5)|0
    let t=Math.imul(s^(s>>>15),1|s)
    t^=t+Math.imul(t^(t>>>7),61|t)
    return ((t^(t>>>14))>>>0)/4294967296
  }
}

export function grain(rock,x,y,z,h=rock==='gohrisch'?elbeBed(x,y,z):sediment(x,y,z)) {
  const fine=Math.sin(58*x+137*y+31*z)*Math.cos(111*z-41*x)
  if(rock==='gohrisch')return .97+.044*fine+.052*Math.sin(16*h+.61*Math.sin(7*x+4*z))
  if(rock==='basalt') return 1+.05*fine
  if(rock==='concretion'||rock==='badland'||rock==='karst'||rock==='tufa') return .99+.035*fine
  if(rock==='granite') return 1+.056*fine+.09*Math.sin(x*2.7-z*2.1+y*.64)
  if(rock==='limestone') return .95+.065*Math.sin(11*h)+.07*fine
  const phase=(h+.125*Math.sin(h*3.13+.47))*2*Math.PI/.47
  return 1.034-.058*Math.cos(phase)+.033*Math.sin(h*36+.5)+.028*Math.cos(h*95)+.037*fine
}

// Gently dipping pale sand, separated by erodible seams. Both the rock
// field and the color field address the beds in the original coordinates.
export function elbeBed(x,y,z) {
  return y-.045*x+.023*z+.037*Math.sin(1.7*x-.51*z)+.011*Math.sin(3.9*x+.93*z)
}

function elbeMineral(x,h,z) {
  const u=x+.34*z
  const wash=.5+.5*Math.sin(2.16*u+.55*Math.cos(4.1*h)+Math.sin(z*1.67))
  const pale=Math.max(0,1-Math.abs(h-1.23+.055*Math.sin(3*u))/.205)*(.38+.62*wash)
  const oxide=Math.max(0,1-Math.abs(h-.66-.11*Math.sin(2*u))/.112)*wash
  const stain=.655+.353*wash+.25*pale
  return [stain+.18*oxide+.021,stain-.119*oxide+.104*pale+.07,stain-.22*oxide+.14*pale+.101*(1-wash)]
}

// Bleached sandstone pinches out into the ferruginous matrix. Its lenses
// cross individual fracture planes, including a newly exposed section.
function mineral(x,h,z) {
  const u=x+.46*z
  const top=h-2.67-.112*Math.sin(1.09*u)+.054*Math.sin(.63*u+2.18*h)
  const lower=h-.85-.058*Math.sin(1.67*u-1)-.116*Math.cos(.64*u)
  const broad=(v,r)=>Math.max(0,Math.min(1,(r-Math.abs(v))/.074))
  const pale=broad(top,.158+.128*Math.cos(u*.81))*.74+
    broad(lower,.102+.103*Math.sin(u*.87+.3))*.84+
    broad(h-1.92-.07*Math.sin(u*.61),.058+.048*Math.cos(u*.48))*.56
  const oxide=.5+.5*Math.sin(4.6*h+1.06*Math.sin(.91*u+h))
  return [1+.15*pale+.083*oxide,1+.58*pale-.076*oxide,1+.72*pale-.083*oxide]
}

// `pigment` holds linear RGB factors per vertex. Formations use it for beds,
// crack fillings and weathering that belong to one place on the body.
export function finish({positions:p,indices:i,rockPositions:q=p,pigment},rock='sandstone',tint=1) {
  if(!Number.isFinite(tint)||!Number.isFinite(Math.fround(tint)))throw RangeError('tint must be a finite Float32 value')
  const normals=new Float32Array(p.length), colors=new Float32Array(p.length)
  const {color}=lithologies[rock]
  for(let f=0;f<i.length;f+=3) {
    const a=3*i[f],b=3*i[f+1],c=3*i[f+2]
    const u=p[b]-p[a],v=p[b+1]-p[a+1],w=p[b+2]-p[a+2]
    const X=p[c]-p[a],Y=p[c+1]-p[a+1],Z=p[c+2]-p[a+2]
    const nx=v*Z-w*Y,ny=w*X-u*Z,nz=u*Y-v*X
    if(rock==='gohrisch') {
      // Angle weighting keeps a large simplified cheek from pulling the
      // normals of a much smaller adjoining cavity onto its own plane.
      const length=Math.sqrt(nx*nx+ny*ny+nz*nz)
      if(!length)continue
      const dot=u*X+v*Y+w*Z
      const A=Math.atan2(length,dot),B=Math.atan2(length,u*u+v*v+w*w-dot)
      for(const k of [a,b,c]) {
        const r=(k===a?A:k===b?B:Math.PI-A-B)/length
        normals[k]+=nx*r;normals[k+1]+=ny*r;normals[k+2]+=nz*r
      }
    }else for(const k of [a,b,c]) {
      normals[k]+=nx
      normals[k+1]+=ny
      normals[k+2]+=nz
    }
  }
  for(let j=0;j<p.length;j+=3) {
    const len=Math.hypot(normals[j],normals[j+1],normals[j+2])||1
    const h=rock==='gohrisch'?elbeBed(q[j],q[j+1],q[j+2]):sediment(q[j],q[j+1],q[j+2])
    const base=grain(rock,q[j],q[j+1],q[j+2],h)*tint
    const bands=rock==='sandstone'?mineral(q[j],h,q[j+2]):rock==='gohrisch'?elbeMineral(q[j],h,q[j+2]):null
    for(let k=0;k<3;k++){
      normals[j+k]/=len
      colors[j+k]=color[k]*base*(bands?bands[k]:1)*(pigment?pigment[j+k]:1)
    }
  }
  return {positions:p,indices:i,normals,colors,material:rock,...(p!==q?{rockPositions:q}:{})}
}
