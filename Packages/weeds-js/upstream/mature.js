import {Color, Euler, Vector3} from 'three'
import {treeSkin} from './tree-skin.js'
import {stream, skeleton, tau} from './branching.js'
import {beechBoughs,guideBough} from './beech-growth.js'
import {oakShootColour} from './oak-shoot.js'
import {summerCrown} from './oak-growth.js'
import {stemBase,oakBole} from './trunk-flare.js'

import {leafOptics as foliage} from './leaf-optics.js'
import {unit} from './seed.js'

// Widths sampled along one side of the midrib. Lengths in metres.
const oval = [0,.34,.57,.72,.84,.91,.98,1,.98,.93,.84,.71,.55,.31,0]
const presets = {
  linden: {profile:'linden',cluster:2.23, layers:8.5, middleTint:[0.99, 0.96, 0.96], coverage:0.78, farTint:[1.03, 1.1, 1.29],
    floor:.19, scaffoldRise:1.26, relief:.016, spread:.34, leader:.42, rise:.09, crook:.23, girth:.023, leaf:[.07,.10,.9], outline:[0,.66,.983,.993,.86,.59,.233,0], green:foliage.linden.summer[0], bark:0x716352, skin:'furrows'},
  horseChestnut: {profile:'horseChestnut',candles:true,mass:1.55,cluster:2, layers:6, middleTint:[1.23, 1.12, 1.2], coverage:0.735, farTint:[1.27, 1.31, 1.57],
    floor:.15, scaffoldRise:.74, spread:.37, leader:.34, rise:.06, crook:.19, girth:.026, leaf:[.12,.19,.38], outline:[0,.28,.59,.9,1,.91,.65,0], fingers:5, green:foliage.horseChestnut.summer[0], bark:0x746357, skin:'scales'},
  plane: {profile:'plane',seedBalls:true,arms:6,cluster:2.08, layers:6, middleTint:[1.19, 1.15, 1.21], coverage:0.82, farTint:[1.18, 1.23, 1.46],
    floor:.26, scaffoldRise:.69, mass:.46, spread:.48, leader:.37, rise:.07, crook:.31, girth:.028, leaf:[.12,.155,.98], outline:[0,.96,.58,1,.38,.49,.21,0], green:foliage.plane.summer[0], bark:0xab9e81, skin:'plates'},
  oak: {profile:'oak',mantle:true,cluster:1.87, layers:5.25, middleTint:[0.96, 0.93, 0.95], coverage:0.766, farTint:[0.95, 1.02, 1.19],
    floor:.16, scaffoldRise:.24, relief:.032, spread:.53, leader:.28, rise:.03, crook:.43, girth:.032, leaf:[.085,.135,.58], outline:[0,.55,.3,.81,.47,1,.61,.92,.54,.73,.32,.4,0], green:foliage.oak.summer[0], bark:0x665848, skin:'furrows'},
  birch: {profile:'birch',strand:1.54,cluster:2.29, layers:14, middleTint:[1.12, 1.08, 1.18], coverage:0.68, farTint:[1.26, 1.38, 1.82],
    floor:.23, scaffoldRise:.86, mass:1.04, spread:.215, leader:.78, rise:.13, crook:.22, girth:.014, drop:.92, leaf:[.04,.07,.8], outline:[0,.74,1,.88,.636,.397,.181,0], green:foliage.birch.summer[0], bark:0xd9d6c9, skin:'diamonds'},
  beech: {profile:'beech',tiers:.82,cluster:1.84, layers:5, middleTint:[1.11, 1.06, 1.15], coverage:0.713, farTint:[1.16, 1.22, 1.56],
    floor:.058, scaffoldRise:.88, mass:1.18, spread:.43, leader:.55, rise:.11, crook:.15, girth:.025, leaf:[.065,.10,.67], outline:oval, green:foliage.beech.summer[0], bark:0x8b8880, skin:'smooth'}
}

// A copied record inherits its profile's defaults. Compare edits against
// the original values even if the host also edits a built-in record.
export const matureForms=Object.fromEntries(Object.entries(presets).map(([k,v])=>[k,{...v}]))

// Instances carry the upper albedo. Ratios preserve each shoot's tint
// on the reverse side and in transmitted light without another vertex stream.
function leafMaterial(profile,season,green,translucency){
  const palette=foliage[profile]?.microns?foliage[profile]:foliage.linden
  const bare=season==='winter'
  const [face,back,pass]=bare?[0xffffff,0xffffff,0]:palette[season]
  const upper=new Color(face)
  const ratio=swatch=>{
    const c=new Color(swatch)
    return [c.r/upper.r,c.g/upper.g,c.b/upper.b]
  }
  const reverse=ratio(back),through=ratio(pass).map(v=>v*translucency)
  // An explicit colour replaces the pigment, keeping the profile's finish.
  if(green!==undefined&&!bare)upper.setHex(green)
  const transmitted=upper.r*through[0]+upper.g*through[1]+upper.b*through[2]
  const total=upper.r+upper.g+upper.b+transmitted
  const surface={thickness:palette.microns*1e-6,roughness:.41,backRoughness:.84,
    translucency:total?transmitted/total:0,back:reverse,through}
  const energyScale=through.map((t,i)=>t+Math.max(1,reverse[i]))
  return {upper,surface,energyScale}
}

const V = Vector3
export function detailedForm(f){
  return ['oak','beech','birch','linden'].includes(f.profile)
}

// A thick parent can swallow an entire internode. Carry the first two
// stations out to its flank before placing buds, UVs or the collar.
function seatBoughs(nodes,step){
  const across=new V()
  for(const n of nodes){
    if(n.radius<.42*step||n.kids.length<2)continue
    let main=n.kids[0]
    for(const k of n.kids)if(nodes[k].radius>nodes[main].radius)main=k
    for(const k of n.kids){
      const b=nodes[k]
      if(k===main||b.radius<Math.max(.14*step,.18*n.radius)||!b.kids.length)continue
      across.copy(b.dir).addScaledVector(n.dir,-n.dir.dot(b.dir))
      const push=Math.min(.81*step,n.radius+1.42*b.radius-across.length()*step)
      if(push<=0)continue
      b.p.addScaledVector(across.normalize(),push)
      for(const j of b.kids)nodes[j].p.addScaledVector(across,.55*push)
    }
  }
  for(let i=1;i<nodes.length;i++){
    const n=nodes[i],parent=nodes[n.parent]
    n.dir.subVectors(n.p,parent.p).normalize()
    // Seating a fork can stretch an otherwise full run of four
    // internodes. Take the excess out of the free tip, keeping every
    // junction and the original bud sequence in place.
    if(!n.kids.length&&n.span>=3){
      let length=n.p.distanceTo(parent.p)
      for(let p=parent;p.parent>=0&&p.kids.length===1;p=nodes[p.parent])
        length+=p.p.distanceTo(nodes[p.parent].p)
      if(length>4*step)n.p.addScaledVector(n.dir,-Math.min(length-4*step,.45*step))
    }
  }
}
// A scaffold can travel through empty space before it finds light.
// Break dormant buds along long runs, then size each section for both
// its terminal load and the longest lever downstream of its insertion.
function support(nodes,form,h){
  const step=form.step,leader=Math.ceil(form.leader/step)
  // Shed unsupported, shaded laterals below the live crown. Compact
  // once in growth order so both mesh builders see identical parents.
  const remap=new Int32Array(nodes.length)
  for(let i=nodes.length-1;i>leader;i--){
    const n=nodes[i]
    if(n.p.y<form.centre-form.crown[1]&&!n.kids.length&&n.radius<2*form.tip){
      const siblings=nodes[n.parent].kids
      siblings.splice(siblings.indexOf(i),1)
      n.shed=true
    }
  }
  let original=0
  for(let i=0;i<nodes.length;i++){
    const n=nodes[i]
    if(n.shed)continue
    remap[i]=original
    if(i)n.parent=remap[n.parent]
    nodes[original++]=n
  }
  nodes.length=original
  for(const n of nodes)n.kids=n.kids.map(k=>remap[k])
  for(let i=form.firstFork+1;i<original;i++){
    const n=nodes[i],parent=nodes[n.parent]
    n.span=parent.kids.length===1?(parent.span??0)+1:1
    const low=(n.p.y<h*.32||form.candles)&&!form.drop
    if(n.span<(low||form.mantle?2:3)||n.kids.length!==1)continue
    const next=nodes[n.kids[0]]
    if(!next.kids.length)continue
    const side=i%2?1:-1
    const lift=form.tiers?.21+.31*Math.sin(i*2.35)+.55*n.p.y/h:low?1.18:.42-(form.drop??0)*.35
    const dir=new V(-side*n.dir.z,lift,side*n.dir.x)
    dir.addScaledVector(n.dir,.36).normalize()
    const p=n.p.clone().addScaledVector(dir,step*(low?1.9:1.35))
    n.kids.push(nodes.push({parent:i,p,dir,kids:[],spent:n.spent,lateral:low})-1)
  }
  // Each living tip receives an equal share of the leaf cohorts.
  const pipe=new Float64Array(nodes.length)
  for(let i=nodes.length-1;i>=0;i--){
    const n=nodes[i]
    for(const k of n.kids)pipe[i]+=pipe[k]*1.02
    if(!n.kids.length)pipe[i]=n.spent?.18:1
  }
  const base=h*form.girth
  for(let i=nodes.length-1;i>=0;i--)carry(nodes,i,form,base*(pipe[i]/pipe[0])**(1/2.3))
}

// A second flush divides the same leaf cohorts. Keep existing wood
// and increase its radius only where the longer lever requires it.
function carry(nodes,i,form,flow){
  const n=nodes[i]
  n.reach=0
  for(const k of n.kids)n.reach=Math.max(n.reach,nodes[k].reach)
  if(i)n.reach+=n.p.distanceTo(nodes[n.parent].p)
  const lever=i>form.firstFork?n.reach*(n.lateral&&!n.kids.length?.044:form.drop?.013:.0145):0
  n.radius=flow===undefined?Math.max(n.radius,lever):Math.hypot(flow,lever)
  for(const k of n.kids)n.radius=Math.max(n.radius,nodes[k].radius*1.002)
}

function framework(f,h,r,shape,wind,neighbours,seed,supplied) {
  const clipped=shape==='clipped', poll=shape==='pollard'
  // One history per tree. Consume the same stream for every season.
  const trained=f.lift>=.22*h
  const history=shape==='natural'&&!trained?f.history:-1
  const customLeader=supplied('leader'),customFloor=supplied('floor')
  let fork=(f.floor??.18)*(history===1&&!customFloor ? .59:1)
  // Leave room for scaffold joints on a short leader. Explicit clear
  // stem requirements still set the minimum height of the first fork.
  if(customLeader&&!customFloor)fork=Math.min(fork,f.leader-.12)
  const floor=poll?.52:Math.max(fork,f.lift/h)
  const width=h*(poll?.29:clipped?.26:f.spread), centre=h*(poll?.76:(1+floor)*.5)
  const depth=h*(poll?.21:(1-floor)*.49), lean=r.range(-.08,.08)*(trained?.25:1)
  const azimuth=r()*tau,openness=r.range(.04,.31)
  const sign=Math.cos(azimuth)<0?-1:1
  // A lost lateral may be anywhere on the crown. Give it a bearing,
  // height and extent independent of the draw that chose the history.
  const wedge=(history===0||history===2)&&(f.profile==='oak'||f.profile==='linden')
  const scar=stream(seed+(f.profile==='oak'?7123:1493))
  const gap=wedge?scar()*tau:azimuth
  const dx=wedge?Math.cos(gap):sign,dz=wedge?Math.sin(gap):0
  const notchY=wedge?scar.range(-.38,.2):-.1
  const notchWidth=wedge?scar.range(8,21):13,loss=wedge?scar.range(.39,.75):f.drop?.18:.88
  const split=history===1,broken=history===3,slender=history===0
  const leader=customLeader?f.leader:slender?.68:broken?.32:f.leader
  const form={...f, crown:[width,depth,width], centre, trunk:h*.21,
    leader:h*(poll?.52:Math.max(leader,floor+.12)), step:h*.028, reach:h*.14, kill:h*.043,
    firstFork:poll?17:Math.max(2,Math.round(floor/.028)), scaffoldRise:poll?2.3:f.scaffoldRise, points:1550, up:poll?.23:f.rise, tip:.012,
    scaffold(dir,i){
      if(split&&i>=7)dir.set(i===7?-.65:.65,1,dir.z*.2).normalize()
    },
    target(u,lump) {
      const t=centre+depth*u.y*(u.y<0?.91:1)
      const w=width*(clipped?1/Math.max(.7,Math.abs(u.x),Math.abs(u.z),Math.abs(u.y)):lump*(1-.18*u.y))
      const gapScale=1-(f.drop?.45:1)*openness*Math.pow(Math.max(0,Math.cos(Math.atan2(u.z,u.x)-gap)),8)
      const p=new V(u.x*w*gapScale,t,u.z*w*gapScale)
      if(history>=0){
        const side=u.x*dx+u.z*dz,top=(u.y+1)*.5
        // A missing lateral wedge, a leader lost above the scaffold,
        // two competing leaders or a narrow dominant axis.
        p.x*=slender?.61:split?.9:1
        if(slender)p.z*=.78
        if(broken){
          p.y-=depth*Math.max(0,u.y)*(.63-.39*side)
          p.x+=sign*width*top*.34
        }else if(split){
          p.x+=Math.tanh(u.x*8)*width*top*.27
          p.y-=depth*.56*Math.exp(-32*u.x*u.x)*top
        }else if(history===4){
          p.x+=sign*width*(.72*top-.4*side)
          p.y-=depth*.46*Math.max(0,-side)
        }else{
          const notch=loss*Math.exp(-((u.y-notchY)**2)*notchWidth)*Math.max(0,side)
          if(wedge){
            const cut=(p.x*dx+p.z*dz)*notch
            p.x-=dx*cut;p.z-=dz*cut
          }else p.x*=1-notch
          p.y+=depth*.24*side
        }
      }
      if(clipped)p.y=centre+depth*Math.max(-1,Math.min(1,u.y*1.35))
      for(const [x,z,radius] of neighbours){
        const d=Math.hypot(p.x-x,p.z-z)||.001, overlap=Math.max(0,radius-d)
        p.x+=(p.x-x)*overlap/d;p.z+=(p.z-z)*overlap/d
      }
      return p.addScaledVector(new V(wind[0]+lean,0,wind[1]),t*t/h)
    }}
  // Guide the extension before competing for the next light target.
  // Bending an entire chain afterwards would lift the crown past its
  // intended height and pull shoots out of neighbouring foliage.
  if(f.tiers&&shape==='natural'){
    const bough=beechBoughs(seed,form),scaffold=form.scaffold
    form.scaffold=(dir,i)=>{
      const plan=bough(dir,i)
      scaffold(dir,i)
      return plan
    }
  }
  if(f.tiers)form.guide=(dir,parent,plan,t)=>{
    if(plan)return guideBough(dir,plan,t)
    dir.addScaledVector(parent.dir,.25)
    const outward=new V(parent.p.x,0,parent.p.z).normalize()
    const radial=dir.dot(outward)
    if(radial<-.12)dir.addScaledVector(outward,-.12-radial)
    const edge=Math.min(1,Math.hypot(parent.p.x,parent.p.z)/width)
    const sag=parent.p.y>h*floor+.5*form.step?edge*(1-parent.p.y/h):0
    dir.y=Math.max(.095-.58*sag,dir.y)
    dir.normalize()
  }
  const nodes=skeleton(form,r,h*f.girth*.69), tips=[]
  const raised=nodes[0].p.y>-.1
  if(trained){
    // Training favours a vertical stem. Translate each section of the
    // scaffold with its parent and retain the original wind bias above.
    const delta=nodes[form.firstFork].p.clone().setY(0).multiplyScalar(-.79)
    for(const [i,n] of nodes.entries()){
      n.p.addScaledVector(delta,Math.min(1,i/form.firstFork))
      if(i)n.dir.subVectors(n.p,nodes[n.parent].p).normalize()
    }
  }
  if(f.strand){
    for(let i=form.firstFork+1;i<nodes.length;i++){
      const n=nodes[i]
      if(n.dir.y<.08){
        n.dir.y=.06+.31*Math.abs(n.dir.y)
        n.dir.normalize()
      }
      n.p.copy(nodes[n.parent].p).addScaledVector(n.dir,form.step)
    }
  }
  if(broken){
    // Leave the snapped axis and its laterals as bare wood.
    const tip=nodes[Math.ceil(form.leader/form.step)]
    tip.spent=true
    for(const n of nodes)if(nodes[n.parent]?.spent)n.spent=true
  }
  const detailed=detailedForm(f)
  support(nodes,form,h)
  if(detailed)seatBoughs(nodes,form.step)
  if(poll){
    // Repeated cutting leaves a swollen head under the new rods.
    for(let i=16;i<=19;i++)nodes[i].radius*=i===17||i===18?1.52:1.16
  }
  // Retain attachment sites along living limbs before adding roots
  // and dead wood. Young pendulous shoots grow behind the tip too.
  const bearers=nodes.filter((n,i)=>i>form.firstFork&&!n.spent&&
    n.p.y>h*floor&&n.radius<h*f.girth*.43)
  function extend(parent,dir,length,radius){
    const p=nodes[parent].p.clone().addScaledVector(dir,length)
    return nodes.push({parent,p,dir,radius,kids:[]})-1
  }
  // Light entering the old gap releases terminal buds on both sides.
  // Grow on from the existing axes in two staggered groups. Retain the
  // bud order, the parent scaffold and the random stream for the foot.
  const release=(slender||history===2)&&(f.profile==='beech'||f.profile==='linden')
  const shift=scar.range(-.085,.085),slope=scar.range(-.18,.18)
  function flush(index,bud){
    const n=nodes[index]
    if(n.dir.x*dx+n.dir.z*dz<-.21)return n
    const x=(n.p.x*dx+n.p.z*dz)/width,z=(n.p.z*dx-n.p.x*dz)/width
    const side=z<shift?-1:1,across=z-shift-side*.24
    const y=(n.p.y-centre)/depth-notchY-.15-side*slope
    const radius=(y/.36)**2+(across/.46)**2
    if(x<.16||radius>=1)return n
    const reach=(.41+.38*Math.sqrt(1-radius))*(slender?.73:1)*scar.range(.53,1.07)
    const length=Math.min(loss*.54,reach-x)*width
    const steps=Math.round(length/form.step),rise=scar.range(-.34,.38)
    if(steps<=0)return n
    const shoots=[]
    let at=index
    for(let j=0;j<steps;j++){
      const turn=.28*Math.sin(1.7*j+bud)-.79*across
      const d=new V(dx-turn*dz,rise-.42*y+.24*Math.cos(bud+2*j),dz+turn*dx)
        .addScaledVector(nodes[at].dir,.65).normalize()
      const p=nodes[at].p
      if(neighbours.some(([x,z,r])=>Math.hypot(p.x+form.step*d.x-x,p.z+form.step*d.z-z)<r))break
      const next=extend(at,d,form.step,n.radius*(1-.59*(j+1)/steps))
      nodes[at].kids.push(next)
      // Short side shoots alternate along the new length, starting
      // at the old terminal. Keep the youngest leaves on the apex.
      if(j%3===0){
        const sign=(j+bud)%2?1:-1
        const axis=new V(-sign*d.z,.31+.24*Math.sin(index+j),sign*d.x).addScaledVector(d,.35).normalize()
        const k=extend(at,axis,.89*form.step,nodes[next].radius*.62)
        nodes[at].kids.push(k)
        carry(nodes,k,form)
        shoots.push(nodes[k])
      }
      at=next
    }
    if(at!==index){
      nodes[at].flush=shoots
      for(let k=at;k>=0;k=nodes[k].parent)carry(nodes,k,form)
    }
    return nodes[at]
  }
  for(let i=0,end=nodes.length;i<end;i++){
    const n=nodes[i]
    if(n.spent||n.kids.length)continue
    if(f.mantle||n.p.y>h*(floor-.045)&&(!poll||n.p.y>h*.54))tips.push(release?flush(i,tips.length):n)
  }
  const draw=f.rootOffsets?0:r()
  const roots=f.rootOffsets?.length??Math.floor(detailed?3+draw*3:4+draw*4),phase=r()*tau
  const guides=f.rootOffsets?.length??Math.floor(4+draw*4)
  const foot=nodes[1].p,base=h*f.girth
  nodes[0].p.y=-base*.7
  foot.y=base*.69
  if(raised||detailed)for(const i of [1,2])nodes[i].dir.subVectors(nodes[i].p,nodes[i-1].p).normalize()
  f.buttresses=[]
  const side=Math.sin(3*phase)<0?-1:1
  for(let i=0;i<guides;i++){
    const gap=tau/roots
    // Two principal ribs share a narrower or wider bay. Preserve that
    // difference even when the middle mesh samples only a few angles.
    const bay=(roots===3?.145:.12)*side
    const shift=i===0?bay:i===1?-bay:.079*Math.sin(phase+i*3.89)
    const a=phase+gap*(i+shift+r.range(-.044,.044))
    const length=base*r.range(3.32,4.59),offset=f.rootOffsets?.[i]??0
    const bend=r.range(-.48,.48)
    const shoulder=i===0?r.range(1.11,1.2):i===1?r.range(.6,.78):
      roots===3?r.range(.72,.93):r.range(.71,1.14)
    // Draw the full original layout so reducing the number of main
    // ridges cannot reseed the twigs or spent shoots.
    const burial=r(),depth=i===0?.047+.021*burial:.079+.326*((burial+i*.42)%1)
    const turn=a-(bend<0?-1:1)*r.range(.66,1.08)
    const steps=[r.range(.112,.182),r.range(.112,.182),r.range(.112,.182)]
    if(i>=roots)continue
    let at=1
    for(const [t,y,w] of [[.42,.12*shoulder-.68*depth,.56],[.57,-depth,.435],[.74,-.39,.365],[1,-.28,.17]]){
      const theta=a+bend*Math.sin((t-.42)*3.95)*.69
      const target=new V(foot.x+Math.cos(theta)*length*t,base*y+offset*t,foot.z+Math.sin(theta)*length*t)
      const d=target.sub(nodes[at].p)
      const distance=d.length()
      at=extend(at,d.normalize(),distance,w*base)
      nodes[at].root=true
    }
    let t=.57,from=at-2
    const fork=nodes[from].p
    for(let j=0;j<3;j++){
      const step=length*steps[j]*(i===0?1.26:1),angle=turn+.44*j*bend
      t+=step/length
      const y=offset*t-base*(.017+.95*depth+.174*j)
      const d=new V(step*Math.cos(angle),y-nodes[from].p.y,step*Math.sin(angle))
      const distance=d.length()
      from=extend(from,d.normalize(),distance,base*(.297-.052*j))
      nodes[from].rootBranch=true
    }
    // Carry the lateral's direction and reach into the continuous foot.
    const tip=nodes[from].p,dx=tip.x-fork.x,dz=tip.z-fork.z
    const split=Math.atan2(dz*Math.cos(a)-dx*Math.sin(a),dx*Math.cos(a)+dz*Math.sin(a))
    f.buttresses.push({a,shoulder,length,offset,bend,burial,split,spread:Math.hypot(dx,dz)/length})
  }
  const weathered=stream(seed+911),maturity=Math.min(1,f.age/85)
  let snags=0
  nodes.slice(0,350).forEach((n,i)=>{
    if(n.p.y<h*.22||r()>.19)return
    const d=new V(r()-.5,-r()*.5,r()-.5).normalize()
    if(detailed){
      if(n.root||n.rootBranch||!n.kids.length||n.radius<.084*base||weathered()>.23+.58*maturity)return
      const snag=snags<Math.round(5*maturity)&&n.radius>.22*base&&weathered()<.32
      const radius=Math.min(.35*n.radius,base*weathered.range(.045,.088))*(snag?1.56:1)
      const length=n.radius+form.step*weathered.range(.34,1.08)
      d.y=weathered.range(-.39,.38)
      d.addScaledVector(n.dir,.38).normalize()
      const fork=extend(i,d,length,radius)
      nodes[fork].spent=nodes[fork].dead=true
      if(snag){
        nodes[fork].snag=true;snags++
      }else for(const side of [-1,1]){
        const axis=d.clone().add(new V(-d.z*side*.54,weathered.range(-.48,.29),d.x*side*.54)).normalize()
        const k=extend(fork,axis,length*weathered.range(.34,.95),radius*.24)
        nodes[k].spent=nodes[k].dead=true
      }
      return
    }
    const fork=extend(i,d,.46,.017)
    extend(fork,d,.32,.003)
    extend(fork,d.clone().add(new V(.3,.4,0)).normalize(),.19,.002)
  })
  // Fit the first limb above the flared section. Lift only after
  // selecting buds and dead wood, preserving their seeded identities.
  const forkHeight=nodes[form.firstFork].p.y
  const lift=Math.min(.25*h,5.32*base)-forkHeight
  if(detailed&&lift>0)for(let i=2;i<nodes.length;i++){
    const n=nodes[i]
    if(n.root||n.rootBranch)continue
    const t=i<form.firstFork?i/form.firstFork:Math.min(1,Math.max(0,(.72*h-n.p.y)/(.72*h-forkHeight)))
    n.p.y+=lift*t
    n.dir.subVectors(n.p,nodes[n.parent].p).normalize()
  }
  const shoots=stemBase(f,nodes,seed)
  const open=!trained&&!neighbours.length&&!supplied('scaffoldRise')
  return {nodes,tips,bearers,centre,width,depth,shoots,leader:open?Math.ceil(form.leader/form.step):0}
}

// Centre stations stay uniformly spaced. On a linden the margin
// doubles back around the petiole, then rejoins the axis at the tip.
export function edgeStation(f,t){
  return f.profile==='linden'?t-.374*Math.min(1,7*t)*(1-t)**3:t
}

// The projection must use the length of the same hanging shoot.
export const strandLength=(f,variant)=>f.strand*(.32+.68*variant/7)

// Successive leaves alternate around a short final run of internodes.
// A second, softer flush comes out together on one lateral.
const flushSize=[5,7,6,6,8,5,7,6]

function spray(f,r,season,variant){
  const detailed=detailedForm(f)
  const position=[],color=[],index=[],blades=[],wood=new Color(detailed?0x715438:f.drop?0x6a5436:f.bark), fingers=f.fingers??1
  const stalk=detailed?new Color(season==='autumn'?0x9a6636:0x788137):wood
  function vertex(p,c){
    position.push(...p.toArray());color.push(...c.toArray())
    return position.length/3-1
  }
  function rod(a,b,w,bark=wood){
    const x=new V().subVectors(b,a).normalize(),z=new V(0,0,1).cross(x).normalize()
    // Seat both ends inside the adjoining wood or blade.
    a=a.clone().addScaledVector(x,-w)
    b=b.clone().addScaledVector(x,w)
    x.cross(z)
    const start=position.length/3
    if(f.summerOak&&bark===wood)oakShootColour(w,wood)
    for(let i=0;i<3;i++){
      const d=x.clone().multiplyScalar(Math.cos(i*tau/3)).addScaledVector(z,Math.sin(i*tau/3))
      const j=vertex(a.clone().addScaledVector(d,w),bark), k=start+2*((i+1)%3)
      vertex(b.clone().addScaledVector(d,w*.66),bark)
      index.push(j,k,k+1,j,k+1,j+1)
    }
  }
  // Every internode ends at a bud. The same ordered segments supply
  // winter ribbons, woody cylinders and the summer petiole pivots.
  const paired=f.fingers>1,axis=[new V()],buds=[]
  const vigour=Math.min(1,55/f.age),phase=r()*tau
  const variation=stream(Math.floor(phase*1e8))
  const sag=(f.drop??0)*.32+(1-vigour)*.15
  const flush=f.summerOak
  const flushAngle=phase+Math.PI*.61
  if(f.strand){
    // Alternating buds on one slender whip. The initial deflection
    // decays as the shoot turns under its own weight.
    const length=strandLength(f,variant)
    for(let i=0;i<32;i++){
      const t=i/32,a=phase+i*2.52
      const step=length*(1.3-.6*t)/32
      const bend=(.46+.18*variant)*Math.exp(-(3+variant%4)*t)+.19*Math.sin(t*8+phase)
      const dir=new V(bend+.12*Math.cos(a),1,.16*Math.sin(a)).normalize()
      const next=axis[i].clone().addScaledVector(dir,step)
      rod(axis[i],next,.0036-.0026*t)
      axis.push(next)
      buds.push([next,a])
    }
    // Small forks turn down independently on either side of the whip.
    for(let arm=0;arm<3;arm++){
      let p=axis[4+arm*7]
      for(let j=0;j<6;j++){
        const d=new V((arm%2?1:-1)*(.87-.12*j),.65+.1*j,.21*Math.cos(phase+j))
        const next=p.clone().addScaledVector(d,length*(.054-.004*j))
        rod(p,next,.002-.00024*j)
        p=next
      }
    }
  }else{
    for(let i=0;i<6;i++){
      const a=phase+i*(paired?Math.PI/2:2.55)
      const step=(.177-.012*i)*(flush?(.96+.128*Math.cos(phase+i*.87))*(i>=4?.34:1):1)
      const fall=f.tiers?.012*i*i/5:0
      const next=axis[i].clone()
      if(flush){
        const curve=.34*Math.sin(phase+1.06*i)
        next.add(new V(.061*Math.cos(a)+curve*Math.cos(flushAngle),1,.084*Math.sin(a)+curve*Math.sin(flushAngle)).setLength(step))
      }else next.add(new V(.024*Math.cos(a)+sag*i*.021+(f.drop??0)*.018*i,step,.025*Math.sin(a)+fall))
      rod(axis[i],next,.0065-i*.00081)
      axis.push(next)
    }
    for(let arm=0;arm<(f.arms??4);arm++){
      const a=f.tiers?Math.PI*(arm%2)+.32*Math.sin(phase+arm*2.4):
        phase+(paired?(arm%2)*Math.PI+Math.floor(arm/2)*Math.PI/2:arm*2.52+(f.arms?r.range(-.39,.39):0))
      let p=axis[paired?2+2*Math.floor(arm/2):flush&&arm===3?6:arm+1]
      const count=paired?4:8
      const group=flushSize[(variant+arm*3)%8],first=count-group
      const extension=.526-.022*arm+.101*Math.sin(phase+arm*1.95)
      const tuft=.11+.027*Math.cos(phase+arm)
      const second=flush&&arm===(variant&3)&&variant!==5
      for(let i=0;i<count;i++){
        const offset=i%2?-.22:.22,drift=r.range(-.17,.17)
        const bend=flush?a+.37*Math.sin(arm+phase+i*.61)+(offset+drift)*.27:a+offset+drift
        // The last flush crowds shorter internodes around a terminal bud.
        const step=1.32-.64*i/(count-1)
        let length=(.68-.038*arm)*step/count
        if(flush)length=i<=first?(extension-tuft)/(first+1):
          tuft*(1+.86*(.5-(i-first-1)/(group-2)))/(group-1)
        const pitch=flush?.83+.39*Math.cos(phase+1.64*arm)+.54*i/count:.39+vigour*.4+(.76-sag)*i/count
        const dir=new V(Math.cos(bend),pitch,
          Math.sin(bend)+(f.tiers?.65*i/count-.24:0)).normalize()
        const next=p.clone().addScaledVector(dir,length)
        rod(p,next,.004-.0027*i/count)
        const spiral=flush&&i>=first?(i-first)*2.41+.56*arm+phase:(i%2?1:-1)*1.12
        const az=a+(paired?i*Math.PI/2:spiral)+r.range(-.22,.22)
        buds.push([next,az,second&&i>=first])
        if(paired)buds.push([next,az+Math.PI])
        p=next
      }
    }
  }
  const armIndices=index.length,petioles=[]
  if(season!=='winter')for(const [p,a,second] of buds){
    let L=r.range(f.leaf[0],f.leaf[1])*(season==='spring'?.78:1)
    if(flush&&f.leaf===presets.oak.leaf){
      const size=blades.length%8
      L*=(size===7?.69:size===6?.92:1.19)*(second?.91:1)
    }
    const stalkLength=fingers>1?.58:f.profile==='linden'?.4:f.tiers?.15:flush?.056+.028*variation():f.mantle?.13:.24
    const stalkDir=f.tiers?new V(Math.cos(a),.36+Math.sin(a),-.13):new V(Math.cos(a),.3,Math.sin(a))
    const origin=p.clone().addScaledVector(stalkDir,L*stalkLength)
    rod(p,origin,detailed?.00105:.00155,stalk)
    petioles.push(...index.splice(-18))
    const c=new Color(r()<.012?0xd4b63f:0xffffff).multiplyScalar(r.range(.76,1.19))
    if(flush){
      const young=second?.68+.32*(blades.length%8)/7:0
      const gold=variation()<.028
      c.setRGB(gold?2.45:.88+.79*young,gold?.91:.96+.41*young,gold?.39:.90-.33*young)
        .multiplyScalar(variation.range(.81,1.18))
    }
    if(detailed){
      c.r*=variation.range(.89,1.16)
      c.b*=variation.range(.84,1.13)
    }
    for(let j=0;j<fingers;j++){
      const angle=a+(j-(fingers-1)/2)*.61
      const pitch=r.range(-.36,.74)
      const d=(f.tiers?new V(Math.cos(angle),.47+Math.sin(angle),-.64*pitch):
        new V(Math.cos(angle),pitch,Math.sin(angle))).normalize()
      const x=f.tiers?new V(-d.y,d.x,0).normalize():new V(-Math.sin(angle),0,Math.cos(angle))
      const up=x.clone().cross(d)
      const curl=detailed?variation.range(.21,.56):.38
      const fold=detailed?variation.range(.105,.32):.22
      const twist=detailed?variation.range(-.32,.32):0
      const bias=detailed?variation.range(-.085,.085):0
      const arc=flush?variation.range(-.048,.048):0
      const soft=f.profile==='linden'||f.profile==='birch'
      const breadth=soft?1+.076*Math.sin(phase+2.7*angle+pitch):1
      let last
      for(let k=0;k<f.outline.length;k++){
        const t=k/(f.outline.length-1)
        if(k===Math.floor(f.outline.length/2))blades.push(position.length/3)
        const m=origin.clone().addScaledVector(d,L*t).addScaledVector(up,L*t*(curl*(1-t)-.14))
          .addScaledVector(x,L*bias*t*(1-t))
        if(flush)m.addScaledVector(x,L*arc*Math.sin(Math.PI*t)*(.4+t))
        const b=vertex(m,c)
        for(const s of [-1,1]){
          const wave=f.tiers?.047*Math.cos(13*Math.PI*t+phase+s):0
          const nick=r()
          const w=f.outline[k]*f.leaf[2]*L*.5*breadth*(soft?.988+.024*nick:nick<.006?.68:1)*(1+s*bias+wave)
          const e=t+(edgeStation(f,t)-t)*(1+2*s*bias)+(soft?.38*s*bias*Math.sin(Math.PI*t):0)
          const margin=m.clone().addScaledVector(x,s*w).addScaledVector(d,L*(e-t))
          const arch=L*(e-t)*(curl*(1-e-t)-.14)
          const edge=vertex(margin.addScaledVector(up,arch+w*(fold+s*twist*e+wave)*(soft?.78:1)),c)
          if(k){
            const prev=last+(s<0?1:2)
            if(k>1)index.push(...(s>0?[last,prev,b]:[last,b,prev]))
            if(t<1)index.push(...(s>0?[prev,edge,b]:[prev,b,edge]))
          }
        }
        last=b
      }
    }
  }
  index.splice(armIndices,0,...petioles)
  return {position,color,index,woodIndices:armIndices+petioles.length,blades}
}

export function growMatureTree(kind='linden',{seed=1,age=70,height=18*Math.sqrt(age/70),season='summer',shape='natural',wind=[0,0],neighbours=[],rootOffsets,moss=1,lift=0,form={},translucency=1}={}){
  unit(translucency,'translucency')
  const history=stream(seed)
  history() // independent of the first draw used for lean
  const registered=matureForms[kind],profile=form.profile??registered?.profile
  const base=presets[registered?.profile]
  const supplied=key=>form[key]!==undefined||registered?.[key]!==base?.[key]
  if(profile!==undefined&&!foliage[profile]?.microns)throw new RangeError('Unknown mature profile')
  const f={history:Math.floor(5*history()),...registered,...form,profile,height,age,moss:Number(moss),rootOffsets,lift}, r=stream(seed)
  f.grainPhase=stream(seed+3191)()*27
  if(!(lift>=0&&lift<=height*.44&&f.moss>=0&&f.moss<=1)||rootOffsets&&(
    rootOffsets.length<3||rootOffsets.length>8||!rootOffsets.every(Number.isFinite)))throw new RangeError('Check root offsets, moss and crown lift')
  if(!['natural','pollard','clipped'].includes(shape)||!['spring','summer','autumn','winter'].includes(season))
    throw new RangeError('Unknown shape or season')
  if(!(height>0&&Number.isFinite(height)&&age>0&&Number.isFinite(age)))throw new RangeError('Check height and age')
  if(![f.spread,f.girth,f.leader,f.rise,f.crook,...(f.leaf??[]),...wind].every(Number.isFinite)
    ||!Number.isInteger(f.fingers??1)||(f.fingers??1)<1)throw new RangeError('Invalid mature form')
  if(!(f.spread>0&&f.girth>0&&f.leaf?.[1]>0&&f.leader>=.21&&f.outline?.length>=3))
    throw new RangeError('Incomplete mature form')
  const tuple=(a,n)=>Array.isArray(a)&&a.length===n&&Array.from(a).every(Number.isFinite)
  if(!Number.isFinite(seed)||!tuple(wind,2)||!Array.isArray(neighbours)||
    !neighbours.every(a=>tuple(a,3)&&a[2]>=0)||!tuple(f.leaf,3)||f.leaf.some(v=>v<=0)||f.leaf[0]>f.leaf[1]||
    !Array.from(f.outline).every(v=>Number.isFinite(v)&&v>=0)||
    ![f.green,f.bark,f.floor??0,f.drop??0,f.scaffoldRise??0,f.relief??0,f.tiers??0,f.strand??0,lift].every(Number.isFinite)||
    ![f.coverage??1,f.mass??1,f.cluster??1,f.layers??1].every(v=>Number.isFinite(v)&&v>0)||
    ![f.middleTint,f.farTint].every(a=>a===undefined||tuple(a,3))||
    (f.strand!==undefined&&(f.strand<.35||f.strand>3))||f.tiers<0||f.tiers>1||
    f.floor<0||f.floor>=1||f.leader>1)throw new RangeError('Invalid growth parameters')
  const custom=supplied('green')||profile===undefined
  const {upper,surface,energyScale}=leafMaterial(profile,season,custom?f.green:undefined,translucency)
  f.summerOak=kind==='oak'&&profile==='oak'&&season==='summer'&&f.mantle&&
    !f.strand&&!f.arms&&!f.tiers&&!(f.fingers>1)&&!supplied('outline')
  f.dense=season==='summer'&&!custom&&profile!=='horseChestnut'
  f.girth*=Math.pow(age/70,.18)
  if(f.arms!==undefined&&(!Number.isInteger(f.arms)||f.arms<1||f.arms>6||f.fingers>1||f.strand))throw new RangeError("Invalid spray arms")
  f.plateTint=null
  if(f.skin==='plates'&&f.bark!==presets.plane.bark){
    const paint=new Color(f.bark),reference=new Color(presets.plane.bark)
    f.plateTint=new Color(paint.r/reference.r,paint.g/reference.g,paint.b/reference.b)
  }
  const frame=framework(f,height,r,shape,wind,neighbours,seed,supplied)
  const {nodes,tips,centre,width,depth}=frame
  if(!tips.length)throw new RangeError("No accessible buds in the crown")
  const twigs=Array.from({length:8},(_,i)=>spray(f,stream(seed+100+Math.floor(r()*1e6)),season,i))
  const instances=[], litter=[], count=Math.max(tips.length,Math.round(6950*(f.mass??1)*(height/18)**2*(width/(height*.34))**1.3*(.085/f.leaf[1])**1.35/(f.fingers??1)))
  const carriers=f.summerOak&&shape==='natural'?new Array(count):null
  const sites=frame.bearers,habit=stream(seed+842),tint=new Color()
  // On tall birches the last internodes can be longer than a whip.
  // Stagger the change of habit so emerging and pendant shoots overlap.
  const leaders=f.strand&&f.profile==='birch'&&season!=='winter'?stream(seed+5151):null
  const tall=Math.max(0,Math.min(1,(height-24)/10))
  const rising=leaders&&tall<1?new Uint8Array(count):null
  const interior=detailedForm(f)&&!f.strand&&!f.mantle?
    sites.filter(n=>n.kids.length&&n.p.lengthSq()-n.p.y*n.p.y<.26*width*width):[]
  for(let i=0;i<count;i++){
    const along=sites.length&&(f.strand||f.mantle&&i>=tips.length&&i%3!==0||f.candles&&i%3===1||f.tiers&&i%4===1)
    const inside=interior.length&&i>=tips.length&&i%43===6
    const site=inside?interior[i%interior.length]:along?sites[Math.floor((i*.61803398875%1)*sites.length)]:tips[i%tips.length]
    // Successive cohorts break bud along the terminal internode.
    const rank=Math.floor(i/tips.length),cohorts=Math.ceil(count/tips.length)
    const n=site.flush&&rank%3===1?site.flush[Math.floor(rank/3)%site.flush.length]:site
    const p=n.p.clone().lerp(nodes[n.parent].p,along||inside?(i+.5)*.41421356237%1:.84*rank/cohorts)
    const d=new V(r()-.5,r()-.48,r()-.5).addScaledVector(n.dir,.48)
    if(f.drop)d.multiplyScalar(.75)
    d.y+=.14*Math.min(1,55/age)-(f.drop??0)-.12*rank/cohorts
    let variant=i%8
    if(f.strand){
      // A light terminal shoot rises. Older, longer whips hang more
      // steeply, with independent variation even on the same limb.
      const top=(p.y-centre)/depth,shift=leaders?leaders.range(-.21,.21):0
      // Only tall trees need to turn the actual twigs. Shorter trees
      // keep their original twigs and stagger just the projected groups.
      if(rising)rising[i]=top+shift>.73
      variant=Math.floor(habit()*(top>.73?3:top>.54?6:8))
      const pitch=top>.73?habit.range(.12,1.19):
        Math.PI*.5+habit.range(.025,.96)+variant*.073
      d.y=Math.hypot(d.x,d.z)/Math.tan(pitch)
      if((top>.73)!==(top+tall*shift>.73))d.y=-d.y
    }else if(f.tiers){
      d.y=d.y*(1-f.tiers)+.06
    }else if(f.candles){
      d.y=Math.abs(d.y)+.17
    }
    const shoot=frame.shoots[i-tips.length]
    if(shoot){
      p.copy(shoot.p)
      d.copy(shoot.d)
    }
    d.normalize()
    const outside=Math.hypot(p.x/width,(p.y-centre)/depth,p.z/width)
    tint.copy(upper)
    const t=outside*.77+p.y/height*.35+r.range(-.19,.19)
    if(season==='summer'&&!custom&&!f.candles){
      // Older interior leaves retain more blue. New growth occurs in
      // small, warmer groups at the bright edge of the crown.
      const sun=Math.min(1,Math.max(0,(t-.28)*1.32))
      const flush=sun*Math.max(0,Math.sin(p.x*3.1+p.y*2.7)*Math.cos(p.z*3.4)-.37)*1.58
      tint.r*=.86+.25*sun+.52*flush
      tint.g*=.94+.12*sun+.24*flush
      tint.b*=.89-.18*sun-.19*flush
    }
    if(season==='autumn'&&!custom){
      const turn=Math.min(1,Math.max(0,1.35*(t-.49)+.17*Math.sin(1.7*p.x+2.3*p.z)))
      tint.r*=.81+.34*turn
      tint.g*=f.drop?1-.27*turn:1.11-.67*turn**3
      tint.b*=1.17-.43*turn
    }
    // Cap the sum on the brighter side without shifting the hue.
    const peak=Math.max(tint.r*energyScale[0],tint.g*energyScale[1],tint.b*energyScale[2])
    const exposure=(.58+.67*p.y/height)*r.range(.78,1.3)
    tint.multiplyScalar(peak*exposure>.99 ? .99/peak:exposure)
    if(carriers)carriers[i]=n
    instances.push([variant,p.x,p.y,p.z,Math.atan2(d.x,d.z),Math.acos(d.y),...tint.toArray()])
    if(i%12===0)litter.push({at:[p.x+d.x,0,p.z+d.z],kind,amount:season==='autumn'?90:season==='winter'?30:2})
  }
  // Sheltered pockets between adjacent buttresses, in local metres.
  const bole=carriers?oakBole(f,seed):f
  const pockets=bole.buttresses.map(({pocket:at})=>{
    litter.push({at,kind,amount:season==='autumn'?36:9})
    return {at,radius:height*f.girth*.82,amount:.045}
  })
  // Spring panicles stand vertically above exposed terminal buds.
  // Position them after the seasonal growth stream so the frame stays
  // identical through leaf fall.
  const flowers=[]
  if(f.candles&&season==='spring'){
    const flower=stream(seed+319)
    for(let i=0;i<tips.length;i++){
      const [id,x,y,z,yaw,pitch]=instances[i]
      // The sixth internode ends at the terminal bud. Use its actual
      // endpoint, including the tilt of the supporting shoot.
      const p=new V().fromArray(twigs[id].position,5*18+3)
        .applyEuler(new Euler(pitch,yaw,0,'YXZ')).add(new V(x,y,z))
      if(Math.hypot(p.x/width,(p.y-centre)/depth,p.z/width)<.6||flower()>.87)continue
      flowers.push({p,length:flower.range(.22,.34),turn:tau*flower()})
    }
  }
  const fruit=[]
  if(f.seedBalls&&season!=='spring'){
    const set=stream(seed+591)
    for(const n of tips){
      if(set()>.43)continue
      fruit.push({p:n.p,length:set.range(.12,.24),radius:set.range(.015,.021)})
    }
  }
  // Real-time groves never need to expand the high resolution skin.
  let wood
  function offlineWood(){
    if(wood)return wood
    const {points,normals,colors,faces}=treeSkin(nodes,f)
    wood={position:new Array(faces.length*3),color:new Array(faces.length*3),normal:new Array(faces.length*3)}
    faces.forEach((v,i)=>{
      points[v].toArray(wood.position,3*i)
      colors[v].toArray(wood.color,3*i)
      normals[v].toArray(wood.normal,3*i)
    })
    function ornament(p,n,c){
      wood.position.push(p.x,p.y,p.z)
      wood.normal.push(n.x,n.y,n.z)
      wood.color.push(c.r,c.g,c.b)
    }
    for(const flower of flowers)panicle(flower,4,ornament)
    for(const head of fruit)seedBall(head,8,ornament)
    return wood
  }
  const tree={kind,height,season,get wood(){return offlineWood()},twigs,instances,leafCount:season==='winter'?0:twigs[0].blades.length*count/(f.fingers??1),
    surface,
    ground:{pockets,mound:bole.stem.mound,earth:{at:[0,0,0],radius:height*f.girth*3,amount:.74},litter}}
  // Keep the JSON export independent of Three and the distance renderer.
  const basal=Math.min(frame.shoots.length,instances.length-tips.length)
  const clusterScale=(f.cluster??2.15)/(presets[profile]?.cluster??2.15)
  frames.set(tree,{nodes,woodForm:f,bole,tips,flowers,fruit,basal,seed,clusterScale,rising,carriers,instances,leader:frame.leader})
  return tree
}

export function leafyFrame(tree){
  const frame=frames.get(tree)
  if(!frame.carriers)return frame
  return frame.loaded??=summerCrown(tree,frame)
}

// Persistent spherical fruit heads on a thin stalk. One equatorial
// ring with radial normals keeps the silhouette small at tree scale.
export function seedBall({p,length,radius},sides,emit){
  const centre=p.clone().add(new V(0,-length,0)),brown=new Color(0x916437)
  const up=new V(0,1,0),down=new V(0,-1,0)
  const top=centre.clone().addScaledVector(up,radius),base=centre.clone().addScaledVector(down,radius)
  for(const axis of [new V(1,0,0),new V(0,0,1)]){
    const normal=axis.clone().cross(up)
    for(const [a,s] of [[p,1],[p,-1],[centre,1],[centre,1],[p,-1],[centre,-1]])
      emit(a.clone().addScaledVector(axis,s*.0016),normal,brown)
  }
  for(let i=0;i<sides;i++){
    const a=tau*i/sides,b=tau*(i+1)/sides
    const u=new V(Math.cos(a),0,Math.sin(a)),v=new V(Math.cos(b),0,Math.sin(b))
    const x=centre.clone().addScaledVector(u,radius),y=centre.clone().addScaledVector(v,radius)
    emit(x,u,brown);emit(top,up,brown);emit(y,v,brown)
    emit(x,u,brown);emit(y,v,brown);emit(base,down,brown)
  }
}

// Overlapping whorls narrow from the basal flowers to the terminal bud.
// The same triangles enter the offline export and the batched grove.
export function panicle({p,length,turn},whorls,emit){
  const n=new V(),c=new Color()
  for(let i=0;i<whorls;i++){
    const t=i/whorls,radius=length*(.215-.13*t)
    const apex=p.clone().setY(p.y+length*Math.min(1,t+1.6/whorls))
    const ring=[]
    for(let j=0;j<5;j++){
      const a=turn+j*tau/5+i*2.4
      ring.push(new V(p.x+radius*Math.cos(a),p.y+length*(t+.047*(j%2)),p.z+radius*Math.sin(a)))
    }
    for(let j=0;j<5;j++){
      const a=ring[j],b=ring[(j+1)%5]
      n.subVectors(a,p).setY(radius*.66).normalize()
      c.set(j===2?0xf9bd93:0xfff8de)
      emit(a,n,c);emit(apex,n,c);emit(b,n,c)
    }
  }
}

export const frames=new WeakMap()
