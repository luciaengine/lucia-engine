import {stream} from './geology.js'
import {clamp,mix,createRockNoise} from './landscaping-field.js'
import {TIERS} from './formations/shell.js'

// Linear RGB in diffuse light.
const palette={
  turf:[.083,.058,.024],topsoil:[.104,.052,.026],clay:[.34,.138,.059],
  sand:[.54,.355,.175],gravel:[.256,.19,.132],loess:[.49,.301,.124],
  chalk:[.79,.742,.613],weatheredRock:[.313,.205,.135],bedrock:[.171,.157,.14],
  ash:[.051,.045,.041],cultural:[.161,.089,.056]
}
const cover=[{type:'turf',thickness:.085},{type:'topsoil',thickness:.28,boundary:'gradual'}]
const presets={
  loessOverGravel:[...cover,{type:'loess',thickness:1.04,waviness:.12},{type:'gravel',thickness:.61}],
  clayOverChalk:[...cover,{type:'clay',thickness:.89,waviness:.14},{type:'chalk',thickness:.75}],
  riverTerrace:[...cover,{type:'clay',thickness:.32,boundary:'gradual'},
    {type:'sand',thickness:.54,dip:.03,lenses:[{type:'gravel',at:1.6,width:1.9,thickness:.18}]},
    {type:'gravel',thickness:.78}],
  forestBrownEarth:[{type:'topsoil',thickness:.19,boundary:'gradual'},
    {type:'clay',thickness:.45,boundary:'gradual',color:[.235,.112,.04]},
    {type:'weatheredRock',thickness:.82,waviness:.18},{type:'bedrock',thickness:.55}]
}
const positive=x=>Number.isFinite(x)&&x>0
function horizons(layers,step) {
  if(!Array.isArray(layers)||!layers.length)throw RangeError('Expected soil layers')
  return layers.map(({type,thickness,waviness=.065,dip=0,boundary='sharp',lenses=[],color=palette[type]})=>{
    if(!Object.hasOwn(palette,type)||!positive(thickness)||!Number.isFinite(waviness)||waviness<0||
       !Number.isFinite(dip)||!['sharp','gradual'].includes(boundary)||!Array.isArray(lenses)||
       !Array.isArray(color)||color.length!==3||!color.every(Number.isFinite))throw RangeError('Invalid soil layer')
    for(const lens of lenses)if(!Object.hasOwn(palette,lens.type)||!positive(lens.width)||
      !Number.isFinite(lens.at)||!positive(lens.thickness)||lens.thickness>thickness)throw RangeError('Invalid soil lens')
    return {type,thickness,waviness,dip,boundary,lenses,color,rows:Math.max(3,Math.ceil(thickness/step))}
  })
}

// Sample each segment separately to keep the control points. Blend directions
// near bends so that neighbouring offset columns do not cross at a corner.
function stations(path,closed,step,rows) {
  if(!Array.isArray(path)||path.length<(closed?3:2)||
    !path.every(p=>Array.isArray(p)&&p.length===2&&p.every(Number.isFinite)))throw RangeError('Expected XZ path')
  const points=path.slice()
  if(closed) {
    if(points[0][0]===points.at(-1)[0]&&points[0][1]===points.at(-1)[1])points.pop()
    const area=points.reduce((a,[x,z],i)=>{
      const [u,v]=points[(i+1)%points.length]
      return a+x*v-z*u
    },0)
    if(!area)throw RangeError('Empty pit')
    if(area<0) {
      points.reverse()
      points.unshift(points.pop())
    }
    points.push(points[0])
  }
  const columns=[]
  let length=0
  for(let i=1;i<points.length;i++) {
    const [x,z]=points[i-1],[u,v]=points[i],span=Math.hypot(u-x,v-z)
    const n=Math.ceil(span/step)
    if(span<1e-6||!Number.isFinite(span)||(columns.length+n+1)*rows>1200000)throw RangeError('Repeated point or oversized profile')
    for(let j=0;j<n;j++)columns.push({s:length+span*j/n,x:mix(x,u,j/n),z:mix(z,v,j/n)})
    length+=span
  }
  const [x,z]=points.at(-1)
  if(!closed)columns.push({x,z,s:length})
  const count=columns.length,reach=Math.min(Math.ceil(.24/step),Math.max(1,Math.floor(count/5)))
  const at=i=>columns[closed?(i+count)%count:clamp(i,0,count-1)]
  columns.forEach((c,i)=>{
    const a=at(i-reach),b=at(i+reach),d=Math.hypot(b.x-a.x,b.z-a.z)
    if(!d)throw RangeError('Path doubles back')
    c.nx=(a.z-b.z)/d
    c.nz=(b.x-a.x)/d
  })
  // Reduce the runout where inward normals converge at tight turns.
  columns.forEach((c,i)=>{
    const a=at(i-reach),b=at(i+reach)
    c.runout=.38*clamp(1-Math.hypot(a.nx-b.nx,a.nz-b.nz)*.66,.15,1)
  })
  return {columns,length}
}

function buffers() {
  const p=[],colors=[],indices=[],seams=[]
  function vertex(x,y,z,color,light=1) {
    if(!(Math.max(Math.abs(x),Math.abs(y),Math.abs(z))<1e8))throw RangeError('Use local coordinates for soil profiles')
    colors.push(color[0]*light,color[1]*light,color[2]*light)
    return p.push(x,y,z)/3-1
  }
  function quad(a,b,c,d) {indices.push(a,b,c,a,c,d)}
  // Only test nearby clasts. Use the same neighbourhood for contact shade.
  const cells=new Map(),wall=[]
  function nearby(x,y,z,visit) {
    const u=Math.floor(x*10),v=Math.floor(y*10),w=Math.floor(z*10)
    for(let i=u-1;i<=u+1;i++)for(let j=v-1;j<=v+1;j++)for(let k=w-1;k<=w+1;k++) {
      const cell=cells.get((i*73856093)^(j*19349663)^(k*83492791))
      if(cell)for(const o of cell) {
        const d=(o.x-x)**2+(o.y-y)**2+(o.z-z)**2
        if(visit(d,o.r))return true
      }
    }
    return false
  }
  function seat([x,y,z],r) {
    if(nearby(x,y,z,(d,a)=>d<(a+r)**2))return false
    const key=(Math.floor(x*10)*73856093)^(Math.floor(y*10)*19349663)^(Math.floor(z*10)*83492791)
    if(!cells.has(key))cells.set(key,[])
    cells.get(key).push({x,y,z,r})
    return true
  }
  function finish() {
    for(const index of wall) {
      const i=3*index
      let light=1
      nearby(p[i],p[i+1],p[i+2],(d,r)=>{
        light=Math.min(light,1-.75*clamp(1-d/(r*r*2.15),0,1))
      })
      for(let j=0;j<3;j++)colors[i+j]*=light
    }
    const normals=new Float32Array(p.length)
    for(let i=0;i<indices.length;i+=3) {
      const a=3*indices[i],b=3*indices[i+1],c=3*indices[i+2]
      const x=p[b]-p[a],y=p[b+1]-p[a+1],z=p[b+2]-p[a+2]
      const u=p[c]-p[a],v=p[c+1]-p[a+1],w=p[c+2]-p[a+2]
      for(const j of [a,b,c]) {
        normals[j]+=y*w-z*v
        normals[j+1]+=z*u-x*w
        normals[j+2]+=x*v-y*u
      }
    }
    for(const [a,b] of seams)for(let k=0;k<3;k++) {
      normals[3*a+k]+=normals[3*b+k]
      normals[3*b+k]=normals[3*a+k]
    }
    const min=[Infinity,Infinity,Infinity],max=min.map(x=>-x)
    const positions=new Float32Array(p)
    for(let i=0;i<p.length;i+=3) {
      const d=Math.hypot(normals[i],normals[i+1],normals[i+2])
      if(!positive(d))throw RangeError('Degenerate soil geometry')
      for(let j=0;j<3;j++) {
        normals[i+j]/=d
        min[j]=Math.min(min[j],positions[i+j])
        max[j]=Math.max(max[j],positions[i+j])
      }
    }
    return {positions,normals,colors:new Float32Array(colors),indices:new Uint32Array(indices),
      triangles:indices.length/3,bounds:{min,max}}
  }
  return {vertex,quad,indices,seams,wall,seat,finish}
}

const blend=(a,b,t)=>a.map((v,i)=>mix(v,b[i],t))
const fade=x=>clamp(1-x*x,0,1)
function sediment(layer,above,below,t,h,s,grain,mass,distance) {
  let color=layer.color
  if(above?.boundary==='gradual')color=blend(color,above.color,.5*fade(t*h/.095))
  if(below&&layer.boundary==='gradual')color=blend(color,below.color,.5*fade((1-t)*h/.095))
  if(t>0&&t<1)for(const lens of layer.lenses) {
    const r=distance(s,lens.at)*2/lens.width
    const v=((t-.5)*h+.023*grain+.084*mass)*2/lens.thickness
    if(r*r+v*v<1)return {color:palette[lens.type],type:lens.type}
  }
  return {color,type:layer.type}
}

export function soilProfile({id='soil',seed=42,lod='near',path,closed=false,top=0,
  preset='loessOverGravel',layers=presets[preset],toolMarks=false,slumps=true,profile='full'}={}) {
  if(!['game','full'].includes(profile)||!TIERS.includes(lod)||!Number.isFinite(seed)||!Object.hasOwn(presets,preset))throw RangeError('Invalid soil options')
  // Preserve the detailed soil survey as the API default. Runtime cuts
  // spend most vertices on the layer contacts and resolve fewer loose grains.
  const game=profile==='game'
  const step=(game?{near:.024,mid:.047,far:.091}:{near:.012,mid:.025,far:.055})[lod]
  const beds=horizons(layers,step)
  const {columns,length}=stations(path,closed,step,beds.reduce((n,b)=>n+b.rows+1,0))
  const {fbm3,worley2}=createRockNoise(seed)
  const random=stream(seed,id,'slump'),mesh=buffers()
  mesh.coverage=game?{near:.45,mid:.22,far:.06}[lod]:1
  const distance=(s,a)=>closed?Math.abs(s-a-Math.round((s-a)/length)*length):Math.abs(s-a)
  const scarCount=slumps?Math.ceil(length/4):0
  const scars=Array.from({length:scarCount},(_,i)=>({
    s:(i+.25+.5*random())*length/scarCount,width:.22+.23*random()
  }))
  const boundaries=beds.map(({type})=>({type,top:[],bottom:[]}))
  const roof=beds[0].type==='turf'
  for(const c of columns) {
    const {x,z,s}=c
    c.y=typeof top==='function'?top(s,x,z):top
    if(!Number.isFinite(c.y))throw RangeError('Expected finite top')
    c.levels=[c.y]
    let depth=0
    beds.forEach(({thickness,dip,waviness},i)=>{
      depth+=thickness
      const wave=fbm3(x*1.35,7.3*i,z*1.35,5)
      const drop=dip*(closed?x-columns[0].x:s-length/2)
      c.levels.push(Math.min(c.levels[i]-thickness*.35,c.y-depth+wave*waviness-drop))
    })
    c.foot=c.levels.at(-1)
    c.scar=0
    c.fan=0
    const slot=Math.floor(s*scarCount/length)
    for(let i=slot-1;i<=slot+1&&scarCount;i++) {
      const scar=scars[closed?(i+scarCount)%scarCount:i]
      if(!scar)continue
      const r=distance(s,scar.s)/scar.width
      c.scar=Math.max(c.scar,fade(r))
      c.fan=Math.max(c.fan,fade(r*.72))
    }
    c.sockets=[]
  }
  const details=stream(seed,id,'details')
  for(const c of columns)for(let k=0;k<beds.length;k++) {
    const h=c.levels[k]-c.levels[k+1]
    if(details()<step*h*(beds[k].type==='gravel'?6:.55)&&h>.12)
      c.sockets.push({s:c.s,y:c.levels[k]-h*(.2+.6*details()),r:.03+.035*details()})
  }
  // Distribute each cavity only to stations inside its small footprint.
  for(const [i,c] of columns.entries())for(const o of c.sockets) {
    if(o.s!==c.s)continue
    for(const dir of [-1,1])for(let n=1;n<columns.length;n++) {
      const j=i+n*dir
      const next=columns[closed?(j+columns.length)%columns.length:j]
      if(!next||distance(next.s,o.s)>=o.r)break
      if(!next.sockets.includes(o))next.sockets.push(o)
    }
  }

  for(let k=0;k<beds.length;k++) {
    const layer=beds[k],{rows}=layer
    const first=mesh.indices.length
    for(const c of columns) {
      const {x,z,s,nx,nz,levels}=c,h=levels[k]-levels[k+1]
      const column=[]
      for(let j=0;j<=rows;j++) {
        const t=j/rows,y=mix(levels[k],levels[k+1],t),depth=c.y-y,up=y-c.foot
        const grain=fbm3(33*x,33*y,33*z,2),mass=fbm3(x*3,y*2,z*3,4)
        const {color,type}=sediment(layer,beds[k-1],beds[k+1],t,h,s,grain,mass,distance)
        let out=.055*mass+grain*(type==='topsoil'?.022:.009)
        let light=1+.45*mass+.41*grain+.16*fbm3(x*11,y*11,z*11,3)
        if(roof) {
          out+=.063*clamp(1-(depth-(c.y-levels[1])*.55)/.085,0,1)
          light*=1-.43*fade((y-levels[1]+.045)/.09)
        }
        if(type==='clay'||type==='bedrock'||type==='weatheredRock') {
          const clay=type==='clay',scale=clay?5:2.7
          const warp=fbm3(x*6,y*6,z*6,4)
          const {f1,f2,id}=worley2(s*scale+.39*warp+.081*grain,y*scale*(clay?.68:1.75)+.43*mass+.12*grain)
          const edge=clamp(Math.min(t,1-t)*h/.065,0,1)
          const strength=edge*clamp(.65+1.6*mass+.41*warp,0,1)
          const crack=fade((f2-f1)/.082)*strength
          out+=(id-.5)*.014*strength-.017*crack
          light*=1-.93*crack
        }
        if(toolMarks) {
          const stroke=(s+y*.08+.014*mass)/.102
          const cut=fade((stroke-Math.floor(stroke)-.5)*9)*clamp(.65+mass,0,1)
          out-=.008*cut
          light*=1-.23*cut
        }
        for(const o of c.sockets) {
          const hole=fade(Math.hypot(distance(s,o.s),1.25*(y-o.y))/o.r)
          out-=hole*o.r*.83
          light*=1-.86*hole
        }
        const fan=c.fan*clamp(1-up/Math.min(.22,(c.y-c.foot)*.4),0,1)
        out+=Math.min(c.runout,(c.y-c.foot)*.7)*fan-.125*c.scar*fade((up-.47)/.41)
        light*=1-.22*c.scar*fade((up-.6)/.28)
        const point=j===0&&k?c.bottom:[x+nx*out,y,z+nz*out]
        const index=mesh.vertex(...point,color,light)
        if(!j&&k&&beds[k-1].boundary==='gradual')mesh.seams.push([c.column.at(-1),index])
        mesh.wall.push(index)
        column.push(index)
        if(j===0)boundaries[k].top.push(point)
        if(j===rows) {
          c.bottom=point
          boundaries[k].bottom.push(point)
        }
        decorate(mesh,details,c,point,type,color,step,j,k,fan)
      }
      c.column=column
    }
    for(let i=closed?0:1;i<columns.length;i++) {
      const a=columns.at(i-1).column,b=columns[i].column
      if(!k&&roof)mesh.quad(columns.at(i-1).rim,a[0],b[0],columns[i].rim)
      for(let j=0;j<rows;j++)mesh.quad(a[j],a[j+1],b[j+1],b[j])
    }
    boundaries[k].start=first
    boundaries[k].count=mesh.indices.length-first
  }
  return {id,seed,lod,length,closed,stations:columns.map(c=>c.s),boundaries,...mesh.finish()}
}

// An irregular equator seated in the cut with a narrower crown.
function clast({vertex,quad,indices,coverage},rand,[x,y,z],{nx,nz},r,color) {
  const n=7,angle=rand()*6.28,tilt=rand()-.5,aspect=.43+.53*rand()
  const front=vertex(x+nx*r*.85,y,z+nz*r*.85,color,1.08)
  const back=vertex(x-nx*r*.72,y,z-nz*r*.72,color,.45)
  if(coverage<1){
    const sides=coverage<.1?4:5
    for(let i=0;i<sides;i++){
      const a=angle+i*2*Math.PI/sides,w=r*(.84+.32*rand()),u=Math.cos(a)*w,v=Math.sin(a)*w*aspect+tilt*u
      const ring=vertex(x+nz*u,y+v,z-nx*u,color,.65+.27*rand()),next=back+1+(i+1)%sides
      indices.push(front,ring,next,back,next,ring)
    }
    return
  }
  for(let i=0;i<n;i++) {
    const a=angle+i*2*Math.PI/n,w=r*(.78+.38*rand()),u=Math.cos(a)*w,v=Math.sin(a)*w*aspect+tilt*u
    for(const d of [-.18,.52]) {
      const t=d<0?1:.73,b=(d+.21*rand())*r
      vertex(x+nz*u*t+nx*b,y+v*t,z-nx*u*t+nz*b,color,d<0?.46:.81+.35*rand())
    }
  }
  for(let i=0;i<n;i++) {
    const a=back+1+2*i,b=back+1+2*((i+1)%n)
    quad(a,b,b+1,a+1)
    indices.push(front,a+1,b+1,back,b,a)
  }
}

function root(mesh,rand,[x,y,z],c,length,r,branch=false) {
  const {vertex,quad}=mesh,{nx,nz}=c
  const color=[.34,.192,.078],drift=(rand()-.5)*(branch?1.8:1)
  let previous
  const steps=mesh.coverage<1?4:9
  for(let j=0;j<=steps;j++) {
    const t=j/steps
    let first
    for(let i=0;i<4;i++) {
      const a=i*Math.PI/2,w=r*(1-.94*t)
      const index=vertex(x+Math.cos(a)*w,y-length*t,z+Math.sin(a)*w,color,.55+t*.5)
      if(!i)first=index
    }
    if(j)for(let i=0;i<4;i++)quad(previous+i,previous+(i+1)%4,first+(i+1)%4,first+i)
    if(!branch&&j>1&&j<Math.min(steps,7)&&rand()<.43)
      root(mesh,rand,[x,y,z],c,length*(.13+.28*rand()),r*.32,true)
    previous=first
    const u=(drift+rand()-.5)*length*.095
    x+=nz*u+nx*.002
    z-=nx*u-nz*.002
  }
}

function decorate(mesh,rand,c,point,type,color,step,j,k,fan) {
  if(!j&&!k&&type==='turf') {
    if(rand()<step*43*mesh.coverage)root(mesh,rand,point,c,.11+.24*rand(),.001+.003*rand())
    const [x,y,z]=point
    c.rim=mesh.vertex(x-.145*c.nx,y,z-.145*c.nz,[.079,.115,.023])
    for(let i=0;i<5;i++) {
      const u=(rand()-.5)*step,h=.018+.059*rand(),w=.002
      const grass=[.067+.13*rand(),.112+.09*rand(),.018]
      const a=mesh.vertex(x+c.nz*(u-w),y-.003,z-c.nx*(u-w),grass,.55)
      mesh.vertex(x+c.nz*(u+w),y-.003,z-c.nx*(u+w),grass,.55)
      mesh.vertex(x+c.nz*(u+h*(rand()-.5)),y+h,z-c.nx*u,grass,1.35)
      mesh.indices.push(a,a+1,a+2)
    }
  }
  const crumb=type==='topsoil'||type==='turf'
  const density=fan>0?510:type==='gravel'?330:crumb?420:type==='chalk'||type==='weatheredRock'?53:14
  if(j&&point[1]>c.foot+.009&&rand()<density*step*step*mesh.coverage) {
    const r=Math.min((point[1]-c.foot)*.78,(.006+rand()**2*.039)*(crumb?.39:1))
    const base=crumb||type==='chalk'?color:blend(color,[.28,.25,.22],rand())
    const tint=.42+1.12*rand()
    if(mesh.seat(point,r))clast(mesh,rand,point,c,r,base.map(v=>v*tint))
  }
}
