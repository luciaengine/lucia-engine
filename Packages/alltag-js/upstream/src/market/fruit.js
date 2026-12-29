import { BufferGeometry, Float32BufferAttribute } from 'three'
import { sample } from '../math.js'

const tau=Math.PI*2
const appleProfile=[[0,.08],[.06,.31],[.17,.64],[.34,.88],[.50,.98],[.62,1],[.75,.95],[.85,.79],[.93,.48],[.98,.20],[1,.09]]
const pearProfile=[[0,.08],[.08,.38],[.20,.69],[.37,.91],[.53,1],[.66,.94],[.76,.79],[.85,.61],[.92,.47],[.98,.32],[1,.21]]
const appleColors=[0xb83c31,0xc75438,0xc28b39,0x87964e,0x9b3733,0xd3a341]
const pearColors=[0x92a448,0xb4a14e,0xc4a85f,0x8e8246,0xc58b45]

function smoothProfile(keys,t) {
  let i=0
  while (i<keys.length-2&&t>keys[i+1][0]) i++
  const [x0,y0]=keys[i],[x1,y1]=keys[i+1]
  const t0=keys[Math.max(0,i-1)][1],t3=keys[Math.min(keys.length-1,i+2)][1]
  const u=(t-x0)/(x1-x0)
  const m0=(y1-t0)*.5,m1=(t3-y0)*.5
  const u2=u*u,u3=u2*u
  return Math.max(.035,(2*u3-3*u2+1)*y0+(u3-2*u2+u)*m0+(-2*u3+3*u2)*y1+(u3-u2)*m1)
}

function bodyGeometry(b,radius,height,pear,seed,id) {
  const around=b.detail(24,16,10),rows=b.detail(14,10,7),stride=around+1
  const keys=pear?pearProfile:appleProfile,phase=sample(seed,id,'lobes')*tau
  const positions=[],uvs=[],indices=[]
  for (let j=0;j<=rows;j++) {
    const t=j/rows,base=smoothProfile(keys,t)
    const endWeight=Math.pow(Math.max(0,Math.sin(Math.PI*t)),.55)
    const top=Math.exp(-(((t-.94)/.10)**2)),bottom=Math.exp(-(((t-.08)/.12)**2))
    for (let i=0;i<=around;i++) {
      const a=tau*i/around
      const lobes=(Math.cos(5*a+phase)+.28*Math.cos(10*a-phase*.7))*.05*(top+bottom)*endWeight
      const wobble=(Math.sin(3*a+phase*1.7)+.42*Math.cos(7*a-phase))*.009*endWeight
      const rr=(j===0||j===rows)?0:radius*(base+lobes+wobble)
      const shoulder=Math.sin(a*5+phase)*radius*.032*top
      const y=j===0?-height*.5:j===rows?height*.5:height*(t-.5)+shoulder
      positions.push(rr*Math.cos(a),y,rr*Math.sin(a))
      uvs.push(a/tau*(radius*tau/.64),t*height/.64)
    }
  }
  for (let j=0;j<rows;j++) for (let i=0;i<around;i++) {
    const a=j*stride+i,b=(j+1)*stride+i,c=a+1,d=b+1
    indices.push(a,b,c,c,b,d)
  }
  const geometry=new BufferGeometry()
  geometry.setAttribute('position',new Float32BufferAttribute(positions,3))
  geometry.setAttribute('uv',new Float32BufferAttribute(uvs,2))
  geometry.setIndex(indices)
  geometry.computeVertexNormals()
  const normal=geometry.attributes.normal
  for (let i=0;i<stride;i++) {
    normal.setXYZ(i,0,-1,0)
    normal.setXYZ(rows*stride+i,0,1,0)
  }
  return geometry
}

// Small, deterministically varied orchard fruit with a shallow crown dimple,
// a set stem and one leaf. Geometry density follows the caller's LOD.
export function fruit(builder,id,center,radius,seed,pear=false) {
  if (!builder?.add||!Array.isArray(center)||center.length!==3||!center.every(Number.isFinite)||
      !(Number.isFinite(radius)&&radius>0)) throw new TypeError('Invalid fruit arguments')
  const height=radius*(pear?2.16:1.88),top=center[1]+height*.5
  const palette=pear?pearColors:appleColors
  const color=palette[Math.floor(sample(seed,id,'skin')*palette.length)]
  const blush=sample(seed,id,'blush')*tau,mottleA=sample(seed,id,'mottleA')*tau,mottleB=sample(seed,id,'mottleB')*tau
  const shade=(x,y,z,ny)=>{
    const lx=x-center[0],ly=y-center[1],lz=z-center[2]
    const u=ly/height+.5,angle=Math.atan2(lz,lx)
    const sun=Math.max(0,Math.cos(angle-blush))
    const blushPatch=Math.pow(sun,2.4)*Math.exp(-(((u-.58)/.28)**2))
    const mottling=.025*Math.sin(lx*119+mottleA)*Math.sin(lz*137+mottleB)
    const crown=pear?.025*Math.max(0,u-.69):.018*Math.max(0,u-.72)
    return .87+.12*blushPatch+mottling+crown+Math.max(0,ny)*.025
  }
  builder.add(id+'.body','clay',bodyGeometry(builder,radius,height,pear,seed,id),{
    at:center,color,wear:.09,dirt:(x,y)=>Math.max(0,(center[1]-y)/height)*.10,shade
  })
  const stemBase=top-radius*.10,stemTop=top+radius*(pear?.28:.22),tilt=(sample(seed,id,'stem')-.5)*.24
  builder.ball(id+'.calyx','wood',[center[0],stemBase+.001,center[2]],[radius*.17,radius*.045,radius*.17],
    {color:0x76513a,n:builder.detail(12,9,6),wear:.12})
  builder.rod(id+'.stem','wood',[center[0],stemBase,center[2]],
    [center[0]+tilt*radius,stemTop,center[2]-tilt*radius*.55],radius*.035,
    {color:0x695036,end:radius*.027,n:builder.detail(8,6,4),wear:.25})
  if (!builder.far) {
    const leafAngle=sample(seed,id,'leaf')*tau
    const length=radius*.58,width=radius*.19
    const leaf=[ [0,0],[length*.22,width*.42],[length*.57,width*.5],[length,width*.15],
      [length*.82,-width*.22],[length*.48,-width*.44],[length*.17,-width*.27] ]
    builder.plate(id+'.leaf','clay',leaf,radius*.025,{at:[center[0]+tilt*radius,stemTop-radius*.05,center[2]],
      rot:[Math.PI/2,0,leafAngle],color:0x658047,bevel:0,wear:.12})
    builder.rod(id+'.leaf.vein','wood',[center[0]+tilt*radius,stemTop-radius*.05,center[2]],
      [center[0]+tilt*radius+Math.cos(leafAngle)*length*.82,stemTop-radius*.05,
        center[2]-Math.sin(leafAngle)*length*.82],radius*.012,
      {color:0x536b39,end:radius*.008,n:5,wear:.1})
  }
}
