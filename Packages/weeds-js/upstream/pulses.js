import {namedProfiles} from './taxonomy.js'
// The pitch is the footprint of one visible shoot group, in local metres.
// Fine leaflets disappear before their rachis, the main crown and its fruit.
export function floweringCrop(label,height,rowSpacing,spacing,rootGap,flex,detail,mid,
  green,gold,bloomColor,spread,floor,leafLoad=.28,annual=true){
  return Object.freeze({label,height,rowSpacing,spacing,rootGap,flex,detail,mid,
    green,gold,bloomColor,spread,floor,leafLoad,thin:.042+.12*(1-floor),
    earth:0x493620,branched:true,blooms:true,annual,dormant:!annual})
}

export const pulseProfiles=namedProfiles({
  fieldBean:floweringCrop('Field bean',1.04,.38,.178,.073,.267,2.18,5.66,0x457649,0x997743,0xf7eed3,.49,.39),
  pea:floweringCrop('Field pea',.73,.28,.158,.059,.325,1.9,4.35,0x5c8d54,0xb49958,0xffedde,.64,.31),
  lentil:floweringCrop('Lentil',.402,.229,.131,.04,.392,1.2,3.81,0x628941,0xb79155,0xdedaff,.91,.26,.21),
  lupin:floweringCrop('Lupin',1.12,.372,.204,.082,.29,2.27,5.35,0x3e754b,0x968349,0x7358dc,.54,.35),
  alfalfa:floweringCrop('Alfalfa',.598,.245,.154,.046,.407,1.64,3.89,0x507845,0x9e8748,0x985ece,.78,.255,.28,false),
  sainfoin:floweringCrop('Sainfoin',.786,.259,.162,.051,.365,1.85,4.2,0x648846,0xb39352,0xff8296,.69,.293,.28,false),
  vetch:floweringCrop('Vetch',.64,.253,.146,.039,.384,1.71,4.06,0x487847,0x988049,0xb635af,.71,.26),
  crimsonClover:floweringCrop('Crimson clover',.496,.243,.153,.04,.403,1.54,3.83,0x568337,0xa48d4d,0xf12b40,.77,.27),
  soybean:floweringCrop('Soybean',.817,.392,.17,.073,.238,1.76,5.26,0x4c7934,0xb38b43,0xe3bffb,.53,.44)
})

const pi=Math.PI,turn=2*pi,golden=2.39996323

// Each small leaf has two continuous shoulders and a spine. The tip meets
// the spine at a single point, with no sliver faces at either extremity.
export function leaflet(b,h,base,angle,length,rise,width,mat,level,birth,
  {arch=.18,fullness=.48,roll=.17,steps=level?2:1,teeth=0,fold=.17,band}={}){
  const {vec,direction,across,step}=h
  const d=direction(angle),side=across(d)
  const lean=.067*Math.sin(3.2*angle+birth),twist=.26*Math.sin(angle*5.44+length)
  function point(t,s,shade,w=0,pigment=mat){
    const lift=Math.sin(pi*t),tilt=roll+twist*t
    const slope=rise/length+pi*arch*Math.cos(pi*t)
    const face=vec(-slope*d.x,1,-slope*d.z).normalize()
    const edge=side.clone().multiplyScalar(Math.cos(tilt)).addScaledVector(face,Math.sin(tilt))
    face.multiplyScalar(Math.cos(tilt)).addScaledVector(side,-Math.sin(tilt))
    const p=step(base,d,length*t,rise*t+length*arch*lift,lean*length*t*t)
    p.addScaledVector(edge,w*s).addScaledVector(face,-w*fold*Math.abs(s))
    const n=face.addScaledVector(edge,s*(fold+.12)).normalize()
    return b.point(p,n,pigment,t,s,shade,base,level,birth)
  }
  const root=point(0,0,.62),end=point(1,0,1.074)
  if(steps===0){
    const left=point(fullness,-1,.87,width*.5)
    const right=point(fullness,1,.92,width*.5)
    b.triangle(root,left,right,level)
    b.triangle(left,end,right,level)
    return
  }
  const ridge=point(.506,0,1.1)
  let prev
  for(let i=1;i<=steps;i++){
    const u=i/(steps+1),t=u+4*u*(1-u)*(fullness-.5)
    const w=width*.5*Math.pow(Math.sin(pi*u),.58)*(1+(i%2?teeth:-teeth))
    const shade=.755+.244*t
    const pigment=band&&i===steps-1?band:mat
    const left=point(t,-1,shade,w*(1+lean),pigment)
    point(t,1,shade*.973,w*(1-lean),pigment)
    b.triangle(prev??root,left,ridge,level)
    b.triangle(prev?prev+1:root,ridge,left+1,level)
    prev=left
  }
  b.triangle(prev,end,ridge,level)
  b.triangle(prev+1,ridge,end,level)
}

// Sample an exact point on a piecewise straight stem. Curved approximations
// must never leave a gap between a petiole and the edge of a stalk.
export function stemPoint(path,t){
  const f=t*(path.length-1),i=Math.min(path.length-2,Math.floor(f))
  return path[i].clone().lerp(path[i+1],f-i)
}

export function filament(b,base,end,width,mat,level,birth=-.2,tip=.64,hinge=base){
  const angle=Math.atan2(end.z-base.z,end.x-base.x)
  b.thread(base,end,width,angle+.5*pi,mat,level,birth,tip,hinge)
}

// A slim, closed spindle. Paired end points stay on the central axis,
// which can bow sideways. Used for pods, seed cases and tapered racemes.
export function spindle(b,h,base,tip,width,mat,level,birth,
  {sides=4,rings=1,bend=0,depth=.78,taper=0,beads=0,phase=0,joint=base,pod=false}={}){
  const {vec}=h
  const d=tip.clone().sub(base).normalize()
  const lateral=vec().crossVectors(d,Math.abs(d.y)>.95?vec(1,0,0):vec(0,1,0)).normalize()
  lateral.applyAxisAngle(d,phase)
  const across=vec().crossVectors(d,lateral)
  const root=b.point(base,d.clone().negate(),mat,0,0,.563,joint,level,birth)
  const end=b.point(tip,d,mat,1,0,1.08,joint,level,birth)
  for(let i=1;i<=rings;i++){
    // Close pods are widest over each seed. The two sutures continue
    // over the hollows, catching the light as a thin uninterrupted rim.
    const u=i/(rings+1),t=pod?.62*u+.19*(1-Math.cos(pi*u)):u,bow=Math.sin(t*pi)
    const hollow=pod?(i%2?0:beads)*Math.min(1,1.76*bow):i%2?0:beads
    const r=width*bow**(pod?.356:.43)*(1+taper*(.5-t))*(1-hollow)
    const p=base.clone().lerp(tip,t).addScaledVector(lateral,bend*bow)
    if(pod)p.addScaledVector(across,width*.19*Math.sin(2*t*pi+phase)*bow)
    let rim
    for(let j=0;j<sides;j++){
      const a=j*turn/sides,co=Math.cos(a),si=Math.sin(a)
      const seam=pod&&Math.abs(co)>.969
      const thickness=seam?r*(1.09+hollow*.84):r
      const v=p.clone().addScaledVector(lateral,co*thickness).addScaledVector(across,si*r*depth)
      const face=lateral.clone().multiplyScalar(co).addScaledVector(across,si/depth)
        .addScaledVector(d,(t-.5)*.84+(pod?.31*co*(2*t-1):0)).normalize()
      const shade=seam?(j?.86:1.302):pod?1.06-hollow*1.29:j?.96:1.16
      const k=b.point(v,face,mat,t,si,(.763+.31*t)*shade,joint,level,birth)
      if(!j)rim=k
    }
    for(let j=0;j<sides;j++){
      const a=rim+j,c=rim+(j+1)%sides
      if(i===1)b.triangle(root,c,a,level)
      else{
        b.triangle(a-sides,c-sides,a,level)
        b.triangle(a,c-sides,c,level)
      }
      if(i===rings)b.triangle(end,a,c,level)
    }
  }
}

const flowers={
  fieldBean:[0xfff9d9,0x391837,0xfef5cb],pea:[0xfffcf0,0xe89cd1,0xfffcf1],
  lentil:[0xe8edff,0x7972cb,0xdfd7ff],soybean:[0xeecaff,0x9b69b4,0xffefcf],
  lupin:[0x856afe,0x442eb4,0xf1edff],alfalfa:[0xb361e1,0x7538a5,0xeab7ff],
  sainfoin:[0xff93ad,0xbb2863,0xffefcf],vetch:[0xe344c4,0x782295,0xffabec],
  crimsonClover:[0xeb173e,0x950b3b,0xff8181]
}

function paints(h,kind,variant){
  const {paint}=h,{green,gold}=pulseProfiles[kind]
  const [flag,wing,keel]=flowers[kind]
  const deep=kind==='fieldBean'?0x392937:kind==='vetch'?0x47372e:0x987245
  const warm=kind==='sainfoin'||kind==='crimsonClover'
  return {
    stem:paint(green,gold,.38),
    leaf:paint(green,gold,.86,1),
    flush:paint(kind==='fieldBean'?0x729e70:0x7ba94f,0xb29953,.79,1),
    pod:paint(kind==='fieldBean'?0x60863c:kind==='pea'?0x8dbd37:kind==='lentil'?0xb0be54:0x93aa4b,deep,.34,4),
    flag:paint(flag,warm?0xdf7841:0xb9a1ae,.88,3),
    wing:paint(wing,kind==='fieldBean'?0x371829:0x9c5e65,.72,3),
    keel:paint(keel,0xc9a773,.91,3),
    tip:paint(kind==='lupin'?[0xd7d5ff,0xbbb9fc,0xd3c2ff][variant]:keel,0xffc492,.84,3)
  }
}

// The many tiny florets of a lupin share a folded lip. Open the banner
// above the two lower wings and shade their join at the throat.
function butterfly(b,h,p,a,r,m,level,birth){
  const front=h.direction(a),side=h.across(front)
  function point(x,y,z,mat,shade){
    const n=front.clone().multiplyScalar(.68).addScaledVector(side,x)
    n.y=.41-y*.24
    return b.point(h.step(p,front,r*z,r*y,r*x),n.normalize(),mat,(y+.2)*.75,x,shade,p,level,birth)
  }
  const k=point(0,0,0,m.flag,.57)
  point(-.683,.59,.62,m.wing,.93)
  point(-.36,1.073,.544,m.flag,1.21)
  point(.421,1.035,.492,m.flag,1.15)
  point(.731,.59,.61,m.wing,.92)
  for(let i=1;i<4;i++)b.triangle(k,k+i,k+i+1,level)
  const nose=point(0,.117,1.056,m.keel,1.046)
  for(const s of [-1,1]){
    const lip=point(.432*s,.608,.887,m.flag,1.06)
    b.triangle(k,lip,nose,level)
  }
}

// Each large blossom has two banner lobes, two wings and a projecting
// keel. The dark spots in the white bean wings are shaded into the folds.
const standard=[[-.69,.325,.28],[-.816,.683,.148],[-.656,1,-.068],[-.298,1.147,-.131],
  [.005,1.037,-.017],[.294,1.129,-.187],[.693,.934,-.023],[.79,.596,.116],[.573,.258,.321]]
const wing=[[.592,.365,.224],[.721,.283,.697],[.534,.093,1.091],[.296,-.207,.867],[.268,-.142,.403]]
const shortStandard=[standard[1],standard[3],standard[4],standard[5],standard[7]]
const shortWing=[wing[0],wing[2],wing[3]]
function blossom(b,h,p,a,r,m,level,birth,marked){
  const front=h.direction(a),side=h.across(front),lean=.176*Math.sin(a*1.417)
  function point(x,y,z,mat,shade,edge=0){
    const n=front.clone().multiplyScalar(.69-.511*z).addScaledVector(side,x+edge)
    n.y=.672+.11*x-.504*y
    const v=h.step(p,front,r*z,r*(y+lean*x),r*x)
    return b.point(v,n.normalize(),mat,(y+.33)*.676,x,shade,p,level,birth)
  }
  const root=point(0,0,0,m.flag,.48)
  function fold(contour,s,center,pigment){
    let prev=root
    for(const [x,y,z] of contour){
      const tip=point(s*x,y,z,pigment,.947+.121*y,s*x*.27)
      b.triangle(prev,tip,center,level)
      prev=tip
    }
    b.triangle(prev,root,center,level)
  }
  fold(level?standard:shortStandard,1,point(0,.55,.219,m.keel,.921),m.flag)
  const keel=point(0,-.121,1.233,m.keel,1.083)
  for(const s of [-1,1]){
    const spot=point(.561*s,.123,.697,m.wing,marked?.55:1.04,s)
    fold(level?wing:shortWing,s,spot,marked?m.flag:m.wing)
    const lip=point(.217*s,-.264,.923,m.keel,.991,s)
    b.triangle(root,lip,keel,level)
  }
}

// Only the first turn and the fork are needed to distinguish a climbing
// shoot. They fold into the leaf tip before the petiole disappears.
function tendril(b,h,p,a,r,m,level){
  const d=h.direction(a),from=h.step(p,d,r*.84,r*.37)
  const mark=b.mark()
  filament(b,p,from,r*.076,m,level)
  for(const s of [-1,1]){
    let prev=from
    const scale=s<0?.69:1
    for(let i=0;i<8;i++){
      const t=i/7,theta=t*turn*1.07
      const u=scale*r*(.195+.42*(1-t))
      const tip=h.step(from,d,u*Math.sin(theta)+r*.26,
        r*scale*(.86+t*.57)-u*Math.cos(theta),r*s*(.37+t*.15))
      filament(b,prev,tip,r*(.054-.022*t),m,level,.12,.87,from)
      prev=tip
    }
  }
  b.attach(mark,level,p)
}

const leaves={
  // petiole, leaflet length and width, leaflet pairs in each tier
  fieldBean:[.127,.133,.085,2,2,3],pea:[.117,.089,.075,1,2,2],
  lentil:[.105,.056,.032,3,3,4],sainfoin:[.165,.075,.038,3,3,5],
  vetch:[.125,.069,.036,2,3,4],soybean:[.104,.156,.118],
  alfalfa:[.084,.092,.056],crimsonClover:[.076,.084,.072],lupin:[.152,.149,.041]
}

function compound(b,h,kind,p,a,size,m,level,birth,coil=false){
  const [span,l,w,...pairs]=leaves[kind],d=h.direction(a)
  const mark=b.mark(),leaf=kind==='fieldBean'||kind==='pea'||kind==='soybean'
  const node=h.step(p,d,size*span*(kind==='lupin'?.84:1),size*span*(.237+.236*Math.sin(a)))
  const wide=kind==='pea'||kind==='fieldBean'
  const shoulder=leaf||level?1:1.174
  const length=l*size*shoulder,width=w*size*shoulder
  const stemRadius=Math.max(.00167,.018*span)
  b.stalk([p,node],[stemRadius,stemRadius*.66],m.stem,level)
  function blade(base,dir,ratio,up,tier=level){
    const mat=Math.sin(dir*7.52)>.67?m.flush:m.leaf
    const radial=leaf?.31:.23
    const slope=up-.22+radial*Math.sin(2.1*dir+a*.47)
    const rounded=kind==='alfalfa'||kind==='crimsonClover'
    const steps=tier===2&&kind==='lentil'?4:leaf?(tier===2?(kind==='pea'?4:5):tier&&kind!=='pea'?3:2):
      rounded?(tier===2?3:2):tier===2?2:tier||kind==='lupin'?1:0
    leaflet(b,h,base,dir,length*ratio,length*ratio*slope,width*ratio,mat,tier,birth,{
      arch:.173+.079*Math.sin(dir),fullness:kind==='soybean'?.441:kind==='lupin'?.557:.54,
      roll:.42*Math.sin(dir*3.1),steps,fold:.25,
      band:kind==='crimsonClover'&&tier?m.flush:null
    })
  }
  if(kind==='lupin'){
    const count=level===0?5:level===1?7:9
    for(let i=0;i<count;i++){
      const t=i/(count-1)-.5
      blade(node,a+4.94*t,1-.93*t*t,.24+.17*Math.cos(8*t+a))
    }
    // Two rear leaflets fill the fan only at close range.
    if(!level)for(const s of [-1,1])blade(node,a+s*1.83,.81,.21,2)
  }else if(!pairs.length){
    const clover=kind==='crimsonClover'
    blade(node,a,1,clover?.46:.084)
    for(const s of [-1,1])blade(node,a+s*(clover?1.26:1.04),.87,.13+s*.15)
  }else{
    const count=pairs[level]
    for(let i=0;i<count;i++){
      const t=count===1?.79:.28+.67*i/(count-1)
      for(const s of [-1,1]){
        const base=p.clone().lerp(node,t+.028*s)
        const spread=(wide?1.37:1.24)-t*(wide?.83:.44)
        blade(base,a+spread*s,(.97-.081*t)*(.95+.12*Math.sin(a+i*1.79+s)),.29+.175*s*Math.cos(a+i))
      }
    }
    if(kind==='pea'){
      // The large, clasping stipules keep the lower shoot full.
      for(const s of [-1,1])blade(p,a+s*1.21,.98,.15+s*.19)
    }else if(kind==='sainfoin')blade(node,a,.91,.28)
    if(coil)tendril(b,h,node,a,.037*size,m.stem,2)
  }
  b.attach(mark,level,p)
}

function pulsePod(b,h,kind,p,a,r,m,level,birth){
  const bean=kind==='fieldBean',pea=kind==='pea',flat=kind==='lentil'||kind==='sainfoin'
  const size=kind==='soybean'?.059:bean?.114:pea?.09:kind==='vetch'?.052:flat?.018:.049
  const length=size*r,d=h.direction(a)
  const lift=bean?.84:kind==='lupin'?.66:flat?-.62:-.89
  const tip=h.step(p,d,length*(bean?.49:flat?.72:.474),length*lift,length*.09)
  const radius=length*(flat?.38:bean?.135:pea?.119:.157)
  const pod=level===2&&(bean||pea||kind==='soybean'||kind==='lentil')
  const rings=pod?(flat?3:6):!level||flat?1:level===1?2:3
  const sides=pod?(pea?4:bean?5:6):level===2&&!flat?4:3
  spindle(b,h,p,tip,radius,m.pod,level,birth,{
    sides,rings,pod,bend:length*(bean?.115:pea?.124:.083),
    depth:flat?.41:.72,beads:flat?.109:.169,taper:flat?-.22:.033,phase:a
  })
}

// Overlap whorls on a common core. A staggered rim catches the light
// while the narrow, shaded throat stays continuous between them.
function tiers(b,h,p,end,a,r,m,level,birth,lupin,red){
  const count=lupin?5:3,axis=end.clone().sub(p).normalize()
  const u=h.across(h.direction(a)),v=h.vec().crossVectors(axis,u)
  const root=b.point(p,axis.clone().negate(),m.wing,0,0,.603,p,level,birth)
  const tip=b.point(end,axis,m.tip,1,0,1.06,p,level,birth)
  let prev
  for(let j=0;j<count;j++){
    const t=(j+.52)/count
    const radius=r*(.92+.135*Math.sin(t*pi)-t*t*(lupin?.86:red?.46:.57))
    let rim
    for(let i=0;i<4;i++){
      const theta=.697*j+i*pi*.5,out=u.clone().multiplyScalar(Math.cos(theta)).addScaledVector(v,Math.sin(theta))
      const n=out.clone().addScaledVector(axis,(t-.36)*.874).normalize()
      const q=p.clone().lerp(end,t+.034*Math.sin(i*3.1+a))
        .addScaledVector(out,radius*(.893+.124*Math.sin(a+i+j)))
      const mat=t>.78&&!red?m.tip:(i+j)%3?m.flag:m.wing
      const k=b.point(q,n,mat,t,i%2,i%2?.791:1.04,p,level,birth)
      if(i===0)rim=k
    }
    for(let i=0;i<4;i++){
      const left=rim+i,right=rim+(i+1)%4
      if(prev===undefined)b.triangle(root,left,right,level)
      else{
        b.triangle(left-4,right-4,left,level)
        b.triangle(left,right-4,right,level)
      }
      if(j===count-1)b.triangle(tip,right,left,level)
    }
    prev=rim
  }
}

// Keeping the inflorescence and seed case at the same node lets a
// flowering spike give way to a ripe seed head during the summer.
function raceme(b,h,kind,p,a,span,m,level){
  const lupin=kind==='lupin',red=kind==='crimsonClover',vetch=kind==='vetch'
  const d=h.direction(a)
  const side=Math.sin(a*2.7)*.127
  const end=h.step(p,d,span*(vetch?.77:.109+side),span*(vetch?.54:1),span*side)
  const r=span*(lupin?.113:vetch?.173:red?.176:kind==='sainfoin'?.133:.199)
  const t=.421,mark=b.mark()
  filament(b,p,end,r*.35,m.stem,level)
  tiers(b,h,p,end,a,r,m,level,t,lupin,red)
  spindle(b,h,p,end,r*.7,m.pod,level,t+.1,{sides:3,rings:1})
  const count=lupin?32:red?34:kind==='sainfoin'?17:17
  const detailed=lupin||kind==='sainfoin'||vetch
  for(let i=0;i<count;i++){
    const u=(i+.23)/count
    const point=p.clone().lerp(end,u)
    const az=a+(vetch?(i%2?1.26:-1.26):i*golden)
    const petal=h.direction(az)
    const size=r*(1.514+.159*Math.cos(az*3)-u*u*(lupin?.79:.54))
    const tier=Math.max(level,i%5===0?1:2)
    const materials=u<.71?m:{...m,flag:m.tip}
    if(detailed)butterfly(b,h,point,az,size*.98,materials,tier,t)
    else{
      const n=petal.clone()
      n.y=.326
      petal.y=red?.98:.56
      const rim=point.clone().addScaledVector(petal,size*(red?.861:.949))
      const side=h.across(petal)
      const k=b.point(point,n.normalize(),m.wing,0,0,.72,point,tier,t)
      for(const s of [-1,1]){
        const q=point.clone().lerp(rim,.73).addScaledVector(side,s*size*(red?.264:.409))
        b.point(q,n.clone().addScaledVector(side,.44*s).normalize(),materials.flag,.72,s,
          i%3?.87:1.04,point,tier,t)
      }
      b.point(rim,n,materials.keel,1,0,1.09,point,tier,t)
      b.triangle(k,k+1,k+3,tier)
      b.triangle(k,k+3,k+2,tier)
      if(tier===2&&!red){
        const hood=rim.clone().addScaledVector(petal,-size*.235)
        hood.y+=size*.373
        b.point(hood,n,materials.flag,.91,0,1.159,point,tier,t)
        b.triangle(k+1,k+3,k+4,tier)
        b.triangle(k+3,k+2,k+4,tier)
      }
    }
    if(i%(red?9:5)===1)pulsePod(b,h,kind,point,az,lupin?1:.64,m,2,t+.11)
  }
  b.attach(mark,level,p)
}

function axil(b,h,kind,p,a,scale,m,level){
  const bean=kind==='fieldBean',pea=kind==='pea'
  const size=(pea?.029:bean?.031:kind==='lentil'?.011:.014)*scale
  const count=level===2?2:1,mark=b.mark()
  for(let i=0;i<count;i++){
    const angle=a+i*1.18
    const node=h.step(p,h.direction(angle),size*(pea?1.67:1.08),size*(.6+i*.74))
    if(level)b.stalk([p,node],[size*.111,size*.084],m.stem,level)
    else filament(b,p,node,size*.169,m.stem,level)
    if(pea&&(level===1||i))butterfly(b,h,node,angle,size*.84,m,level,.439)
    else blossom(b,h,node,angle,size,m,level,.393+.043*i,bean)
    pulsePod(b,h,kind,node,angle,scale*(1-.12*i),m,level,.48+.055*i)
  }
  b.attach(mark,level,p)
}

export function pulseShape(kind,b,rng,h,variant=0){
  const {height}=pulseProfiles[kind],m=paints(h,kind,variant)
  const bean=kind==='fieldBean',pea=kind==='pea',soy=kind==='soybean',lentil=kind==='lentil'
  const lupin=kind==='lupin',red=kind==='crimsonClover',vetch=kind==='vetch'
  const spike=bean||pea||soy||lentil?0:lupin?.256:red?.084:kind==='sainfoin'?.119:vetch?.103:.077
  const phase=turn*rng(),root=h.vec(0,-.007,0)
  const climber=pea||vetch,stout=bean||lupin||soy
  const shoots=stout?2:3
  for(let j=0;j<shoots;j++){
    const tier=j===0?0:stout||j===2?2:1
    const heading=phase+j*golden+.16*(rng()-.5),d=h.direction(heading)
    const scale=j?.71+.186*rng():1
    const lean=(j?.123+.062*rng():.023+.061*rng())*(lentil?.671:1)*(climber?1.23:1)
    const tall=(height-(spike||height*.056))*scale
    const angle=heading+.85*(variant-1)
    const bend=tall*(climber?.108:.053)*Math.sin(heading+1.66)
    const top=h.step(root,d,lean,tall)
    const path=[root,h.step(root,d,lean*.41+bend,tall*.49,lean*.1),top]
    if(climber)path.splice(2,0,h.step(root,d,lean*.78+bend*.48,tall*.776,-lean*.074))
    const radius=(bean?.0084:lupin?.0065:soy?.006:.003)*scale
    const mark=b.mark()
    b.stalk(path,path.map((p,i)=>radius*(1-.53*i/(path.length-1))),m.stem,tier,bean?4:3)
    // The highest and widest axils survive in the field silhouette.
    const nodes=j?4:stout?9:7
    for(let i=0;i<nodes;i++){
      const t=.993-i*(.826/(nodes-1))-.023*rng()
      const a=angle+i*(bean||climber?pi-.39:golden)+.52*(rng()-.5)
      const p=stemPoint(path,t)
      // Distribute persistent fans across the stem. Losing the upper or
      // lower half together makes a band of exposed soil on the horizon.
      const long=i===1||i===(bean||climber?4:5)||!stout&&!pea&&i===2
      const level=Math.max(tier,long?0:!j&&i>=2&&i<=4?1:2)
      const size=(.719+.406*Math.sin(pi*t)+.12*rng())*scale
      compound(b,h,kind,p,a,size,m,level,.035+t*.27,climber&&!j&&i<2)
      if(!spike&&i>0&&i<=(j?1:4)){
        const bloom=Math.max(tier,i===1?0:i===2?1:2)
        axil(b,h,kind,p,a+1.26,size,m,bloom)
      }
    }
    if(spike)raceme(b,h,kind,top,heading,spike*scale*(.867+.187*Math.cos(phase+2*j)),m,tier)
    if(climber&&!j)tendril(b,h,top,angle,.047,m.stem,2)
    b.attach(mark,tier,root)
  }
}
