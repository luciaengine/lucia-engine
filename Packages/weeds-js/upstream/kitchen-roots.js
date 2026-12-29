import {closedRings,fruitHull} from './fruit-hull.js'
import {leafBlade,crownTier} from './kitchen-leaf.js'
import {storageBody,fibre} from './kitchen-skin.js'

const {sin,cos,PI:pi}=Math,golden=2.39996323

// Shoulder height, radius and root depth are measured from soil level.
// The pigments of the exposed crown and the buried root can differ.
const roots={
  turnip:     [.039,.054,.157,0xd3e3a8,0xffefc8,0xfffbdf,'flat'],
  swede:      [.071,.092,.225,0x76505c,0xa66579,0xffdd8d,'round'],
  fodderBeet: [.137,.086,.291,0x9d6723,0xe39328,0xffbb39,'oval'],
  radish:     [.037,.036,.276,0xb7d17f,0xebefbf,0xfff6d1,'long'],
  gardenRadish:[.018,.024,.098,0xbd2140,0xfe2646,0xe8173f,'cherry'],
  parsnip:    [.014,.042,.321,0xb59046,0xeac88c,0xf3d79a,'taper'],
  skirret:    [.013,.028,.274,0xa8a956,0xc3b678,0xffe6ad,'bundle'],
  salsify:    [.008,.016,.376,0x67512d,0x624126,0x4f3424,'long'],
  horseradish:[.018,.037,.335,0xb09858,0xd1ad6e,0xe9c995,'gnarled']
}
const stations={
  flat:[[.057,.954],[.129,.803],[.218,.438],[.284,.152],[.369,.063],[.547,.035],[.854,.016]],
  round:[[.093,.987],[.189,.904],[.326,.714],[.477,.391],[.593,.142],[.753,.059],[.912,.023]],
  cherry:[[.051,1.02],[.133,.977],[.216,.826],[.282,.586],[.355,.188],[.428,.046],[.88,.016]],
  oval:[[.063,.985],[.171,.914],[.314,.745],[.49,.551],[.684,.293],[.813,.123],[.956,.023]],
  long:[[.078,1.014],[.178,1],[.35,.957],[.61,.761],[.773,.523],[.911,.149],[.968,.046]],
  taper:[[.023,.986],[.074,.943],[.213,.759],[.424,.494],[.658,.269],[.846,.102],[.947,.035]],
  gnarled:[[.043,.958],[.136,.891],[.282,.824],[.416,.61],[.524,.664],[.788,.416],[.957,.188]]
}

// Curving cream spindles emerge from separate knuckles round the old
// rootstock. Keep the principal roots in the same angular slots at range.
function skirret(b,h,start,phase,length,variant,compact,body,hair){
  const n=8+variant
  const ivory=h.paint(0xe4c082,0xfce6b6,.209,10)
  const ochre=h.paint(0xd0a66a,0xe5bd7b,.194,10)
  for(let i=0;i<n;i++){
    const tier=i<6?0:i===6?1:2
    if(compact&&tier)continue
    const a=phase+i*golden+.179*sin(i*3.13+phase)
    const d=h.direction(a),f=sin(a*2.39+phase),q=cos(a*3.84-i)
    const spread=i===0?.009:.047+.016*f+.004*variant
    const size=length*(i===0?1.06:.769+.197*q+.13*f)
    const width=i===0?.016:.0128+.00268*cos(phase+i*2.34)
    const bend=.019*sin(2*a+phase)
    const at=t=>{
      const reach=i===0?.006*sin(4*t+phase):.015+spread*(1-(1-t)**4)+.011*sin(8*t+a)*t
      return h.step(start,d,reach,-size*t,bend*t+.0094*sin(11*t+a)*sin(pi*t))
    }
    const base=at(0),tip=at(1)
    const axis=h.vec(0,-1,0)
    const first=b.point(base,h.vec(0,1,0),ochre,0,0,.683,start,tier,-.2)
    b.point(tip,axis,body,1,0,.731,start,tier,-.2)
    const sides=compact?4:8
    const samples=compact?[[.115,.77],[.416,1],[.775,.53]]:
      [[.019,.447],[.068,.593],[.143,.874],[.244,1.064],[.369,.907],[.47,.957],[.629,.71],
        [.701,.584],[.795,.351],[.87,.134],[.94,.054]]
    const rings=samples.map(([t,r])=>{
      const center=at(t),row=[]
      for(let j=0;j<sides;j++){
        const angle=j*pi*2/sides
        const ridge=.107*cos(4*angle+phase+t)+.079*sin(3*angle+a+t*7)
        row.push(h.step(center,h.direction(angle),width*r*(1+ridge+.135*sin(t*24+a)),0))
      }
      return row
    })
    closedRings(b,base,tip,rings,first,tier,!compact&&!tier,(j,k,anchor)=>{
      const t=samples[j][0],radial=h.direction(k*pi*2/sides)
      const normal=h.vec().subVectors(rings[j][(k+1)%sides],rings[j][(k+sides-1)%sides])
        .cross(h.vec().subVectors(rings[j+1]?.[k]??tip,rings[j-1]?.[k]??base)).normalize().lerp(radial,.319).normalize()
      const light=.809+.184*sin(pi*t)+.088*cos(k*2.19+a)
      b.point(rings[j][k],normal,t<.13?ochre:i%2?ivory:body,t,1-4*Math.abs(k/sides-.5),light,
        start,anchor?2:tier,-.2,anchor??start)
    })
    if(compact)continue
    for(let j=0;j<2;j++){
      const origin=at(.294+j*.318)
      fibre(b,h,origin,a+j*golden,.032,.066+.024*sin(j+a),.00104,hair,2,start,tier===2?start:origin)
    }
  }
}

function shoulder(kind,b,h,rng,variant,compact,underground){
  const [height,girth,depth,top,neck,skin,shape]=roots[kind]
  const factor=.924+.106*rng()+.022*variant
  const y=height*factor,r=girth*factor,length=depth*(.924+.14*rng())
  const phase=rng()*2*pi
  const crown=h.vec(0,y,0)
  const collar=h.paint(top,neck,.183,h.grain),face=h.paint(neck,skin,.124,h.grain)
  const straw=h.paint(0xe4c786,0xc89b58,.15,10)
  const body=h.paint(skin,skin,.18,10)
  const start=h.vec()
  if(shape==='bundle'){
    const joint=h.vec(0,.006,0)
    fruitHull(b,h,crown,h.vec(0,-1,0),.032,[[.146,r*.583],[.337,r*.891],[.52,r],[.718,r*.819],[.912,r*.561]],
      compact?5:16,collar,-.2,phase,{refine:!compact,ribs:.134,lobes:7,rough:.061})
    if(underground)skirret(b,h,joint,phase,length,variant,compact,body,straw)
    return crown
  }
  const rings=stations[shape]
  const blunt=shape==='flat'||shape==='round'||shape==='cherry'
  const outline=[[.042,.292],[.135,blunt?.55:.439],[.315,blunt?.779:.697],
    [.551,blunt?.921:.864],[.786,.968],[1,1]]
  const upper=outline.map(([t,w])=>[t,r*w,t>(shape==='round'?.77:.327)?face:collar])
  const pale=h.paint(0xfaf2d8,0xffefcf,.16,10)
  const lower=rings.map(([t,w])=>[t,w*r,shape==='cherry'&&t>.336?pale:body])
  const bend=length*.116*sin(phase)
  storageBody(b,h,crown,upper,length,lower,phase,compact,underground,
    {sides:kind==='gardenRadish'?12:16,ribs:shape==='oval'?.093:.029,rough:shape==='gnarled'?.14:.036,bend})
  if(compact||!underground)return crown
  for(let i=0;i<5;i++){
    const [t,w]=rings[i+1],a=phase+i*golden,d=h.direction(a)
    const p=h.step(start,d,w*r*.758,-length*t)
    p.x-=bend*t*t
    const radius=shape==='gnarled'&&i<3?.008:.00096
    const size=(shape==='gnarled'?1.91:kind==='gardenRadish'?.371:.97)*(.868+.267*sin(a))
    fibre(b,h,p,a,.031*size+.274*w*r,.079*size,radius,straw,i%2?1:2,start)
  }
  return crown
}

// Longitudinal half-widths follow the taper from petiole to lobe to tip.
// The lower lobes of the white radish reach much farther down the petiole.
const outlines={
  turnip:[.093,.131,.337,.427,.214,.381,.586,.526,.344,.512,.806,.912,1,.926,.761,.53,.026],
  swede:[.076,.164,.333,.461,.376,.527,.781,.84,.737,.793,.931,1,.945,.868,.696,.464,.03],
  fodderBeet:[.102,.196,.413,.629,.813,.941,.982,.931,.859,.747,.612,.404,.031],
  radish:[.09,.274,.434,.227,.162,.384,.569,.317,.188,.512,.687,.539,.283,.446,.719,.834,.965,1,.871,.542,.03],
  gardenRadish:[.114,.208,.478,.527,.306,.474,.744,.617,.461,.698,.91,1,.969,.899,.766,.517,.049],
  salsify:[.279,.497,.764,.905,1,.968,.916,.799,.71,.594,.413,.257,.031],
  horseradish:[.124,.452,.852,.928,.983,1,.993,.974,.944,.935,.842,.773,.724,.617,.473,.331,.03]
}

// Number of leaves, spread, height, half-width, petiole fraction,
// ruffle, profile rotation, blade pigments and midrib pigment.
const crowns={
  turnip:      [11,.199,.295,.071,.213,.121,.19,0x469139,0x80af42,0x9cbd56],
  swede:       [12,.263,.401,.107,.173,.136,.74,0x457359,0x76a063,0x9bbb77],
  fodderBeet:  [14,.298,.457,.119,.192,.208,1.27,0x357730,0x6daa36,0xc3b94d],
  radish:      [11,.241,.342,.063,.133,.137,2.38,0x41873d,0x7db444,0xb5c56b],
  gardenRadish:[9,.106,.157,.032,.279,.129,1.54,0x498936,0x8bc342,0xd24251],
  salsify:     [15,.196,.447,.016,.088,.071,.59,0x31694a,0x5e9947,0x85ae5d],
  horseradish: [11,.351,.648,.089,.147,.219,3.83,0x386f35,0x72a83b,0x97ba56]
}

function rosette(kind,b,rng,h,crown,phase,variant,compact){
  const [count,span,rise,width,neck,ripple,offset,low,high,rib]=crowns[kind]
  const stem=h.paint(rib,0xb3a357,.36)
  const tones=[low,high].map(c=>h.paint(c,0xb4a444,.69,h.leaf))
  const vein=h.paint(kind==='gardenRadish'?0x9b9342:rib,0xcbb46b,.469,h.leaf)
  const n=count+variant,outline=outlines[kind]
  const narrow=kind==='salsify',long=kind==='horseradish',ruddy=kind==='fodderBeet'
  for(let i=0;i<n;i++){
    const rank=i/(n-1)
    const level=crownTier(i,n)
    const a=phase+offset+i*golden+.389*(rng()-.5),d=h.direction(a)
    const spread=span*(1-.767*rank)*(.894+.208*rng())
    const lift=rise*(.088+.922*rank**(long||ruddy?.737:1.021))*(.916+.134*rng())
    const tilt=(rng()-.5)*(narrow?.578:1.036)
    if(compact&&level)continue
    const mat=tones[(i+variant)%3?0:1],birth=.012+.22*rank
    const start=h.step(crown,d,width*.064,-.002)
    const knee=h.step(start,d,spread*neck,lift*neck+rise*.088)
    if(compact)b.thread(start,knee,width*.22,a+pi*.5,stem,0,birth,.69)
    else{
      const foot=start.clone().lerp(knee,.518)
      foot.y+=.014*rise
      const mass=Math.min(.008,width*.091)
      b.stalk([start,foot,knee],[mass,mass*.789,mass*.572],stem,level,4,birth)
    }
    leafBlade(b,h,knee,a,mat,{
      reach:spread*(1-neck),rise:lift*(1-neck)-rise*.088,
      arch:rise*((long?.143:.204)-.117*rank),width:width*(1-.176*rank),
      bow:span*.273*tilt,roll:tilt,cup:narrow?.239:long?.136:.192,ripple,
      steps:outline.length-1,cols:narrow?5:7,level,birth,compact,joint:start,
      outline:compact?undefined:outline,rib:narrow?null:vein,pucker:ruddy?.059:.023
    })
  }
}

// A rachis and the leaflets it carries share their root hinge. Tier changes
// therefore never leave pairs floating beside a disappearing midrib.
function divided(kind,b,rng,h,crown,phase,variant,compact){
  const tall=kind==='skirret',n=(tall?8:9)+variant
  const stalk=h.paint(tall?0x74a13c:0x9fb858,0xaa9b4e,.363)
  const tones=[tall?0x396f39:0x478635,tall?0x629e35:0x6ca230].map(c=>h.paint(c,0xb6a84d,.713,h.leaf))
  for(let i=0;i<n;i++){
    const rank=i/(n-1),a=phase+i*golden+.476*(rng()-.5),d=h.direction(a)
    const span=(tall?.251:.197)*(1-.673*rank)*(.964+.073*rng())
    const rise=(tall?.518:.382)*(.291+.73*rank)*(.899+.11*rng())
    const clock=.024+rank*.18
    const bend=(tall?.052:.036)*sin(a*1.77)
    const tier=i<3||i===n-1||n>9&&i===5?0:i%2?2:1
    if(compact&&tier===2)continue
    const level=compact?0:tier
    const at=t=>h.step(crown,d,span*t,rise*t+.291*t*(1-t),bend*t*t)
    const steps=compact?2:4
    const stem=Array.from({length:steps+1},(_,j)=>at(j/steps))
    if(compact){
      for(let j=1;j<=steps;j++)b.thread(stem[j-1],stem[j],.007,a+pi*.5,stalk,0,clock,.48,crown)
    }else b.stalk(stem,[.0048,.0038,.00309,.00196,.00116],stalk,level,3,clock)
    const pairs=tall?3:4
    for(let j=0;j<=pairs;j++){
      const end=j===pairs
      if(compact&&!end&&j%2)continue
      const t=end?1:.391+j*.538/(pairs-1)
      const station=Math.min(steps-1,Math.floor(t*steps))
      const p=stem[station].clone().lerp(stem[station+1],t*steps-station)
      const k=compact?0:Math.max(level,j%2&&!end?1:0)
      for(const sign of end?[0]:[-1,1]){
        const v=sign*.14+.079*sin(i*3.9+j)
        const hinge=k===level?crown:p
        const angle=a+sign*(1.12-.25*t+v),tone=tones[(i+j)%2]
        const reach=(tall?.091:.073)*(end?.94:1.142-.371*t)
        const width=(tall?.033:.038)*(end?1.13:1-.23*t),height=(end?.068:.046)*rank-.008+v*.05
        if(compact){
          b.blade(p,angle,reach,height,.021-.012*rank,width*2.27,tone,0,2,clock,false,v)
          continue
        }
        leafBlade(b,h,p,angle,tone,{
          reach,rise:height,width,arch:.024-.014*rank,
          lobes:tall?4:3,depth:tall?.153:.307,ripple:.123,roll:v*2.15+.157*sign,
          fullness:tall?.791:.561,flare:tall?-.246:.187,steps:tall?10:8,cols:5,level:k,
          joint:crown,anchor:hinge,birth:clock,compact
        })
      }
    }
  }
}

export function rootCrop(kind,b,rng,h,variant,compact,underground){
  const phase=2*pi*rng()
  const crown=shoulder(kind,b,h,rng,variant,compact,underground)
  if(kind==='parsnip'||kind==='skirret')divided(kind,b,rng,h,crown,phase,variant,compact)
  else rosette(kind,b,rng,h,crown,phase,variant,compact)
}
