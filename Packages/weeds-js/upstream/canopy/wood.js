import {stream,tau} from '../random.js'
import {habits} from './habits.js'
import {crownInterior,exposureOf} from './sprays.js'
import {avoidWood,bendLimit,bendSpan,lengthOf,headingDot,solidWood,contact} from './clearance.js'
import {cross,unit,frameOf,variantCount} from './shoots.js'

// Sweep a round section along every branch and root, then draw the heavy ones
// out onto one common surface, so that bark runs from the stem into limbs and
// roots without a joint.
const sub=(a,b)=>[a[0]-b[0],a[1]-b[1],a[2]-b[2]]
const dot=(a,b)=>a[0]*b[0]+a[1]*b[1]+a[2]*b[2]

export function branches(nodes){
  const lines=[],queue=[[-1,0]]
  while(queue.length){
    const [from,first]=queue.pop(),line=from<0?[]:[from]
    for(let i=first;i>=0;){
      line.push(i)
      let next=-1
      for(const k of nodes[i].kids)if(next<0||nodes[k].radius>nodes[next].radius)next=k
      for(const k of nodes[i].kids)if(k!==next)queue.push([i,k])
      i=next
    }
    lines.push({line,parent:from<0?null:nodes[from]})
  }
  return lines
}

// Flexibility and phase of each node. Wood and shoots read the same pair, so
// that a leaf never leaves its twig in the wind.
export function flexNodes(nodes,height,seed){
  const r=stream(seed+401)
  for(const n of nodes){
    const p=nodes[n.parent]
    if(!p){n.flex=0;n.phase=0;continue}
    const length=Math.hypot(n.x-p.x,n.y-p.y,n.z-p.z)
    n.flex=n.order?p.flex+length/height*Math.min(3.2,.05/Math.max(.004,n.radius)):0
    n.phase=n.order&&!p.order?r()*tau:p.phase
  }
}

// Two or three buttresses carry the stem, a few weaker roots run between them
// and some only show as a swelling of the ground. They widen the stem, run out
// for one to three metres and sink so slowly that no end is ever seen.
// Lengths in stem radii.
function rootLines(seed,R,stem){
  const r=stream(seed+733),main=2+Math.floor(r()*2),count=main+3+Math.floor(r()*3),turn=r()*tau,out=[]
  const lay=(from,a,end,thick,high,swing,deep)=>{
    const line=[],put=(l,y,q)=>{
      a+=(swing+r.range(-.10,.10))*Math.max(0,Math.min(1,l-.6))
      // The ridges follow the stem where it leans.
      const [x,z]=stem(y*R)
      line.push({p:[x+Math.cos(a)*l*R,y*R,z+Math.sin(a)*l*R],r:q*R,out:l,turn:a,y})
    }
    let first=.98,y0=.50*high
    if(from){line.push(from);first=from.out;y0=from.y}
    else for(const [l,y,q] of [[.50,2.3,.14],[.62,1.6,.25],[.78,1.0,.33]])put(l,y*high,q*thick)
    // The back of the root meets the lawn at two thirds of its way and stays
    // just below it from there on.
    for(const [f,back,q] of [[0,0,.36],[.14,0,.33],[.30,0,.28],[.47,0,.23],[.66,0,.18],[.84,-.05,.14],[1.05,-.16,.10]]){
      if(from&&!f)continue
      const width=q*thick,top=Math.max(0,1-f/.72)**1.9*(y0+.36*thick)+back-deep*f,knee=f>.2&&f<.6?r.range(-.03,.05)*thick:0
      put(first+(end-first)*f,top-width+knee,width)
    }
    out.push(line)
    return line
  }
  for(let i=0;i<count;i++){
    // The strong ones share the round between them, the others fall anywhere.
    const heavy=i<main,strong=heavy?r.range(.72,1):r()**1.6*.55,a=heavy?turn+(i+r.range(-.28,.28))*tau/main:turn+(i-main+.5+r.range(-.4,.4))*tau/(count-main)
    const end=1.7+2.9*strong*r.range(.75,1.15),thick=.42+.95*strong,high=.30+.95*strong*r.range(.75,1.1),deep=heavy?0:r.range(.02,.16)
    const line=lay(null,a,end,thick,high,r.range(-.16,.16),deep)
    if(strong>.4&&r()<.75){
      const at=line[4+Math.floor(r()*2)],side=r()<.5?-1:1
      lay({...at,r:at.r*.72},at.turn+side*r.range(.18,.36),end*r.range(.72,1.05),thick*.62,0,side*r.range(.04,.14),0)
    }
  }
  return out
}

// The ground rises towards an old stem and over its roots, far beyond the place
// where they are last seen. Height above the lawn in metres.
function mound(seed,R,roots,stem){
  const r=stream(seed+577),w=Array.from({length:6},()=>r()*tau),[cx,cz]=stem(0)
  const bumps=(x,z)=>.5*Math.sin(5.1*x+w[0]+2*Math.sin(3.3*z+w[1]))+.5*Math.sin(5.7*z+w[2]+2*Math.sin(2.9*x+w[3]))
  const fine=(x,z)=>Math.sin(17*x+w[4]+2.2*Math.sin(11*z))*Math.sin(15*z+w[5]+2*Math.sin(13*x))
  return (x,z)=>{
    const d=Math.hypot(x-cx,z-cz)/R
    let y=.20*R*Math.exp(-Math.max(0,d-1)/.6)+.035*R*Math.exp(-Math.max(0,d-1)/1.7)
    let over=0
    for(const line of roots)for(let i=3;i<line.length;i++){
      const a=line[i-1],b=line[i],dx=b.p[0]-a.p[0],dz=b.p[2]-a.p[2],t=Math.max(0,Math.min(1,((x-a.p[0])*dx+(z-a.p[2])*dz)/(dx*dx+dz*dz||1)))
      const e=Math.hypot(x-a.p[0]-dx*t,z-a.p[2]-dz*t),thick=a.r+(b.r-a.r)*t,past=i===line.length-1?(1-t)**2:1
      over=Math.max(over,.42*thick*past*Math.exp(-((e/(2.1*thick+.06*R))**2)))
    }
    y=Math.hypot(y,over)
    return y*(1+.12*fine(x,z))+Math.min(1,y/.03)*(.010*bumps(x,z)+.005*fine(x,z))-.012-.05*Math.max(0,d-5)
  }
}
function soilAt(R,stem,height,rings,sides,{position,normal,uv,bough,graft,index}){
  const first=position.length/3,[cx,cz]=stem(0),e=.02,n=sides+1
  for(let i=0;i<=rings;i++)for(let j=0;j<=sides;j++){
    const d=R*(.75+5.4*(i/rings)**1.35),a=(j%sides)/sides*tau,x=cx+Math.cos(a)*d,z=cz+Math.sin(a)*d,y=height(x,z)
    const gx=(height(x+e,z)-height(x-e,z))/(2*e),gz=(height(x,z+e)-height(x,z-e))/(2*e),l=Math.hypot(gx,1,gz)
    position.push(x,i===rings?y-.15:y,z);normal.push(-gx/l,1/l,-gz/l);uv.push(x,z);bough.push(0,0,.02,-.01);graft.push(y,0,-2)
    if(i&&j){const b=first+i*n+j;index.push(b,b-1,b-n,b-1,b-n-1,b-n)}
  }
}

// Distance to all heavy wood, joined with a fillet at every fork.
const span=.3
function createSkin(lines,burls,flute){
  const grid=new Map(),parts=[]
  const enter=(k,p,q,m)=>{
    const lo=[0,1,2].map(i=>Math.floor((Math.min(p[i],q[i])-m)/span)),hi=[0,1,2].map(i=>Math.floor((Math.max(p[i],q[i])+m)/span))
    for(let x=lo[0];x<=hi[0];x++)for(let y=lo[1];y<=hi[1];y++)for(let z=lo[2];z<=hi[2];z++){
      const key=(x+512)*1048576+(y+512)*1024+z+512
      if(grid.has(key))grid.get(key).push(k)
      else grid.set(key,[k])
    }
  }
  lines.forEach(({pts,heavy,root,trunk},id)=>{
    if(heavy)for(let i=1;i<pts.length;i++){
      const a=pts[i-1],b=pts[i],m=Math.max(a.r,b.r)*(root?2.6:2.1),k=parts.length
      if(Math.max(a.r,b.r)<.018)break
      const d=sub(b.p,a.p)
      parts.push({id,start:i===1&&!trunk,root:!!root,a:a.p,d,l:d[0]*d[0]+d[1]*d[1]+d[2]*d[2]||1e-9,r:a.r,g:b.r-a.r})
      enter(k,a.p,b.p,m)
    }
  })
  // Burls swell out of the stem. They have no mesh of their own.
  burls.forEach(({p,r},i)=>{parts.push({id:1e4+i,start:true,root:false,a:p,d:[0,0,0],l:1,r,g:0});enter(parts.length-1,p,p,r*2.2)})
  // This runs millions of times: flat numbers, no objects. A cell holds its
  // parts in the order of their lines, so one line is one run of parts.
  const F=new Float64Array(parts.length*9),line=new Int32Array(parts.length),kind=new Uint8Array(parts.length)
  parts.forEach((s,i)=>{F.set([...s.a,...s.d,1/s.l,s.r,s.g],9*i);line[i]=s.id;kind[i]=(s.root?1:0)+(s.start?2:0)})
  for(const [key,list] of grid)grid.set(key,Int32Array.from(list))
  let cell=-1,near=null
  const foot=lines[0].pts[0].p
  const skin={own:0,other:9,size:0,
    distance(x,y,z,id=-1){
      const key=(Math.floor(x/span)+512)*1048576+(Math.floor(y/span)+512)*1024+Math.floor(z/span)+512
      if(key!==cell){cell=key;near=grid.get(key)}
      let f=9,size=0,own=9,other=9,wide=0
      const n=near?near.length:0
      for(let i=0;i<n;){
        const at=line[near[i]]
        let d=1e9,r=0,flags=0
        for(;i<n&&line[near[i]]===at;i++){
          const k=near[i],o=9*k,dx=F[o+3],dy=F[o+4],dz=F[o+5]
          let u=x-F[o],v=y-F[o+1],w=z-F[o+2],t=(u*dx+v*dy+w*dz)*F[o+6]
          t=t<0?0:t>1?1:t;u-=dx*t;v-=dy*t;w-=dz*t
          const thick=F[o+7]+F[o+8]*t,e=Math.sqrt(u*u+v*v+w*w)-thick
          if(e<d){d=e;r=thick;flags=kind[k]&1|(kind[k]&2&&t<.3?2:0)}
        }
        if(at===id)own=d
        // No mesh closes the start of a branch, so it owns nothing there.
        else if(!(flags&2)&&d<other){other=d;wide=r}
        if(f===9){f=d;size=r;continue}
        const k=(flags&1?1.25:1.5)*Math.min(size,r),h=Math.max(k-Math.abs(f-d),0)/k,first=f<d
        f=Math.min(f,d)-h*h*k*.25
        size=first?size+(r-size)*h*.5:r+(size-r)*h*.5
      }
      skin.own=own;skin.other=other;skin.size=wide
      // Burls and hollows of old wood.
      if(flute){
        // Strands of muscle that wind up the stem and spread into the limbs.
        const a=Math.atan2(z-foot[2],x-foot[0])+.22*y+.5*Math.sin(.9*y),w=Math.sin(3*a+.6)*.55+Math.sin(7*a+1.1*Math.sin(.7*y))*.45
        f+=flute*size*(1-Math.abs(w)*1.6)*Math.max(.25,1-y/9)
      }
      return f-size*.05*(Math.sin(3.7*x+1.3*y)*Math.sin(2.9*y-1.7*z)+.6*Math.sin(7.9*z+2.1*x)*Math.sin(6.3*y+4.1*x))
    }
  }
  return skin
}

// Stations along a branch on a Catmull-Rom curve through its nodes.
// Leaves out rings as long as the line stays within a distance of the full one.
function simplify(pts,loose,joint=0){
  const out=[pts[0]]
  let from=0
  for(let i=2;i<pts.length;i++){
    const a=pts[from],b=pts[i],d=sub(b.p,a.p),l=Math.hypot(...d)||1
    // Keep the rings where a limb grows out of its parent.
    let far=l>Math.max(.5,loose*90)||a.s<joint&&l>.12?loose*2:0
    for(let k=from+1;k<i&&far<=loose;k++){
      if(pts[k].fork){far=loose*2;break}
      const e=sub(pts[k].p,a.p),t=(e[0]*d[0]+e[1]*d[1]+e[2]*d[2])/l
      far=Math.max(far,Math.sqrt(Math.max(0,e[0]*e[0]+e[1]*e[1]+e[2]*e[2]-t*t)),2*Math.abs(pts[k].r-a.r-(b.r-a.r)*t/l))
    }
    if(far>loose){from=i-1;out.push(pts[from])}
  }
  out.push(pts.at(-1))
  return out
}
function stations(nodes,line,parent,least,rings){
  const pts=[],at=i=>nodes[line[Math.max(0,Math.min(line.length-1,i))]]
  let along=0
  for(let i=0;i<line.length-1;i++){
    const a=at(i-1),b=at(i),c=at(i+1),d=at(i+2)
    if(i&&c.radius<least&&b.radius<least){pts.at(-1).r*=.35;break}
    const rb=!i&&parent?c.radius*1.05:b.radius,length=Math.hypot(c.x-b.x,c.y-b.y,c.z-b.z)
    const count=Math.max(1,Math.round(rings*(rb>.12?3:rb>.03?2:1)))
    for(let k=0;k<count;k++){
      const t=k/count,f=(w,x,y,z)=>.5*(2*x+(y-w)*t+(2*w-5*x+4*y-z)*t*t+(3*x-w-3*y+z)*t*t*t)
      pts.push({p:[f(a.x,b.x,c.x,d.x),f(a.y,b.y,c.y,d.y),f(a.z,b.z,c.z,d.z)],r:rb+(c.radius-rb)*t,
        fork:!least&&!k&&(b.spur||b.kids.length>1&&b.radius<.022),s:along+t*length,flex:b.flex+(c.flex-b.flex)*t,phase:c.phase})
    }
    along+=length
    if(i===line.length-2)pts.push({p:[c.x,c.y,c.z],r:c.radius*(c.dead?.8:.35),s:along,flex:c.flex,phase:c.phase})
  }
  return pts
}

// Patches of fallen leaves under the crown, for autumn and winter. A graft of
// -3 marks them; its first number says how early in the fall a patch shows.
function litterAt(seed,count,nodes,[cx,cz],height,{position,normal,uv,bough,graft,index}){
  const r=stream(seed+199)
  let sum=0,n=0
  for(const o of nodes)if(!o.kids.length){sum+=(o.x-cx)**2+(o.z-cz)**2;n++}
  const reach=1.45*Math.sqrt(sum/(n||1)),half=.33*Math.sqrt(1500/count)
  for(let i=0;i<count;i++){
    const d=reach*r()**.62*r.range(.9,1.12),a=r()*tau,x=cx+Math.cos(a)*d,z=cz+Math.sin(a)*d,b=r()*tau,c=Math.cos(b)*half,s=Math.sin(b)*half
    const first=position.length/3,y=.012+.02*r()+(count<1500?.02:0),tone=r(),early=(i+.5)/count
    for(const [u,v] of [[-1,-1],[1,-1],[-1,1],[1,1]]){
      const X=x+u*c-v*s,Z=z+u*s+v*c
      position.push(X,y+Math.max(0,height(X,Z)),Z);normal.push(0,1,0);uv.push(u*half+i%97,v*half+i%89);bough.push(0,0,.02,-.01);graft.push(early,tone,-3)
    }
    index.push(first,first+2,first+1,first+1,first+2,first+3)
  }
}

// Blades of grass along the line where stem and roots enter the ground, which
// hide that line. A graft of -1 marks them for the bark material, one of -2 the soil, and the
// negative seam keeps them out of everything that is about wood.
function grassAt(seed,count,height,R,stem,{position,normal,uv,bough,graft,index}){
  const r=stream(seed+311),line=[]
  for(let i=0;i<index.length;i+=3)for(let k=0;k<3;k++){
    // Points where an edge of the mesh crosses the ground.
    const a=index[i+k],b=index[i+(k+1)%3],over=i=>position[3*i+1]-(graft[3*i+2]<-1?0:height(position[3*i],position[3*i+2])),y=over(a),z=over(b)
    // Those of the soil lie along its edge, those of the bark on the soil.
    if(y<0||z>=0||graft[3*a+2]>=-1&&(bough[4*a+3]<0||bough[4*b+3]<0))continue
    const t=y/(y-z),n=[normal[3*a],normal[3*a+2]],l=Math.hypot(...n)||1
    line.push([position[3*a]+(position[3*b]-position[3*a])*t,position[3*a+2]+(position[3*b+2]-position[3*a+2])*t,n[0]/l,n[1]/l,r.range(.4,1)])
  }
  if(!line.length)return
  for(let i=0;i<count;i++){
    const [x,z,nx,nz,lush]=line[Math.floor(r()*line.length)],out=.004+.09*r()**2,side=r.range(-.05,.05)
    let X=x+nx*out-nz*side,Z=z+nz*out+nx*side
    // Every other blade stands in the open soil, thinning out towards the stem.
    if(i%2){const d=R*(1.25+3.6*Math.sqrt(r())),b=r()*tau;X=stem[0]+Math.cos(b)*d;Z=stem[1]+Math.sin(b)*d}
    const high=lush*r.range(.04,.15),wide=r.range(.003,.0075),turn=r()*tau,c=Math.cos(turn)*wide,s=Math.sin(turn)*wide
    const lean=high*r.range(.15,.8),way=Math.atan2(nz,nx)+r.range(-1.5,1.5),dx=Math.cos(way)*lean,dz=Math.sin(way)*lean,ground=Math.max(0,height(X,Z)),first=position.length/3,tone=r()
    for(const [w,t] of [[-1,0],[1,0],[-.8,.55],[.8,.55],[0,1]]){
      position.push(X+c*w+dx*t*t,ground-.03+(high+.03)*t,Z+s*w+dz*t*t)
      normal.push(nx*.35,.87,nz*.35);uv.push(t,tone);bough.push(0,0,.02,-.01);graft.push(t,tone,-1)
    }
    for(const [a,b,d] of [[0,1,2],[2,1,3],[2,3,4]])index.push(first+a,first+b,first+d,first+b,first+a,first+d)
  }
}

// No daughter, bud or leaf can move along the interior of a bare run.
// A series of small turns can otherwise turn the limb all the way back
// on itself, even when every individual joint meets the curvature limit.
function bareRuns(nodes,line,visit,min=.43){
  let start=0,length=0
  for(let i=1;i<line.length;i++){
    const a=nodes[line[i-1]],b=nodes[line[i]]
    length+=Math.hypot(b.x-a.x,b.y-a.y,b.z-a.z)
    if(b.kids.length===1&&!b.leafy)continue
    if(!b.dead&&length>min){
      const p=nodes[line[start]]
      visit(start,i,length,Math.hypot(b.x-p.x,b.y-p.y,b.z-p.z),nodes[line[start+1]].radius)
    }
    start=i;length=0
  }
}

function easeHooks(nodes,line){
  bareRuns(nodes,line,(i,j,length,chord,r)=>{
    if(j-i<3||length<.75||r<.006||r>.036||length<=1.25*chord)return
    const a=nodes[line[i]],b=nodes[line[j]]
    const pull=Math.min(.68,2*(length/Math.max(.001,chord)-1.25))
    for(let k=i+1;k<j;k++){
      const n=nodes[line[k]],t=(k-i)/(j-i)
      n.x+=pull*(a.x+(b.x-a.x)*t-n.x)
      n.y+=pull*(a.y+(b.y-a.y)*t-n.y)
      n.z+=pull*(a.z+(b.z-a.z)*t-n.z)
    }
  })
}

// Limit change in heading per metre. A thick limb distributes its bend
// over many internodes. Preserve the trunk, forks on the trunk and all
// terminal anchors. Intermediate sprays are rebound after fitting.
function easeLimbs(nodes,kind,height){
  const limit=bendLimit[kind]
  for(const {line,parent} of branches(nodes)){
    if(line.length<2||nodes[line[1]].dead||nodes[line[1]].sprout)continue
    const n=line.length-1,at=i=>nodes[line[i]]
    // A softened scaffold can move a fork far from its old position.
    // Carry the change out along the daughter to avoid stretching its
    // first internode into a long straight rod.
    if(parent)for(let k=1;k<=n;k++){
      const a=at(k-1),b=at(k)
      if(b.ahead||b.dead)break
      const length=lengthOf(a,b),cap=Math.max(.31,.41*height/18)
      if(length<=cap)break
      const s=cap/length
      b.x=a.x+(b.x-a.x)*s;b.y=a.y+(b.y-a.y)*s;b.z=a.z+(b.z-a.z)*s
    }
    if(parent)easeHooks(nodes,line)
    // The crown envelope lets occasional tips run ahead. Below the
    // exposed rim, replace that allowance with a short growth unit.
    const tip=at(n),base=at(n-1)
    if(tip.leafy&&!tip.dead&&tip.radius<.004){
      const target=(.13+.2*exposureOf(tip)+.05*Math.abs(tip.dx))*Math.min(1,height/12)
      const length=lengthOf(base,tip)
      if(length>target){
        const trim=crownInterior(tip,height)*(1-target/length)
        tip.x+=(base.x-tip.x)*trim;tip.y+=(base.y-tip.y)*trim;tip.z+=(base.z-tip.z)*trim
      }
    }
    // Light-seeking terminal wood on a pendant branch bends up, without
    // pulling the leafy end away from its original resting point.
    const lift=parent&&at(1).radius>.025&&n>=7&&!at(n).dead&&Math.max(...line.map(i=>nodes[i].y))-at(n).y>.62
    if(n===1)continue
    if(lift){
      const low=at(n).y
      if(at(n-1).y>low-.02){
        const span=Math.min(6,n-2),start=at(n-span).y
        for(let i=1;i<span;i++){
          const p=at(n-i)
          const t=i/span
          p.y=Math.max(.35,low+(start-low)*t*t-.19*Math.sin(Math.PI*t))
        }
      }
    }
    let start=0
    while(start<n&&!at(start+1).order)start++
    const pull=(i,a,b,t,k)=>{
      const p=at(i)
      p.x+=k*(a.x+(b.x-a.x)*t-p.x)
      p.y+=k*(a.y+(b.y-a.y)*t-p.y)
      p.z+=k*(a.z+(b.z-a.z)*t-p.z)
      if(lift&&i===n-1)p.y=Math.min(p.y,at(n).y-.003)
    }
    for(let pass=0;pass<192;pass++){
      let changed=false
      for(let j=start+1;j<n;j++){
        const i=pass%2?n+start-j:j,a=at(i-1),b=at(i),c=at(i+1)
        if(c.dead)continue
        const u=lengthOf(a,b),v=lengthOf(b,c)
        if(u*v<1e-10)continue
        const cos=headingDot(a,b,b,c)/(u*v),max=Math.min(.59,(u+v)*.5*limit/b.radius)
        if(cos>=Math.cos(max))continue
        const strength=Math.min(.92,1.26*(1-max/Math.acos(Math.max(-1,cos))))
        pull(i,a,c,.5,strength)
        if(strength>.0005)changed=true
      }
      // A sequence of small turns can make a hairpin across several
      // living forks. Test overlapping lengths of the same continuation.
      if(pass<12)for(let i=start;i<n-1;i++){
        const a=at(i),b=at(i+1),u=lengthOf(a,b),span=bendSpan(b.radius)
        let arc=u
        for(let j=i+2;j<=n;j++){
          const c=at(j-1),d=at(j),v=lengthOf(c,d)
          arc+=v
          if(arc>span||d.dead)break
          if(arc<=1.21*lengthOf(a,d)&&headingDot(a,b,c,d)>=-.36*u*v)continue
          for(let k=i+1;k<j;k++)pull(k,a,d,(k-i)/(j-i),.11)
          changed=true
          break
        }
      }
      if(!changed)break
    }
  }
}

// The radius used during growth is a load estimate. Resolve the last few
// millimetres after choosing all shoot positions and the coarser meshes.
export const diameterMM={oak:[2,4],beech:[1.5,3],lime:[1.5,3],hornbeam:[1.4,2.6]}

export function finishTwigs(nodes,kind,seed,height=18,baseTip=habits[kind].tip){
  const [lo,hi]=diameterMM[kind],r=stream(seed+851),active=[0]
  for(let i=0;i<active.length;i++){
    const n=nodes[active[i]],p=nodes[n.parent]
    if(n.dead&&p){
      // A broken spur stops a few diameters outside its collar.
      const d=Math.hypot(n.x-p.x,n.y-p.y,n.z-p.z)||1
      const t=Math.min(1,(p.radius+n.radius*r.range(1.35,2.7))/d)
      n.x=p.x+(n.x-p.x)*t;n.y=p.y+(n.y-p.y)*t;n.z=p.z+(n.z-p.z)*t
      n.flex=p.flex+(n.flex-p.flex)*t;n.kids=[]
    }else if(!n.kids.length&&p&&n.cut){
      // Undo the display allowance on the coarse tip. Keep the same socket
      // and the same wind weight as the last packet, even on a side shoot.
      const t=n.cut/Math.min(1,n.cut+.03)
      n.x=p.x+(n.x-p.x)*t;n.y=p.y+(n.y-p.y)*t;n.z=p.z+(n.z-p.z)*t
      n.flex=p.flex+(n.flex-p.flex)*n.cut
      const vigour=.72*r()+.28*Math.min(1,Math.max(0,n.light))
      // The new shoot must fit the wood it grows out of. Leave a small
      // shoulder for the annual scar, with more taper on vigorous shoots.
      const base=Math.max(lo,2000*n.neck)
      n.radius=(base+Math.max(0,hi-base)*vigour*.21)*.0005
    }else for(const k of n.kids)active.push(k)
  }
  // Accumulate sapwood area back from the buds, with a little taper even
  // on a straight run. Preserve the existing cross sections at major forks.
  for(let i=active.length-1;i>0;i--){
    const n=nodes[active[i]]
    if(!n.kids.length||n.radius>=.012)continue
    let area=0
    for(const k of n.kids){
      const c=nodes[k],l=Math.hypot(c.x-n.x,c.y-n.y,c.z-n.z)
      area+=(c.radius+.00084*l)**2
    }
    const t=Math.max(0,(n.radius-.004)/.008)
    n.radius+=(Math.min(n.radius,Math.sqrt(area))-n.radius)*(1-t*t*(3-2*t))
  }
  easeLimbs(nodes,kind,height)
  // Recheck the same elastic-similarity ceiling as tree.js on the
  // remaining live reach, after the last internode has been trimmed.
  const reach=new Float32Array(nodes.length)
  for(let i=active.length-1;i>0;i--){
    const j=active[i],n=nodes[j],p=nodes[n.parent]
    if(n.dead)continue
    if(n.order)n.radius=Math.min(n.radius,baseTip+.0115*reach[j]**1.5)
    reach[n.parent]=Math.max(reach[n.parent],reach[j]+lengthOf(p,n))
  }
  avoidWood(nodes,kind,branches(nodes))
}

// On fine supports insert the intervening buds. The axis sags between
// its real sockets, then rises to the light. The short zigzag reverses
// at alternate buds. Keep the unbent segment next to a solid surface.
function internodes(nodes,line,thin,wood){
  const first=nodes[line[1]],dynamic=first.radius<thin
  // A basal shoot emerges from a buried root alongside the stem.
  // Extend its first above-ground direction down into the soil. Keep
  // every above-ground ring and leaf socket at the same place.
  if(first.sprout&&line.length>2&&line[0]===0){
    const b=nodes[line[2]],t=(first.y+.015)/Math.max(.01,b.y-first.y)
    const start={...first,x:first.x+t*(first.x-b.x),y:-.015,z:first.z+t*(first.z-b.z)}
    return [nodes.push(start)-1,...line.slice(1)]
  }
  if(first.dead||first.sprout)return line
  const path=[line[0]]
  for(let i=1;i<line.length;i++){
    const j=line[i],a=nodes[line[i-1]],b=nodes[j],l=lengthOf(a,b)
    const step=dynamic?.165:b.radius<thin?.26:.42
    const fixed=b.leafy&&(b.kids.length||b.many)
    if(!fixed&&b.radius<.019&&l>step&&!wood.fixed[j]){
      const n=Math.min(9,Math.ceil(l/step)),dx=b.x-a.x,dz=b.z-a.z
      const w=i===1?Math.min(a.radius,1.12*b.radius,dynamic?(thin+b.radius)*.5:Infinity):a.radius
      const sag=dynamic?0:Math.min(.042,l*.026),stride=l/n
      const sway=dynamic?0:Math.min(.011,stride*.042)*Math.min(1,.005/b.radius)
      const reach=w+sag+sway
      if(!wood.nearby(a,b,reach).some(v=>contact(a,b,v,reach))){
        const angle=Math.atan2(dz,dx)+Math.PI*.5+.32*Math.sin(j)
        for(let k=1;k<n;k++){
          const t=k/n,side=(k%2?1:-1)*sway*Math.cos(j*.81)
          const joint={x:a.x+dx*t+Math.cos(angle)*side,z:a.z+dz*t+Math.sin(angle)*side,
            y:a.y+(b.y-a.y)*t-sag*Math.sin(Math.PI*t),phase:b.phase,flex:a.flex+(b.flex-a.flex)*t,
            radius:w+(b.radius-w)*t,kids:[j],spur:true}
          path.push(nodes.length)
          nodes.push(joint)
        }
      }
    }
    path.push(j)
  }
  if(dynamic)bow(nodes,path,wood)
  return path
}

// Bend a whole run under the weight of the spray. Intervening buds
// include the original growth nodes as well as inserted rings. Only move
// free buds between the two attachments. The parent and tip stay fixed.
function bow(nodes,path,wood){
  bareRuns(nodes,path,(i,end,length,chord)=>{
    if(end-i<2||chord<.92*length)return
    const start=nodes[path[i]],tip=nodes[path[end]],phase=path[end]*2.399
    const d=unit([tip.x-start.x,tip.y-start.y,tip.z-start.z])
    const side=unit(cross(d,[.37*Math.cos(phase),1,.37*Math.sin(phase)]))
    const sag=Math.min(.048,.061*length)*(1-d[1]*d[1])
    const next=[start]
    let along=0
    for(let k=i+1;k<end;k++){
      const n=nodes[path[k]],step=lengthOf(nodes[path[k-1]],n)
      along+=step
      // A secondary flush can sit partway along the last segment.
      if(k===end-1&&tip.leafy&&(tip.kids.length||tip.many)){next.push(n);continue}
      const pitch=Math.min(.009,Math.min(step,lengthOf(n,nodes[path[k+1]]))*.065)
      const w=((k-i)%2?1:-1)*pitch*(.85+.15*Math.sin(path[k]))
      next.push({...n,x:n.x+side[0]*w,z:n.z+side[2]*w,
        y:n.y+side[1]*w-sag*Math.sin(Math.PI*along/length)})
    }
    next.push(tip)
    for(let k=1;k<next.length;k++){
      const a=next[k-1],b=next[k],r=b.radius
      for(const v of wood.nearby(a,b,r))if(contact(a,b,v,r))return
    }
    // Include both neighbouring internodes at a junction between runs.
    // Use the strictest bend limit on these fine additions.
    const at=k=>next[k-i]??nodes[path[k]]
    for(let k=Math.max(1,i);k<=Math.min(path.length-2,end);k++){
      const a=at(k-1),b=at(k),c=at(k+1),u=lengthOf(a,b),v=lengthOf(b,c)
      const limit=Math.min(.59,.5*(u+v)*bendLimit.beech/b.radius)
      if(headingDot(a,b,b,c)<Math.cos(limit)*u*v)return
    }
    for(let k=i+1;k<end;k++)nodes[path[k]]=next[k-i]
  },.18)
}

// Break long bare runs with alternating side shoots, always originating
// on an actual ring, including on an otherwise solitary upright whip.
function laterals(nodes,line,seed,out,spacing=.43){
  const tip=nodes[line.at(-1)]
  if(!tip.leafy||tip.sprout||tip.dead)return
  bareRuns(nodes,line,(i,end,length,chord,radius)=>{
    const start=nodes[line[i]],last=nodes[line[end]],dy=last.y-start.y
    const whip=last===tip&&chord>=.60&&dy>=.68*chord
    if(!whip&&radius>.022)return
    const r=stream(seed+1061+line[end]*971),n=Math.min(end-i-1,Math.floor(length/(whip?.36:spacing)))
    let angle=whip?r()*tau:Math.atan2(last.z-start.z,last.x-start.x)+Math.PI/2
    for(let k=1;k<=n;k++){
      const a=nodes[line[i+Math.round((end-i)*k/(n+1))]]
      a.spur=true
      angle+=Math.PI+r.range(-.55,.55)
      const q=frameOf([Math.cos(angle),r.range(.03,.54),Math.sin(angle)],[0,1,.05])
      out.push(a.x,a.y,a.z,r.range(.64,.88),...q,variantCount,a.phase,a.flex,r())
    }
  },spacing)
}

// A branch drawn as bark must reach a leafy end even where the fine
// lateral draw has faded. Finish it with a triangular section at every
// remaining node. Only whole side twigs may be dropped as a unit.
function takeTwigs(nodes,line,parent,thin,out,ends){
  let i=1
  while(i<line.length&&nodes[line[i]].radius>=thin)i++
  if(i===line.length)return line
  if(i>1){
    const pts=stations(nodes,line.slice(i-1),null,0,1)
    pts.at(-1).r=nodes[line.at(-1)].radius
    const a=pts[0],d=unit(sub(a.p,pts[1].p))
    a.p=a.p.map((x,j)=>x+d[j]*a.r)
    ends.push({pts,extension:true})
    return line.slice(0,i)
  }
  for(let k=1;k<line.length;k++){
    const a=nodes[line[k-1]],b=nodes[line[k]],w=k===1&&parent?Math.min(a.radius,1.12*b.radius):a.radius
    out.push(a.x,a.y,a.z,w,b.x,b.y,b.z,b.radius,b.phase,a.flex,b.flex,k===1?1-line.length:0)
  }
  return []
}

export function woodMesh({nodes,seed,flute=0,burls:knots=1},{tips=false,least=.0035,sides=1,rings=1,loose=0,fine=0,joined=true,blades=0,litter=0,soil=[12,56]}={}){
  const R=nodes[0].radius,position=[],normal=[],uv=[],bough=[],graft=[],index=[],lines=[]
  const twigs=[],spurs=[],ends=[]
  // Extra bud points belong to this mesh only.
  const joints=tips?nodes.slice():nodes,wood=tips?solidWood(nodes):null
  for(const {line,parent} of branches(nodes)){
    // Twigs high up are cut a little sooner.
    const start=nodes[line[0]],child=nodes[line[1]??line[0]]
    // Rods at the foot support visible leaves against open ground. Keep
    // their stems through the middle level even when twigs aloft disappear.
    const cutoff=child.sprout&&least<.04?.0025:fine?least*(1+Math.min(.5,Math.max(0,start.y-3)*.1)):least
    const thin=parent?cutoff:Math.min(cutoff,.65*child.radius)
    const path=tips&&line.length>1?internodes(joints,line,thin,wood):line
    if(tips)laterals(joints,path,seed,spurs,child.radius<thin?.32:.43)
    const run=tips?takeTwigs(joints,path,parent,thin,twigs,ends):line
    if(child.radius<thin||run.length<2)continue
    const broken=tips&&joints[run.at(-1)].dead
    let pts=stations(joints,run,parent,tips?0:thin,rings)
    if(tips)pts.at(-1).r=joints[run.at(-1)].radius*(broken?.84:1)
    if(pts.length<2)continue
    if(!parent){
      // Close rings where the stem widens into the ground.
      const over=pts.find(q=>q.p[1]>3*R)??pts.at(-1),low=[],steps=Math.max(5,Math.round(26*rings))
      const next=pts[Math.min(pts.length-1,pts.indexOf(over)+1)],run=Math.max(1e-6,next.p[1]-over.p[1]),slope=[(next.p[0]-over.p[0])/run,(next.p[2]-over.p[2])/run]
      for(let i=0;i<steps;i++){
        const y=-.6*R+(over.p[1]+.6*R)*i/steps,t=Math.max(0,y)/over.p[1],g=y/over.p[1],a=t*t*(3-2*t)+t*(1-t)**2+Math.min(0,g),b=t*t*(t-1)*over.p[1]
        low.push({p:[over.p[0]*a+slope[0]*b,y,over.p[2]*a+slope[1]*b],r:(R+(over.r-R)*t)*(1+.16*Math.exp(-Math.max(0,y/R)/1.3)+.12*Math.exp(-Math.max(0,y/R)/.45)),s:y,flex:0,phase:0,low:true})
      }
      pts=low.concat(pts.filter(q=>q.s>=over.s))
      // One length from end to end, or the bark would be squeezed into a ring.
      pts.forEach((q,i)=>{q.s=i?pts[i-1].s+Math.hypot(...sub(q.p,pts[i-1].p)):0})
    }
    // What an eye at walking height cannot see is left out: the finest level
    // allows itself more, the higher the wood hangs.
    const low=Math.min(...pts.map(q=>q.p[1])),error=Math.max(loose,fine*Math.max(1.5,low-2))
    if(loose)pts=simplify(pts,loose*(parent?1:.4))
    else if(fine&&parent)pts=simplify(pts,error*1.7,parent.radius*1.8)
    lines.push({pts,error,parent,broken,trunk:!parent,heavy:pts[Math.min(2,pts.length-1)].r>.02})
  }
  for(const end of ends)lines.push(end)
  const stem=y=>{
    const pts=lines[0].pts,i=Math.max(1,pts.findIndex(q=>q.p[1]>=y)),a=pts[i-1].p,b=pts[i].p
    const t=Math.max(0,Math.min(1,(y-a[1])/Math.max(1e-6,b[1]-a[1])))
    return [a[0]+(b[0]-a[0])*t,a[2]+(b[2]-a[2])*t]
  }
  const roots=rootLines(seed,R,stem),ground=mound(seed,R,roots,stem)
  for(const path of roots){
    const at=i=>path[Math.max(0,Math.min(path.length-1,i))],pts=[],count=Math.max(1,Math.round(5*rings))
    let s=0
    for(let i=0;i<path.length-1;i++)for(let k=0;k<count;k++){
      const t=k/count,[a,b,c,d]=[at(i-1),at(i),at(i+1),at(i+2)]
      const p=[0,1,2].map(j=>.5*(2*b.p[j]+(c.p[j]-a.p[j])*t+(2*a.p[j]-5*b.p[j]+4*c.p[j]-d.p[j])*t*t+(3*b.p[j]-a.p[j]-3*c.p[j]+d.p[j])*t*t*t))
      if(pts.length)s+=Math.hypot(...sub(p,pts.at(-1).p))
      pts.push({p,r:b.r+(c.r-b.r)*t,s,flex:0,phase:0})
    }
    lines.push({pts,parent:nodes[0],trunk:false,heavy:true,root:true})
  }
  const r=stream(seed+911),burls=Array.from({length:Math.round((5+Math.floor(r()*5))*knots)},()=>{
    const y=R*r.range(1.8,9),a=r()*tau,q=lines[0].pts.find(q=>q.p[1]>=y)??lines[0].pts.at(-1),size=q.r*(.09+.20*r()**2.5)
    return {p:[q.p[0]+Math.cos(a)*(q.r-size*.5),y,q.p[2]+Math.sin(a)*(q.r-size*.5)],r:size}
  })
  const skin=joined?createSkin(lines,burls,flute):null
  // The bark chart of the stem, for roots and limbs that grow out of it. They
  // carry it up to the joint, so both sides show the same bark there.
  const stemRings=[]
  let stemRepeat=1
  function stemChart(p,near,root){
    let i=1
    while(i<stemRings.length-1&&dot(sub(p,stemRings[i].p),stemRings[i].T)>0)i++
    const a=stemRings[i-1],b=stemRings[i],u=dot(sub(p,a.p),a.T),w=-dot(sub(p,b.p),b.T),t=Math.max(-1,Math.min(1,u/((u+w)||1)))
    const q=a.p.map((x,k)=>x+(b.p[k]-x)*t),d=sub(p,q)
    let turn=Math.atan2(dot(d,b.Z),dot(d,b.X))
    if(near!==null)turn=near+Math.atan2(Math.sin(turn-near),Math.cos(turn-near))
    const size=root?(stemRepeat-1)/stemRepeat:1
    return {turn,uv:[turn/tau*stemRepeat*size,(a.v+(b.v-a.v)*t)/2*size]}
  }
  lines.forEach(({pts,error=0,parent,trunk,heavy,root,broken,extension},id)=>{
    const thick=Math.max(...pts.slice(1,4).map(q=>q.r)),collar=parent?.radius??0
    const enough=error?Math.ceil(Math.PI/Math.sqrt(2*Math.min(.5,error/thick))):99
    const n=extension?3:trunk?Math.max(14,Math.round(88*sides)):Math.max(3,Math.min(enough,Math.round(Math.min(52,2.6+60*Math.sqrt(thick)*(thick>.1?1.25:.62))*sides)))
    // Bark is coarse on the stem and finer on the limbs.
    const repeat=trunk?Math.max(2,Math.round(tau*thick*.85)):Math.max(1,Math.round(tau*thick*(root?.62:1.45))),w=n+1,first=position.length/3,solved=new Uint8Array(pts.length*w)
    const grown=!trunk&&heavy&&skin&&stemRings.length>1&&(root||lines[0].nodes?.has(parent))
    let side=null
    if(trunk)stemRepeat=repeat
    let X=unit(cross(Math.abs(unit(sub(pts[1].p,pts[0].p))[1])>.9?[0,0,1]:[0,1,0],unit(sub(pts[1].p,pts[0].p)))),v=0
    pts.forEach((q,i)=>{
      const T=unit(sub(pts[Math.min(pts.length-1,i+1)].p,pts[Math.max(0,i-1)].p))
      const Z=unit(cross(X,T));X=cross(T,Z)
      if(i)v+=(q.s-pts[i-1].s)*repeat/(tau*Math.max(.004,q.r))
      if(trunk)stemRings.push({p:q.p,T,X,Z,v})
      if(grown&&side===null)side=stemChart(pts[Math.min(3,pts.length-1)].p,null,root).turn
      const joint=skin&&heavy&&q.r>.012
      const room=trunk||root||extension?Infinity:collar*.62+Math.max(0,q.s)*.75
      const swell=trunk||root||joint||extension?1:1+.55*Math.exp(-Math.max(0,q.s-collar*.75)/(1.5*thick+.01))
      for(let j=0;j<=n;j++){
        const a=j/n*tau,c=Math.cos(a),s=Math.sin(a),o=[X[0]*c+Z[0]*s,X[1]*c+Z[1]*s,X[2]*c+Z[2]*s]
        let radius=Math.min(room,q.r*swell),seam=0,g=o,share=0
        const P=t=>[q.p[0]+o[0]*t,q.p[1]+o[1]*t,q.p[2]+o[2]*t]
        if(joint){
          let t=q.r,p=P(t)
          for(let k=0;k<9;k++){
            const f=skin.distance(...p)
            t=Math.max(.4*q.r,Math.min(3*q.r,t-f*.9));p=P(t)
            if(Math.abs(f)<.0008)break
          }
          skin.distance(...p,id)
          const past=skin.own-skin.other,size=Math.min(q.r,skin.size||q.r)
          radius=t
          if(skin.other<9){
            seam=Math.max(0,1-Math.abs(past)/(1.1*size))
            share=past>0?1:Math.max(0,1+past/(1.5*size))
            const e=.005,D=(x,y,z)=>skin.distance(p[0]+x,p[1]+y,p[2]+z),A=D(e,-e,-e),B=D(-e,-e,e),C=D(-e,e,-e),E=D(e,e,e)
            g=[A-B-C+E,C-A-B+E,B-A-C+E]
            const l=Math.hypot(...g)
            if(l>1e-9){g=g.map(v=>v/l);solved[i*w+j]=1}else g=o
            // Beyond the joint this part runs on inside the other one, at first
            // just deep enough that the two never lie in the same place.
            const under=Math.min(1,Math.max(0,past/size-.4)/.5)
            radius=(radius-.05*size*Math.min(1,Math.max(0,past/size)/.2))*(1-.6*under)
            // A negative seam marks buried wood.
            if(under>.5)seam=-under
          }
        }
        const at=P(radius)
        if(broken&&i===pts.length-1){
          const chip=q.r*(.1*Math.sin(5*a+seed)+.18*Math.cos(3*a+.5))
          for(let k=0;k<3;k++)at[k]+=T[k]*chip
        }
        position.push(...at)
        if(grown&&share>0){
          // Level ground would stretch the chart of an upright stem.
          graft.push(...stemChart(at,side,root).uv,share*Math.min(1,Math.max(0,1.5-1.6*g[1])))
        }else if(trunk){
          // The foot wears the same bark at another size, one chart less around
          // the stem. Where the two meet, no pattern can repeat.
          const t=Math.max(0,Math.min(1,1.25-at[1]/(4.2*R)))
          graft.push(j/n*(repeat-1),v/2*(repeat-1)/repeat,t*t*(3-2*t))
        }else graft.push(j/n*repeat,v/2,broken&&i?-.4:0)
        normal.push(...g);uv.push(j/n*repeat,v/2);bough.push(q.phase,q.flex,root&&q.p[1]>.05?Math.max(q.r,.25):q.r,seam)
      }
      if(i)for(let j=0;j<n;j++){
        const a=first+(i-1)*w+j,b=a+w
        index.push(a,b,a+1,a+1,b,b+1)
      }
    })
    if(broken){
      // Duplicate the rim so the fracture has a crisp edge and a flat normal.
      const q=pts.at(-1),T=unit(sub(q.p,pts.at(-2).p)),base=position.length/3
      for(let j=0;j<n;j++){
        const a=3*(first+(pts.length-1)*w+j)
        position.push(position[a],position[a+1],position[a+2]);normal.push(...T)
        uv.push(j/n,1);graft.push(0,0,-.4);bough.push(q.phase,q.flex,q.r,0)
        if(j>=2)index.push(base,base+j,base+j-1)
      }
    }
    // Smooth normals from the rings where nothing joins. The seam agrees.
    const P=(i,j)=>{const k=3*(first+i*w+((j%n)+n)%n);return [position[k],position[k+1],position[k+2]]}
    for(let i=0;i<pts.length;i++)for(let j=0;j<=n;j++){
      if(solved[i*w+j])continue
      const g=cross(sub(P(Math.min(pts.length-1,i+1),j),P(Math.max(0,i-1),j)),sub(P(i,j+1),P(i,j-1)))
      const l=Math.hypot(...g),k=3*(first+i*w+j)
      if(l<1e-12)continue
      const sign=g[0]*normal[k]+g[1]*normal[k+1]+g[2]*normal[k+2]<0?-1/l:1/l
      for(let m=0;m<3;m++)normal[k+m]=g[m]*sign
    }
  })
  soilAt(R,stem,ground,...soil,{position,normal,uv,bough,graft,index})
  if(blades)grassAt(seed,blades,ground,R,stem(0),{position,normal,uv,bough,graft,index})
  if(litter)litterAt(seed,litter,nodes,stem(0),ground,{position,normal,uv,bough,graft,index})
  return {...tips&&{twigs:new Float32Array(twigs),spurs:new Float32Array(spurs)},position:new Float32Array(position),normal:new Float32Array(normal),uv:new Float32Array(uv),
    bough:new Float32Array(bough),graft:new Float32Array(graft),index:new Uint32Array(index)}
}
