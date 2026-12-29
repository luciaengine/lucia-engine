import { clamp, signs, stations, cedar, walnut, ash, iron, brass, moss, granite, xyz } from './frame.js'
import { preparePath } from '../stone/path.js'
import { workshop } from './frame.js'
import { barrelWater } from './barrel.js'

export function rainBarrel(f,o) {
  const d=f.L, r=d/2, h=clamp(o.height??.98,.52,1.55)
  const {base}=f.levels(d,d), y=base+.135
  const staves=o.style!=='steel', n=f.low?14:28
  const profile=t=>r*(staves?.881+.119*Math.sin(Math.PI*t):.98)
  const pt=(t,a,offset=0)=>[(profile(t)+offset)*Math.cos(a),y+t*h,(profile(t)+offset)*Math.sin(a)]
  for(const s of signs) {
    const z=s*d*.226
    for(const k of signs)f.post('block',k*r*.6,z,y-.04,.104,walnut,.035)
    f.box('runner',[0,y-.045,z],[d,.094,.132],walnut)
  }
  const rings=stations(0,1,staves&&!f.low?8:3),wall=.024
  for(let i=0;i<n;i++){
    const a=2*Math.PI*i/n, b=2*Math.PI*(i+1)/n,faces=[]
    for(let k=1;k<rings.length;k++){
      const lo=rings[k-1],hi=rings[k]
      faces.push([pt(lo,a),pt(hi,a),pt(hi,b),pt(lo,b)])
      faces.push([pt(lo,a,-wall),pt(lo,b,-wall),pt(hi,b,-wall),pt(hi,a,-wall)])
      faces.push([pt(lo,a),pt(lo,a,-wall),pt(hi,a,-wall),pt(hi,a)])
      faces.push([pt(lo,b),pt(hi,b),pt(hi,b,-wall),pt(lo,b,-wall)])
    }
    faces.push([pt(1,a),pt(1,a,-wall),pt(1,b,-wall),pt(1,b)])
    faces.push([pt(0,a),pt(0,b),pt(0,b,-wall),pt(0,a,-wall)])
    f.sheet(staves?'stave':'drum',faces,staves?cedar:moss,staves?'wood':'paint',false)
    if(!f.low&&staves)f.tube('groove',rings.map(t=>pt(t,a)),.0029,walnut,'wood',4)
  }
  // The floor seats in the staves and bears on the runners below them.
  const bottomRadius=profile(0)-.007
  f.tube('bottom',[[0,y-.003,0],[0,y+.024,0]],bottomRadius,walnut,'wood',n,bottomRadius,[1,0,0])
  for(const t of [.045,.26,.745,.956]){
    const band=[]
    for(let i=0;i<n;i++){
      const a=2*Math.PI*i/n,b=2*Math.PI*(i+1)/n,half=.018/h
      band.push([pt(t-half,a,.006),pt(t+half,a,.006),pt(t+half,b,.006),pt(t-half,b,.006)])
      for(const u of [t-half,t+half])band.push([pt(u,a,-.004),pt(u,b,-.004),pt(u,b,.006),pt(u,a,.006)])
    }
    f.sheet('hoop',band,iron,'metal')
  }
  // The downpipe centre and tap outlet can be joined directly to the host's plumbing.
  const inlet=[0,y+h+(o.pipe===false?.04:.53),-r-.14]
  let pipe
  if(o.pipe!==false) {
    const end=[0,y+h+.036,-r*.51]
    pipe=f.spout('downpipe',[inlet,[0,y+h+.26,-r-.14],[0,y+h+.154,-r-.051],[0,y+h+.154,-r*.66],[0,y+h+.11,end[2]],end],.046,0x787970,.074)
    f.tube('ferrule',[[0,inlet[1]-.061,inlet[2]],[0,inlet[1]-.01,inlet[2]]],.052,iron)
  } else inlet[2]=-r*.51
  const outlet=[0,y+.106,r+.143]
  const tap=f.spout('bibcock',[[0,y+.169,r*.74],[0,y+.169,r+.104],[0,y+.153,r+.143],outlet],.021,brass,.028)
  f.tube('stem',[[0,y+.169,r+.079],[0,y+.245,r+.079]],.013,brass)
  f.tube('handle',[[-.055,y+.242,r+.079],[.055,y+.242,r+.079]],.012,0x944333)
  f.connector('inlet',inlet,[0,1,0],.092)
  for(const [id,part] of [['outlet',tap],['discharge',pipe]]){
    if(part)f.plan.connectors.push({id,position:{...part.to},direction:{x:0,y:-1,z:0},
      width:part.endRadius*2,boreDiameter:part.boreDiameter})
  }
  f.deck('clearance',0,base,r+.47,.78,.9)
  barrelWater(f,{base:xyz(f.world([0,y,0])),axis:xyz(f.rotate([1,0,0])),height:h,
    fill:clamp(o.fill??.78,0,.94),sides:n,innerRadii:rings.map(t=>profile(t)-wall),waterCenter:null})
  f.plan.width=d+.42
}

export function compostBin(f,o) {
  const l=f.L,d=clamp(o.width??1.06,.62,2.4),h=clamp(o.height??.97,.46,1.62)
  const {base,bottom}=f.levels(l,d)
  const n=Math.round(clamp(o.bays??Math.round(l/1.05),1,Math.min(5,Math.floor(l/.55))))
  const poles=stations(-l/2+.065,l/2-.065,n), z=d/2-.062
  const pitch=.139, rows=Math.max(3,Math.round((h+base-bottom)/pitch)), step=(h+base-bottom)/rows
  const fill=clamp(o.fill??.57,0,.91)
  for(const x of poles) {
    for(const s of signs)f.post('stile',x,s*z,base+h+.059,.082,walnut)
    for(let j=0;j<rows;j++)f.beam('divider',[x,bottom+(j+.43)*step,-z],[x,bottom+(j+.43)*step,z],step*.78,.042,cedar)
  }
  let seed=o.seed??94
  const rand=()=>((seed=(Math.imul(seed,1664525)+1013904223)>>>0)/4294967296)
  for(let i=0;i<n;i++){
    const a=poles[i],b=poles[i+1],x=(a+b)/2
    const open=o.open!==false&&i===0
    for(let j=0;j<rows;j++) {
      const y=bottom+(j+.43)*step
      f.box('back-board',[x,y,-z-.029],[b-a-.005,step*.78,.04],cedar)
      if(!open || j<Math.ceil((base-bottom+h*fill)/step))f.box('lift-out-board',[x,y,z+.029],[b-a-.005,step*.78,.04],ash)
    }
    if(fill>.01) {
      const top=base+h*fill
      f.box('mulch',[x,(top+bottom)/2,0],[b-a-.067,top-bottom,d-.13],0x62402a,'soil')
      if(!f.low)for(let k=0;k<Math.floor(42*(b-a)*d);k++) {
        const xx=x+(rand()-.5)*(b-a-.2),zz=(rand()-.5)*(d-.29)
        f.beam('cutting',[xx-.057,top-.004,zz],[xx+.058,top+rand()*.064,zz+(rand()-.5)*.11],.026,.041,
          [0x563820,0x8c7039,0x6a6127,0x916343][k%4],'soil')
      }
    }
    f.deck('clearance',x,base,d/2+.48,b-a,.94)
    f.connector('bay-'+i,[x,base+h,z],[0,0,1],b-a-.08)
  }
  f.plan.width=d
}

export function clothesline(f,o) {
  const l=f.L,w=clamp(o.width??1.22,.42,2.25), h=clamp(o.height??1.83,1.35,2.55)
  const sag=clamp(o.sag??.13,.01,.46),n=Math.round(clamp(o.rows??4,1,8))
  const zSlots=n===1?[0]:stations(-w/2+.07,w/2-.07,n-1)
  const top=s=>f.ground(s*l/2,0)+h
  for(const sign of signs) {
    const x=sign*l/2,y=top(sign)
    const foot=f.foot(x,0,.16)
    // Let the post continue inside the concrete shoe so its buried end is not a visible coplanar cap.
    f.tube('standard',[[x,foot+.12,0],[x,y+.054,0]],.042,moss)
    f.tube('concrete-shoe',[[x,foot,0],[x,foot+.235,0]],.102,granite,'stone')
    f.tube('crossarm',[[x,y,-w/2],[x,y,w/2]],.031,moss)
    for(const k of signs)f.tube('brace',[[x+k*.015,y-.23,0],[x+k*.015,y,k*w*.36]],.013,moss)
    for(const [i,z] of zSlots.entries()){
      f.tube('eye',[[x,y,z],[x,y+.061,z]],.014,iron)
      f.connector((sign<0?'start-':'end-')+i,[x,y+.055,z],[sign,0,0],.012)
    }
  }
  f.plan.guides=[]
  const a=top(-1),b=top(1)
  for(const [i,z] of zSlots.entries()){
    const points=stations(0,1,f.low?5:18).map(t=>[l*(t-.5),a+(b-a)*t+.055-4*sag*t*(1-t),z])
    f.tube('line',points,.0056,0xe3dcc5,'rope',f.low?4:7)
    f.plan.guides.push({id:'line-'+i,points:points.map(p=>xyz(f.world(p))),radius:.0056})
  }
  f.deck('clearance',0,f.ground(0,0),0,l,w+.77)
  f.plan.width=w
}

// The buried fold holds a continuous band on curved and closed bed edges.
// Reuse the same member writer, working directly in the path's world frame.
export function bedEdge(kind,points,o,heightAt) {
  const f=workshop(kind,[{x:-1,z:0},{x:1,z:0}],o,heightAt)
  if(o.finish!==undefined&&!['zinc','black','corten'].includes(o.finish))throw new RangeError('Choose zinc, black or corten.')
  const path=preparePath(points,.13)
  const height=clamp(o.height??.125,.045,.36),step=clamp(o.spacing??.86,.34,1.65)
  const color=o.finish==='zinc'?0x777e81:o.finish==='black'?0x333735:0x965136
  const n=Math.max(1,Math.ceil(path.length/step)),stationsS=stations(0,path.length,n)
  function pt(s,d,v){
    const p=path.at(s,d)
    return [p.x,f.ground(p.x,p.z)+v,p.z]
  }
  for(const s of path.closed?stationsS.slice(1):stationsS) {
    const [x,y,z]=pt(s,-.022,height-.014)
    f.tube('peg',[[x,f.foot(x,z,.138),z],[x,y,z]],.018,color,'metal',f.low?4:8)
  }
  for(let i=1;i<stationsS.length;i++){
    const cuts=stations(stationsS[i-1],stationsS[i],Math.ceil((stationsS[i]-stationsS[i-1])/(f.low?.26:.095)))
    const band=[]
    for(let j=1;j<cuts.length;j++){
      const s=cuts[j-1],t=cuts[j]
      for(const d of signs)band.push([pt(s,d*.004,-.08),pt(t,d*.004,-.08),pt(t,d*.004,height),pt(s,d*.004,height)])
      band.push([pt(s,-.004,height),pt(t,-.004,height),pt(t,.004,height),pt(s,.004,height)])
    }
    if(!path.closed)for(const [edge,s] of [[i===1,cuts[0]],[i===n,cuts.at(-1)]])if(edge)
      band.push([pt(s,-.004,-.08),pt(s,.004,-.08),pt(s,.004,height),pt(s,-.004,height)])
    f.sheet('steel-band',band,color,'metal')
    if(!f.low)f.tube('rolled-top',cuts.map(s=>pt(s,0,height)),.009,color,'metal',6)
  }
  Object.assign(f.plan,{anchors:path.anchors,closed:path.closed,length:path.length,width:.068})
  delete f.plan.axisLength
  return f.finish()
}
