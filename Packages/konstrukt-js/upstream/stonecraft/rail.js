import { Color, Vector3 } from 'three'
import { crownSpans } from './balustrade.js'
import { dimension, swatch } from './solid.js'
import { endSupport } from './joints.js'

const iron=new Color(0x334240), edge=new Color(0x46534c), zinc=new Color(0x89918c)
const acacia=[0xa17851,0x956948,0x8a6243,0x886047,0xad875f]
const oak=[0x72482f,0x784c35,0x80533b,0x67422f]
const xyz=({x,y,z})=>({x,y,z})
const point=p=>new Vector3(p.x,p.y,p.z)
const length=(a,b)=>Math.hypot(a.x-b.x,a.z-b.z)
const round=(r,n)=>Array.from({length:n},(_,i)=>[r*Math.cos(i*2*Math.PI/n),r*Math.sin(i*2*Math.PI/n)])
const rect=(h,d)=>[[-h/2,-d/2],[h/2,-d/2],[h/2,d/2],[-h/2,d/2]]

// Emit one closed member in a vertical bay frame. The support line can slope.
// Use the same profile at both ends, with hard, separately lit cut faces.
function member(site,role,a,b,normal,profile,color,material,fields={}) {
  const x=b.clone().sub(a), span=x.length()
  x.normalize()
  const y=normal.clone().cross(x).normalize()
  const z=x.clone().cross(y)
  const ring=o=>profile.map(([u,v])=>o.clone().addScaledVector(y,u).addScaledVector(z,v))
  const A=ring(a),B=ring(b),n=A.length
  const mesh=site.member(role,{from:xyz(a),to:xyz(b),...fields},color,material)
  for(let i=0;i<n;i++) {
    const j=(i+1)%n
    if(material==='wood')mesh.boardFace(A[i],A[j],B[j],B[i],span)
    else mesh.quad(A[i],A[j],B[j],B[i])
    if(i>0&&i<n-1) {
      mesh.tri(A[0],A[j],A[i],.93)
      mesh.tri(B[0],B[i],B[j],.93)
    }
  }
  return mesh.part
}

function spans(site,bay,crowns) {
  const spans=[]
  if(crowns) {
    return crownSpans(crowns,bay,.155)
  } else {
    const {plan,at,ground}=site
    const n=Math.max(plan.closed?4:1,Math.ceil(plan.length/bay-.1))
    // Split at a change of curvature or at a local summit. A rail never
    // becomes a chain of tiny boxes to reproduce pointer or ground noise.
    const sample=s=>{const p=at(s);return {...p,y:ground(p)}}
    function divide(s,t,a,b) {
      const mid=sample((s+t)/2)
      const dev=length(mid,point(a).lerp(b,.5))
      const summit=mid.y-(a.y+b.y)*.5
      if(t-s>.85&&(dev>.105||Math.abs(summit)>.11)){
        divide(s,(s+t)/2,a,mid)
        divide((s+t)/2,t,mid,b)
      } else {
        if(length(a,b)<.25||dev>.29||Math.abs(summit)>.24)throw new RangeError('Widen this turn or ease the rail grade.')
        spans.push({from:a,to:b})
      }
    }
    for(let i=0;i<n;i++) {
      const s=plan.length*i/n,t=plan.length*(i+1)/n
      divide(s,t,sample(s),sample(t))
    }
  }
  if(!spans.length)throw new RangeError('A railing needs at least one support span.')
  return spans
}

// Both freestanding rails and those set into coping share a single station
// at a step. The socket seats on the upper block, the post reaches the low rail.
export function terraceRail(site,options,crowns) {
  const bay=dimension(options.bay,2.1,1.2,3.8)
  site.plan.rail=railRun(site,options,spans(site,bay,crowns),Boolean(crowns))
}

export function railRun(site,options,bays,mounted=true) {
  const {plan}=site, low=plan.detail==='low', style=options.style??'iron'
  if(!['iron','pipe','cross','lattice','rails','picket'].includes(style))throw new RangeError('Choose iron, pipe, cross, rails, picket or lattice.')
  const pipe=style==='pipe', timber=['lattice','cross','rails','picket'].includes(style)
  const h=dimension(options.height,1.05,.55,1.65)
  const spacing=dimension(options.spacing,style==='lattice'?.24:.135,.09,.38)
  const size=timber?.093:pipe?.054:.059, mat=timber?'wood':'metal'
  const normal=({from:a,to:b})=>new Vector3(a.z-b.z,0,b.x-a.x).normalize()
  const posts=[]
  for(let i=0;i<=bays.length-(plan.closed?1:0);i++) {
    const prev=bays[i-1]??(plan.closed?bays.at(-1):undefined),next=bays[i]??(plan.closed?bays[0]:undefined)
    const p=next?.from??prev.to, other=prev?.to??p
    const base=Math.min(p.y,other.y), seat=Math.max(p.y,other.y)
    const top=seat+h+(timber?.055:pipe?0:.064)
    const N=normal(next??prev)
    if(prev&&next)N.add(normal(prev)).normalize()
    if(N.lengthSq()<.95)throw new RangeError('The railing turns back on itself.')
    const jointEnd=!plan.closed&&i===0?'start':!plan.closed&&i===bays.length?'end':undefined
    posts.push({p:xyz(p),base,seat,top,N,jointEnd})
  }
  const report={style,height:h,bays,posts:posts.map(({p,base,seat,top,jointEnd})=>({position:{...p,y:seat},base,top,...(jointEnd?{jointEnd}:{})}))}
  plan.footings??=[]
  const wood=i=>swatch(style==='lattice'?acacia:oak,plan.seed+i*773)
  const rod=(d,n=8)=>round(d/2,low?5:n)
  const id=i=>i%posts.length
  for(const [i,{p,base,seat,top,N}] of posts.entries()) {
    const jointEnd=posts[i].jointEnd
    if(jointEnd&&endSupport(plan,jointEnd)!=='terminal')continue
    const embed=mounted ? .062 : .16
    const pt=y=>new Vector3(p.x,y,p.z)
    const tint=timber?wood(i):pipe?zinc:iron
    const joint=jointEnd?{jointEnd,terminalSupport:true}:{}
    member(site,'rail-post',pt(base-embed),pt(top),N,pipe?rod(size,12):rect(size,size),tint,mat,{post:i,seatY:seat,embed,...joint})
    if(!mounted)plan.footings.push({position:xyz(pt(seat)),embed})
    if(mounted||!low&&!timber) {
      const d=size+ .055
      member(site,'rail-shoe',pt(seat-.01),pt(seat+.024),N,pipe?rod(d,12):rect(d,d),pipe?zinc:iron,'metal',{post:i,...joint})
      if(!low)member(site,'ferrule',pt(seat+.02),pt(seat+.068),N,pipe?rod(size+.018):rect(size+.014,size+.014),edge,'metal',{post:i,...joint})
    }
    if(!low&&!pipe) {
      const a=size+.025
      member(site,'post-cap',pt(top-.012),pt(top+.014),N,rect(a,a),timber?wood(19+i):edge,mat,{post:i,...joint})
    }
  }

  for(const [i,span] of bays.entries()) {
    const {from:a,to:b}=span
    const jointEnd=!plan.closed&&i===0?'start':!plan.closed&&i===bays.length-1?'end':undefined
    const joint=jointEnd?{jointEnd}:{}
    const N=normal(span),L=length(a,b)
    if(L<.18)throw new RangeError('The rail seats are too close. Use a longer bay.')
    const pos=(x,rise,z=0)=>point(a).lerp(b,x/L).addScaledVector(N,z).add(new Vector3(0,rise,0))
    const emit=(role,p,q,profile,tint,extra)=>member(site,role,p,q,N,profile,tint,mat,{bay:i,...joint,...extra})
    const color=timber?wood(101+i):pipe?zinc:iron
    // The bisector is also the centre plane of a corner post. Stop
    // square rail ends before their inner edges can cross that plane.
    const cut=(j,r)=>{
      const cos=Math.max(.01,N.dot(posts[j].N))
      const overlap=r*Math.sqrt(Math.max(0,1-cos*cos))/cos
      return Math.max(size*.33,Math.min(size*.51,overlap+.0005))
    }
    const rail=(y,profile,z=0)=>{
      const half=Math.max(...profile.map(p=>Math.abs(p[1])))
      emit('rail',pos(cut(i,half),y,z),pos(L-cut(id(i+1),half),y,z),profile,color,{supports:[i,id(i+1)]})
    }
    if(pipe) {
      rail(h,rod(.048,12));rail(h*.51,rod(.033))
      // Each incoming pipe has its own ferrule on its side of the post.
      // A full through-sleeve at both ends duplicated the shared fitting.
      if(!low)for(const y of [h,h*.51]){
        emit('socket',pos(.012,y),pos(.057,y),rod(.063),zinc)
        emit('socket',pos(L-.057,y),pos(L-.012,y),rod(.063),zinc)
      }
    } else if(style==='rails'||style==='picket') {
      const bottom=h*.185,top=h-(style==='picket'?.06:.148)
      rail(bottom,rect(.078,.06));rail(top,rect(.084,.064))
      if(style==='rails')continue
      // The boards stay upright. Cut the ends on the raked faces of the
      // two rails, including the projection of each true section height.
      const slope=Math.hypot(1,(b.y-a.y)/L)
      const from=bottom+.039*slope,to=top-.042*slope
      if(from>=to-.025)throw new RangeError('The picket rails need more height on this slope.')
      const clear=L-size, n=Math.max(1,Math.floor(clear/spacing))
      const stride=clear/n,half=Math.min(.036,stride*.30)
      for(let j=0;j<n;j++){
        const x=size/2+stride*(j+.5)
        const ring=y=>[pos(x-half,y,-.018),pos(x+half,y,-.018),pos(x+half,y,.018),pos(x-half,y,.018)]
        const lower=ring(from),upper=ring(to)
        const board=site.member('rail-picket',{bay:i,...joint,from:xyz(pos(x,from)),to:xyz(pos(x,to)),
          width:2*half,depth:.036},wood(i*719+j),'wood')
        board.quad(...lower);board.quad(...upper.slice().reverse())
        for(let k=0;k<4;k++){
          const q=(k+1)%4
          board.boardFace(upper[k],upper[q],lower[q],lower[k],to-from)
        }
      }
    } else if(style==='cross') {
      const bottom=h*.17,top=h-.045
      rail(bottom,rect(.073,.073));rail(top,rect(.09,.084))
      for(const sign of [-1,1]){
        const left=sign>0?bottom+.042:top-.049, right=sign>0?top-.049:bottom+.042
        emit('cross-brace',pos(size*.6,left,sign*.017),pos(L-size*.6,right,sign*.017),rect(.07,.034),wood(i*7+sign),{layer:sign})
      }
    } else if(style==='lattice') {
      // The laths pass on opposite faces, with back and front rails bearing
      // against their outside edges. All four cuts end inside the same posts.
      const dz=.015, depth=.044, bottom=.075, top=h+.015
      rail(bottom+.07,rect(.068,depth),-2*dz-depth/2+.002)
      rail(top-.115,rect(.068,depth),2*dz+depth/2-.002)
      const start=size/2+.038, run=L-2*start, reach=Math.min(h*.57,run*.72)
      const count=Math.max(2,Math.round((run-reach)/spacing)+1)
      const stride=(run-reach)/(count-1)
      const width=Math.min(.056,stride*.57)
      for(let k=0;k<count;k++)for(const layer of [-1,1]) {
        const x=start+k*stride
        const p=pos(x+(layer<0?reach:0),bottom,layer*dz)
        const q=pos(x+(layer>0?reach:0),top,layer*dz)
        emit('lath',p,q,rect(width,2*dz),wood(i*719+k*2+(layer>0)),{layer})
      }
    } else {
      const lo=.10,hi=h-.12,end=size*.5+.047
      rail(lo,rect(.036,.038));rail(hi,rect(.036,.038));rail(h,rect(.044,.058))
      const n=Math.max(1,Math.floor((L-2*end)/spacing)+1)
      for(let j=0;j<n;j++){
        const s=L*(j+1)/(n+1)
        emit('iron-bar',pos(s,lo+.01),pos(s,h-.014),rect(.018,.018),iron)
        if(!low&&j%2===0)emit('bar-collar',pos(s,hi-.062),pos(s,hi-.017),rect(.031,.031),edge)
      }
    }
  }
  return report
}
