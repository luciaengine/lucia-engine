import { Color, Vector3 } from 'three'
import { assembler, hash, random, swatch } from './solid.js'
import { unit } from './dressed-unit.js'

const xyz=({x,y,z})=>({x,y,z})
const mix=(a,b,t)=>a+(b-a)*t

function layout(points,o,soil){
  const [a,b]=points,length=Math.hypot(b.x-a.x,b.z-a.z)
  if(points.length!==2||length<1.2-1e-7||length>16+1e-7)throw new RangeError('Set two points along the back edge, 1.2–16 m apart.')
  const shape=o.shape??'bed',finish=o.finish??'rubble',end=o.returnEnd??'end'
  if(!['run','corner','bed','backed'].includes(shape)||!['rubble','brick'].includes(finish)||!['start','end'].includes(end))
    throw new RangeError('Choose a run, corner, bed or backed bed in brick or rubble, with a start or end return.')
  if(o.cells!==undefined&&!['bed','backed'].includes(shape))
    throw new RangeError('Choose cells only for a bed or backed bed.')
  for(const key of ['soil','coping'])if(o[key]!==undefined&&typeof o[key]!=='boolean')throw new TypeError('Expected boolean '+key+'.')
  const read=(key,d,l,h)=>{
    const v=o[key]===undefined?d:o[key]
    if(!Number.isFinite(v)||v<l||v>h)throw new RangeError('Choose '+key+' between '+l+' and '+h+'.')
    return v
  }
  const width=read('width',.28,.16,.52), height=read('height',shape==='backed'?1.5:.62,.17,2.7)
  const closed=shape==='bed'||shape==='backed', backed=shape==='backed'
  const cells=read('cells',1,1,6)
  if(!Number.isInteger(cells))throw new RangeError('Choose an integer cell count from 1 to 6.')
  const depth=shape==='run'?width:read('depth',1.45,.8,5.8)
  const clearLength=length-2*width-(cells-1)*width
  if((closed&&(length-2*width<.25||depth-2*width<.25||clearLength<.25*cells))||shape==='corner'&&depth-width<.24)
    throw new RangeError('Leave at least 0.25 m between the wall faces.')
  const level=backed?read('bedHeight',Math.min(.33,height),.16,height):height
  const brick=finish==='brick'
  const courseHeight=read('courseHeight',brick?.092:.17,.075,.36)
  const blockLength=read('blockLength',brick?.285:.44,.2,.9)
  const axis=new Vector3(b.x-a.x,0,b.z-a.z).normalize(),side=new Vector3(-axis.z,0,axis.x)
  const at=(x,z,y=0)=>new Vector3(a.x,y,a.z).addScaledVector(axis,x).addScaledVector(side,z)
  const rect=(x0,x1,z0,z1,y=0)=>[[x0,z0],[x1,z0],[x1,z1],[x0,z1]].map(([x,z])=>at(x,z,y))
  let high=-Infinity,low=Infinity
  const contacts=[]
  const nx=Math.ceil(length/.18),nz=Math.ceil(depth/.18)
  for(let i=0;i<=nx;i++)for(let j=0;j<=nz;j++){
    const x=length*i/nx,z=depth*j/nz
    if(z>width){
      if(shape==='corner'&&(end==='start'?x>width:x<length-width))continue
      if(closed&&o.soil===false&&z<depth-width&&x>width&&x<length-width)continue
    }
    const p=at(x,z), y=soil(p.x,p.z)
    high=Math.max(high,y);low=Math.min(low,y)
    if(i===0||i===nx||j===0||j===nz)contacts.push(xyz(p.setY(y)))
  }
  if(high-low>4)throw new RangeError('Step the bed down over a smaller elevation range.')
  const soilEnabled=closed&&o.soil!==false,soilMargin=Math.min(.082,level*.39)
  const cellWidth=closed?clearLength/cells:0
  const chambers=[]
  if(closed)for(let index=0;index<cells;index++){
    const x0=width+index*(cellWidth+width),x1=x0+cellWidth
    let cellLow=low,cellHigh=high
    if(cells>1){
      cellLow=Infinity;cellHigh=-Infinity
      const sx=Math.max(1,Math.ceil((x1-x0)/.24)),sz=Math.max(1,Math.ceil((depth-2*width)/.24))
      for(let i=0;i<=sx;i++)for(let j=0;j<=sz;j++){
        const p=at(mix(x0,x1,i/sx),mix(width,depth-width,j/sz)),y=soil(p.x,p.z)
        if(!Number.isFinite(y))throw new TypeError('heightAt(x, z) must return a finite local height.')
        cellLow=Math.min(cellLow,y);cellHigh=Math.max(cellHigh,y)
      }
    }
    const soilY=soilEnabled?cellHigh+level-soilMargin:null
    const outline=rect(x0+.025,x1-.025,width+.025,depth-width-.025,soilY??high+level).map(xyz)
    const floor=soilEnabled?outline.map(p=>({x:p.x,y:cells===1?low-.051:soil(p.x,p.z)-.04,z:p.z})):null
    chambers.push({index,x0,x1,outline,soilY,floor,low:cellLow,high:cellHigh})
  }
  return {length,width,depth,closed,backed,level,height,shape,end,brick,finish,courseHeight,blockLength,cells,cellWidth,chambers,
    axis,side,at,rect,contacts,base:low-.06,high,soil:soilEnabled,soilMargin,
    coping:o.coping??true,render:read('render',0,0,1)}
}

// Break the coat along a continuous, seeded contour. Cut edges have real
// thickness. No two patches occupy the same plane within a triangle.
function lime(site,f,from,to,lo,hi){
  if(to-from<.15||hi-lo<.15)return
  const randomAt=(i,j)=>hash(site.plan.seed+i*1789+j*23981)/4294967296
  const noise=(x,y)=>{
    const i=Math.floor(x),j=Math.floor(y)
    return mix(mix(randomAt(i,j),randomAt(i+1,j),x-i),mix(randomAt(i,j+1),randomAt(i+1,j+1),x-i),y-j)
  }
  const step=site.plan.detail==='low'?.115:.051
  const n=Math.ceil((to-from)/step),m=Math.ceil((hi-lo)/step)
  const grid=(i,j)=>{
    const x=mix(from,to,i/n),y=mix(lo,hi,j/m),v=y-lo
    const wear=noise(x*1.7,v*1.9)*.54+noise(x*5,v*5)*.24+noise(x*17,v*17)*.22
    const edge=Math.min(1,Math.min(x-from,to-x,v,hi-y)*6)
    return {x,y,d:edge*(1-wear)-(.78-.76*f.render)}
  }
  let patch
  const surface=p=>f.at(p.x,f.width+.014,p.y)
  const inner=p=>f.at(p.x,f.width-.03,p.y)
  const color=swatch([0xe5d6b7,0xd3c6b0,0xe5d7c1],site.plan.seed)
  function triangle(tri){
    const points=[]
    for(let i=0;i<3;i++){
      const a=tri[i],b=tri[(i+1)%3]
      if(a.d>=0)points.push(a)
      if((a.d<0)!==(b.d<0)){
        const t=a.d/(a.d-b.d)
        points.push({x:mix(a.x,b.x,t),y:mix(a.y,b.y,t),d:0})
      }
    }
    if(!points.length)return
    patch??=site.member('lime-patch',{finish:'lime'},color)
    const front=points.map(surface),back=points.map(inner)
    for(let i=2;i<points.length;i++){
      patch.tri(front[0],front[i-1],front[i],.94+points[0].d*.14)
      patch.tri(back[0],back[i],back[i-1],.78)
    }
    for(let i=0;i<points.length;i++){
      const j=(i+1)%points.length
      if(points[i].d===0&&points[j].d===0)patch.quad(front[j],front[i],back[i],back[j],.83)
    }
  }
  let prev=Array.from({length:n+1},(_,i)=>grid(i,0))
  for(let j=1;j<=m;j++){
    const next=Array.from({length:n+1},(_,i)=>grid(i,j))
    for(let i=0;i<n;i++){
      triangle([prev[i],prev[i+1],next[i+1]])
      triangle([prev[i],next[i+1],next[i]])
    }
    prev=next
  }
}

function infill(site,f,top){
  const {width:w,depth:d,length:L,base,rect}=f
  const upper=rect(w-.016,L-w+.016,w-.016,d-w+.016,top)
  const lower=upper.map(p=>p.clone().setY(base+.009))
  const b=site.member('soil',{topY:top,bottomY:base+.009},new Color(0x5c4332),'soil')
  b.quad(...upper.slice().reverse())
  b.quad(...lower)
  for(let i=0;i<4;i++){
    const j=(i+1)%4
    b.quad(upper[i],upper[j],lower[j],lower[i])
  }
  const planting={id:b.part.id,role:'planting',points:rect(w+.025,L-w-.025,w+.025,d-w-.025,top).map(xyz)}
  site.plan.planting=planting
  site.plan.surfaces.push(planting)
}

function infillCells(site,f){
  const cells=[]
  for(const chamber of f.chambers){
    if(!f.soil){
      cells.push({index:chamber.index,outline:chamber.outline,soilY:null,floor:null})
      continue
    }
    const top=chamber.outline.map(p=>new Vector3(p.x,p.y,p.z))
    const bottom=chamber.floor.map(p=>new Vector3(p.x,p.y,p.z))
    const batch=site.member('soil',{cell:chamber.index,topY:chamber.soilY,bottomY:chamber.floor.map(p=>p.y),measuredFloor:true},
      new Color(0x5c4332),'soil')
    batch.quad(...top.slice().reverse())
    batch.quad(...bottom)
    for(let i=0;i<4;i++){
      const j=(i+1)%4
      batch.quad(top[i],top[j],bottom[j],bottom[i])
    }
    const planting={id:batch.part.id,role:'planting',cell:chamber.index,points:chamber.outline}
    site.plan.surfaces.push(planting)
    if(chamber.index===0)site.plan.planting=planting
    cells.push({index:chamber.index,outline:chamber.outline,soilY:chamber.soilY,floor:chamber.floor})
  }
  return cells
}

// The through course switches axes at each rectangular quoin. On a
// backed bed only the rear leaf continues above the return walls.
export function buildBondedWall(kind,points,o={},heightAt=()=>0){
  const f=layout(points,o,heightAt)
  const {length:L,width:w,depth:d,high,closed,at,rect}=f
  const tall=high+f.height,top=high+f.level
  const seed=o.seed??13, detail=o.detail??'full'
  const plan={kind,anchors:points,closed:false,axisLength:L,width:d,seed,detail,parts:[],surfaces:[],connectors:[],
    footings:f.contacts.map(position=>({position,embed:position.y-f.base})),
    bond:{shape:f.shape,finish:f.finish,width:w,depth:d,topY:tall,rimY:top,origin:xyz(at(0,0,high)),axis:xyz(f.axis),
      inside:closed?rect(w,L-w,w,d-w,top).map(xyz):[],cells:f.chambers.map(c=>({index:c.index,outline:c.outline,soilY:c.soilY,floor:c.floor})),courses:[]}}
  const builder=assembler(plan,at(0,0,high),true),site={plan,member:builder.member}
  let course=0
  function run(side,from,to,bottom,y,cap,through,station=0,divider=-1){
    const axis=side==='back'||side==='front'
    const a=side==='front'?d-w:side==='end'?L-w:side==='divider'?station:0
    const sideCode=side==='divider'?4:['back','front','start','end'].indexOf(side)
    const rng=random(hash(seed+course*2173+sideCode*983+Math.max(0,divider)*3187))
    const n=Math.max(1,Math.round((to-from)/(cap?.49:f.blockLength)))
    const cuts=[from]
    const stagger=course%2&&n>1&&!cap
    for(let k=1;k<n+(stagger?1:0);k++)
      cuts.push(mix(from,to,(k-(stagger?.5:0)+(f.brick?0:(rng()-.5)*.38))/n))
    cuts.push(to)
    for(let i=1;i<cuts.length;i++){
      const a0=cuts[i-1],a1=cuts[i]
      const foot=axis?rect(a0,a1,a,a+w):rect(a,a+w,a0,a1)
      const role=cap?'bond-cap':f.brick?'brick':'rubble-block'
      unit(site,role,foot,bottom,y,hash(seed+plan.parts.length*743),
        {course,side,through,fromStation:a0,toStation:a1,...(divider>=0?{divider}: {})},cap?'cap':f.brick?'brick':'stone')
    }
  }
  const corner=f.shape==='corner'
  const start=closed||corner&&f.end==='start',end=closed||corner&&f.end==='end'
  function stack(a,b,backOnly,capped){
    const cap=capped?Math.min(.101,(b-a)*.32):0
    const n=Math.max(1,Math.round((b-a-cap)/f.courseHeight))
    for(let i=0;i<n+Number(capped);i++,course++){
      const last=i===n, low=mix(a,b-cap,i/n),high=last?b:mix(a,b-cap,(i+1)/n)
      const through=backOnly||course%2===0
      plan.bond.courses.push({bottomY:low,topY:high,through:through?'length':'return',
        ...(f.cells>1&&!backOnly?{dividerThrough:through?'return':'depth'}:{})})
      const backFrom=through||!start?0:w,backTo=through||!end?L:L-w
      function wallRun(side,from,to){
        if(f.cells===1||through||backOnly){run(side,from,to,low,high,last,through);return}
        let cursor=from
        for(let divider=0;divider<f.chambers.length-1;divider++){
          const x=f.chambers[divider].x1
          if(x>cursor+1e-6)run(side,cursor,x,low,high,last,through)
          cursor=x+w
        }
        if(to>cursor+1e-6)run(side,cursor,to,low,high,last,through)
      }
      wallRun('back',backFrom,backTo)
      if(backOnly)continue
      if(closed)wallRun('front',through?0:w,through?L:L-w)
      if(start)run('start',through?w:0,through&&closed?d-w:d,low,high,last,!through)
      if(end)run('end',through?w:0,through&&closed?d-w:d,low,high,last,!through)
      if(f.cells>1)for(let divider=0;divider<f.chambers.length-1;divider++){
        const x=f.chambers[divider].x1
        run('divider',through?w:0,through?d-w:d,low,high,last,!through,x,divider)
      }
    }
  }
  const backed=f.backed&&tall-top>.075
  // A rear leaf too low to lay leaves the rim as the top of the wall.
  const crest=f.backed&&!backed?top:tall
  plan.bond.topY=crest
  stack(f.base,top,false,f.coping)
  if(backed)stack(top,tall,true,f.coping)
  if(f.soil){
    if(f.cells===1)infill(site,f,top-f.soilMargin)
    else infillCells(site,f)
  }
  if(f.render>0)lime(site,f,start?w+.015:.025,end?L-w-.015:L-.025,
    closed?top+.015:high+.015,(backed?tall:top)-(f.coping?.116:.02))
  for(const sign of [-1,1]){
    const turn=corner&&(sign<0?start:end)
    const x=sign<0?0:L
    const p=turn?at(x-sign*w/2,d,top):at(x,w/2,crest)
    plan.connectors.push({id:sign<0?'start':'end',position:xyz(p),width:w,
      direction:xyz(turn?f.side:f.axis.clone().multiplyScalar(sign))})
  }
  return builder.finish()
}
