import { X, Y, add, sub, mul, unit, sample } from '../math.js'
import { circle, signs, paintOf, slot } from '../geometry.js'
import { tau, lerp, smooth, mixHex, around, kiln, perforatedWall, pocketGeometry, squareShell,
  roundRectOutline, chain, beltLoop, stripOutline, blotch, revolve, chipScar, crust } from './potting-parts.js'
import { jarRadius, jarPockets, panDrains, teepeeCanes, sowerFrame, bookZ, cellX, pegAt, bowlShape, bowlChains,
  boxDrains } from './potting-plans.js'

const flat=[-Math.PI/2,0,0] // plate outline (x, y) → world (x, -z), extruded along +Y
const side=[0,Math.PI/2,0] // plate outline (u, v) → world (-z, y), extruded along +X

const emitters={terracottaPot,seedPan,strawberryPot,orchidPot,hangingBowl,windowBox,plantSaucer,
  pressedFibrePot,pottingTray,gardenCloche,caneTeepee,seedSower,transplantBoard,rootTrainer}

export function emit(b,plan) {
  const make=Object.hasOwn(emitters,plan.kind)&&emitters[plan.kind]
  if (!make) throw new RangeError('Unknown potting object '+plan.kind)
  b.rig='fixed'
  make(b,plan.measures,plan)
  b.rig='fixed'
}

// Clay ------------------------------------------------------------------------

// Chips knocked out of fired edges as [centre, radius] at seeded angles.
// Each edge is [radius, height, scoop radius] of the corner it breaks. Angles
// snap to the 48-column lathe grid shared by the near and mid bodies, so every
// scoop catches a column of vertices at both levels.
function chipsOn(b,plan,key,edges) {
  if (b.far) return []
  return edges.map(([r,y,size],i)=>[around(r,Math.round(sample(plan.seed,key,'chip'+i)*48)*tau/48,y),size])
}
// Kiln colouring with paler fresh body showing on the broken faces.
function chipped(k,chips) {
  return {...k,shade:(x,y,z,ny)=>k.shade(x,y,z,ny)*(1+.24*chipScar(chips,x,y,z)),
    wear:(x,y,z,ny)=>k.wear(x,y,z,ny)*(1-chipScar(chips,x,y,z))}
}
const lime={color:0xe3dccb,shade:(x,y,z)=>.93+.07*Math.sin(x*900+z*700+y*500),dirt:.12,wear:.05,offset:false}

// Machine-pressed flowerpot. A rolled rim band nests the next pot at the stack
// pitch, the underside stands on an outer foot ring around a recessed centre
// and a shard of an older pot arches over the 16 mm drain bore. Years of use
// show as chipped edges, lime bloom where water wicks out and evaporates under
// the rim, a hard-water line from standing in its saucer, and a soil line inside.
function terracottaPot(b,m,plan) {
  const h=m.height,R=m.rim,k=kiln(plan,'pot',h),band=h-.023,f=m.floor,rh=m.drain,soil=band-.014
  const outer=y=>lerp(m.base,R-.0103,(y-.004)/(band-.004)),inner=y=>outer(y)-m.wall
  const n=b.detail(96,48,16),cols=b.detail(96,48,16),noise=blotch(plan.seed,'pot')
  const chips=chipsOn(b,plan,'pot',[[R+.0012,h+.0008,.0052],[R+.0012,h+.0008,.0045],[outer(band)+.004,band-.0008,.0035],
    [m.base+.0013,-.0005,.004]])
  const body=chipped(k,chips),inside=(x,y,z)=>y>f-.0024&&Math.hypot(x,z)<(y<band?outer(y):R)-.0047
  b.add('body','clay',revolve([[rh,.004],[.046,.003],[.0496,.0005],[.0503,0],[.0588,0],[.0612,.001],[m.base,.004],
    [outer(band-.001),band-.001],[outer(band)+.0025,band],[R-.0025,band+.0006],[R-.0002,band+.0032],[R,band+.006],
    [R,h-.0042],[R-.001,h-.001],[R-.0038,h],[R-.0112,h],[R-.0132,h-.0016],[R-.0148,h-.0065],
    [inner(band-.004),band-.004],[inner(f+.004),f+.004],[inner(f+.004)-.0035,f],[rh+.0026,f],[rh,f-.0022],[rh,.004]],n,chips),
  {...body,dirt:(x,y,z,ny)=>{
    if (!inside(x,y,z)) return k.dirt(x,y,z,ny)
    // Compost stain below the old soil surface, a dark tide at it, a dusty floor.
    return Math.min(1,.1+.38*(1-smooth(soil-.002,soil+.0015,y))+.34*Math.exp(-(((y-soil)/.0016)**2))
      +.22*(1-smooth(f+.002,f+.014,y)))
  }})
  const shard=[[-.019,-.004],[-.012,-.0135],[.004,-.0158],[.0158,-.009],[.0188,.004],[.009,.0148],[-.006,.0128],[-.0168,.007]]
  b.plate('crock','clay',shard,.0055,{at:[.002,f+.00275,.001],rot:[-Math.PI/2,0,.5],color:mixHex(k.color,0xbd774a,.55),
    warp:(x,y,z)=>[x,y,z+.0045*(1-(x*x+y*y)/.0004)],wear:.4,dirt:(x,y,z)=>.25+.4*smooth(.011,.016,Math.hypot(x-.002,z-.001)),bevel:.0012})
  if (!b.far) {
    const rows=b.detail(8,4,2),{scale}=k
    // Lime bloom: patchy, densest just under the rim band and on one shaded side.
    const shy=sample(plan.seed,'pot','shade')*tau,y0=.085,y1=band-.0012
    b.add('bloom','clay',crust((p,t,d)=>{const y=lerp(y0,y1,t);return around(outer(y)+d,p,y)},
      (p,t)=>.75*noise(p,t)+1.1*t-.91+.23*Math.cos(p-shy),cols,rows),{...lime,color:mixHex(k.color,0xdec7a9,.41),scale})
    // Hard-water line where the pot stood in a part-filled saucer.
    b.add('waterline','clay',crust((p,t,d)=>{const y=lerp(.0125,.0195,t);return around(outer(y)+d,p,y)},
      (p,t)=>.34+.58*noise(p+1.3,t)-1.85*Math.abs(t-.5),cols,b.detail(4,3,2),.0003),{...lime,color:mixHex(k.color,0xd8c8a9,.44),scale})
    // Lime ring on the inner wall just above the old soil surface.
    b.add('soilline','clay',crust((p,t,d)=>{const y=lerp(soil+.0075,soil+.0008,t);return around(inner(y)-d,p,y)},
      (p,t)=>.4+.6*noise(p+2.1,1-t)-1.5*Math.abs(t-.6),cols,b.detail(4,3,2),.0003),{...lime,color:mixHex(k.color,0xbfa382,.45),dirt:.45,scale})
    // Compost settled in the corner between floor and wall.
    const rc=inner(f+.004)-.0035
    b.add('residue','earth',crust((p,t,d)=>around(lerp(rc,rc-.016,t),p,f+d),(p,t)=>.8*noise(p+.7,t)+.5-.9*t,cols,rows,.0006),
      {color:0x4a3324,dirt:.3,offset:false,scale,shade:(x,y,z)=>.85+.15*Math.sin(x*600+z*450)})
  }
  if (plan.style.repaired) {
    // A cracked pot bound with galvanised wire below the rim, twisted at the back.
    const y=band-.012,r=outer(y)+.0011
    b.ring('repair.wire','zinc',[0,y,0],r,.0011,{n:b.detail(56,36,16),sides:b.detail(6,4,4),scale:k.scale,color:0x8d9088,dirt:.4})
    if (!b.far) {
      b.tube('repair.twist','zinc',[[0,y,-r],[.002,y-.002,-r-.003],[-.001,y-.005,-r-.005],[.001,y-.009,-r-.006]],.001,{color:0x8d9088})
      b.tube('repair.crack','clay',[[.03,y+.009,-outer(y+.009)+.0003],[.026,y+.003,-outer(y+.003)+.0003],
        [.031,y-.012,-outer(y-.012)+.0003],[.028,y-.03,-outer(y-.03)+.0003]],.0006,{color:0x3d1d12,offset:false})
    }
  }
}

// Shallow seed pan on four cast pads with five drain bores in the floor. It is
// watered from below in a tank, so a lime line rings the outside at the water
// depth, compost stains the inside to its old surface and settles in the corner.
function seedPan(b,m,plan) {
  const H=m.height,R=m.radius,f=m.floor,{scale,...clay}=kiln(plan,'pan',H),noise=blotch(plan.seed,'pan')
  const tide=(x,y,z)=>Math.hypot(x,z)<lerp(.104,.12,(y-f)/(H-.0075-f))+.001?
    .45*Math.exp(-(((y-.058)/.006)**2))+.25*(1-smooth(.05,.058,y)):0
  const chips=chipsOn(b,plan,'pan',[[R+.001,H+.0005,.0045]])
  const coat={...chipped(clay,chips),dirt:(x,y,z,ny)=>Math.min(1,clay.dirt(x,y,z,ny)+tide(x,y,z))}
  const holes=panDrains(m).map(([x,z],i)=>circle(i?m.drain*.8:m.drain,b.detail(16,10,8),x,-z))
  b.plate('floor','clay',circle(.1065,b.detail(48,32,16)),f-m.foot,{holes,at:[0,(f+m.foot)/2,0],rot:flat,...coat,bevel:.001,
    dirt:(x,y,z,ny)=>Math.min(1,clay.dirt(x,y,z,ny)+(y>f-.001?.3:0))})
  b.add('wall','clay',revolve([[.105,m.foot],[.1135,m.foot],[.115,m.foot+.0018],[R-.005,H-.011],[R-.0025,H-.0095],[R-.0004,H-.0065],
    [R,H-.003],[R-.0015,H],[R-.0085,H],[R-.0105,H-.0016],[R-.012,H-.0075],[.104,f+.0025],[.1015,f],[.099,f]],b.detail(96,48,16),chips),coat)
  for (let i=0;i<4;i++) {
    const a=i*Math.PI/2
    b.box('pad.'+i,'clay',around(.1015,a,(m.foot+.0004)/2),[.03,m.foot+.0004,.016],{rot:[0,a,0],...coat,radius:.0015})
  }
  if (!b.far) {
    const cols=b.detail(96,48,16),wall=y=>lerp(.115,R-.005,(y-m.foot-.0018)/(H-.011-m.foot-.0018))
    b.add('waterline','clay',crust((p,t,d)=>{const y=lerp(.019,.027,t);return around(wall(y)+d,p,y)},
      (p,t)=>.5+.5*noise(p,t)-1.6*Math.abs(t-.45),cols,b.detail(4,3,2),.0003),{...lime,color:0xbf9270})
    b.add('residue','earth',crust((p,t,d)=>around(lerp(.1015,.088,t),p,f+d),(p,t)=>.8*noise(p+.9,t)+.45-.9*t,cols,b.detail(6,3,2),.0006),
      {color:0x463022,dirt:.3,offset:false,shade:(x,y,z)=>.85+.15*Math.sin(x*600+z*450)})
  }
}

// Watertight saucer. The inside is glazed and a low ring on the floor centres
// a pot foot. Saucers nest on their outer foot ring. Standing water leaves a
// lime crust at its usual level and the pot's foot ring prints a soil ring.
function plantSaucer(b,m,plan) {
  const H=m.height,R=m.radius,f=m.floor,s=m.seat,{scale,...clay}=kiln(plan,'saucer',H),noise=blotch(plan.seed,'saucer')
  const inside=[[R-.0062,H-.0018],[R-.0088,H-.006],[.0985,f+.003],[.0955,f],[s+.003,f],[s+.0012,f+.0026],[s-.0012,f+.0026],[s-.003,f],[0,f]]
  const chips=chipsOn(b,plan,'saucer',[[R+.0008,H+.0004,.0032]])
  b.add('dish','clay',revolve([[0,.003],[.08,.003],[.0838,.0006],[.0862,0],[.0975,0],[.1005,.0012],[.1028,.0036],
    [R-.0035,H-.004],[R-.0008,H-.0022],[R,H-.0006],[R-.0018,H],[R-.0048,H],...inside],b.detail(96,48,16),chips),chipped(clay,chips))
  // Glaze film 0.4 mm proud of the clay, wound towards the cavity.
  b.lathe('glaze','enamel',inside.slice(1).map(([r,y])=>[r,y+.0004]),{color:0x6d3018,n:b.detail(56,36,16),
    wear:(x,y)=>.12+.5*smooth(f+.002,f+.003,y)*(1-smooth(f+.003,f+.01,y)),
    dirt:(x,y)=>Math.min(1,.15+.5*Math.exp(-(((y-f-.008)/.003)**2)))})
  if (!b.far) {
    // Glaze surface on the slanted inner wall, and its floor height.
    const cols=b.detail(96,48,16),wall=y=>lerp(.0985,R-.0088,(y-f-.003)/(H-.006-f-.003))-.00022,g=f+.0004
    b.add('waterline','clay',crust((p,t,d)=>{const y=lerp(.0215,.0165,t);return around(wall(y)-d,p,y)},
      (p,t)=>.55+.5*noise(p,1-t)-1.6*Math.abs(t-.55),cols,b.detail(4,3,2),.0003),lime)
    // Soil printed by the foot ring of the pot that stood here, 50–59 mm out.
    b.add('footprint','earth',crust((p,t,d)=>around(lerp(.0592,.0498,t),p,g+d),(p,t)=>.45+.6*noise(p+1.7,t)-1.2*Math.abs(t-.5),
      cols,b.detail(4,3,2),.0003),{color:0x4b3426,dirt:.3,offset:false})
  }
}

// Tall jar with three tiers of hooded pockets. The wall is revolved with real
// openings; each pocket lip is a separate thrown and luted piece.
function strawberryPot(b,m,plan) {
  const {scale,...clay}=kiln(plan,'jar',m.height),H=m.height
  const outer=y=>jarRadius(m,y),inner=y=>outer(y)-m.wall
  const y0=.04,y1=.3,cols=b.detail(96,48,24),rows=b.detail(52,26,13),half=Math.PI/12,gap=.04
  const pockets=jarPockets(m)
  const open=(t,y)=>pockets.some(({phi,yc})=>{
    const d=Math.atan2(Math.sin(t-phi),Math.cos(t-phi))
    return (d/half)**2+((y-yc)/(gap/2))**2<1
  })
  b.add('wall','clay',perforatedWall({outer,inner,y0,y1,cols,rows,open}),clay)
  b.lathe('foot','clay',[[m.drain,.004],[.06,.003],[.064,.0004],[.0655,0],[.078,0],[.0815,.0012],[.084,.006],[.0858,.014],
    [outer(.03),.03],[outer(y0),y0],[inner(y0),y0],[inner(.03),.03],[.072,.022],[m.drain+.003,.022],[m.drain,.019],[m.drain,.004]],{...clay,n:cols})
  b.lathe('rim','clay',[[outer(y1),y1],[outer(y1)+.0012,y1+.003],[.0952,y1+.006],[.0972,y1+.009],[.0975,H-.006],[.0958,H-.0008],
    [.0935,H],[.0858,H],[.0835,H-.002],[.0815,H-.01],[.0805,y1+.018],[inner(y1),y1]],{...clay,n:cols})
  for (const [i,{phi,yc}] of pockets.entries()) {
    b.add('pocket.'+i,'clay',pocketGeometry({outer,phi,yc,half,height:gap,reach:m.pocket,lip:.016,thick:.006,
      across:b.detail(15,9,5),steps:b.detail(7,4,3)}),clay)
  }
}

// Orchid pot with two staggered tiers of vertical air slots, a wide rim, a
// pierced floor and three feet that lift it off the staging for airflow.
function orchidPot(b,m,plan) {
  const {scale,...clay}=kiln(plan,'orchid',m.height),H=m.height,lo=m.foot,y0=.025,y1=.115
  const outer=y=>lerp(m.base,m.top,(y-lo)/(y1-lo)),inner=y=>outer(y)-m.wall
  const cols=b.detail(96,48,48),rows=b.detail(36,18,9),band=tau/48
  const open=(t,y)=>{
    const rel=y-y0,i=Math.floor((((t%tau)+tau)%tau)/band)
    return rel>.01&&rel<.04?i%4===0:rel>.05&&rel<.08?i%4===2:false
  }
  b.add('wall','clay',perforatedWall({outer,inner,y0,y1,cols,rows,open}),clay)
  b.lathe('heel','clay',[[.0555,lo],[m.base-.0015,lo],[m.base,lo+.0015],[outer(y0),y0],[inner(y0),y0],[inner(lo+.012),lo+.012],
    [inner(lo+.012)-.003,lo+.007],[.054,lo+.007]],{...clay,n:cols})
  b.lathe('rim','clay',[[outer(y1),y1],[outer(y1)+.0015,y1+.003],[m.rim-.001,H-.006],[m.rim,H-.003],[m.rim-.0015,H],
    [m.rim-.0075,H],[m.rim-.009,H-.002],[inner(y1)+.002,y1+.004],[inner(y1),y1]],{...clay,n:cols})
  const holes=[circle(m.drain,b.detail(20,12,8))]
  for (let i=0;i<6;i++) holes.push(circle(.005,b.detail(12,8,6),.036*Math.sin(i*tau/6),.036*Math.cos(i*tau/6)))
  b.plate('floor','clay',circle(.057,b.detail(48,32,16)),.007,{holes,at:[0,lo+.0035,0],rot:flat,...clay})
  for (let i=0;i<3;i++) {
    const a=i*tau/3
    b.box('foot.'+i,'clay',around(.05,a,(lo+.001)/2),[.02,lo+.001,.014],{rot:[0,a,0],...clay,radius:.002})
  }
  if (!b.far) for (let i=0;i<6;i++) {
    // Bark chips left from the last repotting, lying on the floor.
    const a=i*2.3+plan.seed%7,r=.012+.024*((i*37+plan.seed)%11)/11
    b.box('bark.'+i,'wood',around(r,a,lo+.0085),[.011,.003,.007],{rot:[0,a*1.7,.08],color:0x5e3a22,dirt:.4,radius:.0008})
  }
}

// Square pot moulded from peat and wood fibre. Thin tapered walls, a rolled
// flange, embossed ribs and a slit floor, with a blank beech plant label.
function pressedFibrePot(b,m,plan) {
  const H=m.height,w=m.wall,n=b.detail(64,40,20),top=m.top/2
  const half=y=>lerp(m.bottom/2,top,(y-.003)/(H-.005-.003)),corner=y=>lerp(.009,.013,y/H)
  const fibre={color:0x7b5a3c,shade:(x,y,z)=>.92+.08*Math.sin(x*820+y*310)*Math.cos(z*760-y*520),
    dirt:(x,y)=>Math.min(1,.12+.6*(1-smooth(0,.02,y))+.3*Math.exp(-(((y-.06)/.008)**2))),wear:(x,y)=>.1+.5*smooth(H-.004,H,y)}
  const rows=[[.0285,.003,.0075],[.0295,.0004,.008],[.0305,0,.0085],[.0318,.0012,.009],[half(.003),.003,corner(.003)],
    [top,H-.005,corner(H)],[top+.0018,H-.004,corner(H)+.0018],[top+.0024,H-.0015,corner(H)+.0024],[top+.0016,H,corner(H)+.0016],
    [top-.0005,H,corner(H)-.0005],[top-.0018,H-.0018,corner(H)-.0018],[half(H-.009)-w,H-.009,corner(H)-w],
    [half(.012)-w,.012,corner(.012)-w],[half(.012)-w-.0015,.0062,corner(.012)-w-.0015],[.0262,.0059,.0062]]
  b.add('shell','earth',squareShell(rows.map(([a,y,r])=>[a,y,a,r]),n),fibre)
  // Four radial drain slits pressed through the floor.
  const holes=[.011,-.011].flatMap(c=>{const s=slot(.012,.0035,c,0);return [s,s.map(([x,y])=>[y,x])]})
  b.plate('floor','earth',roundRectOutline(.0295,.0295,.0085,n),.0028,{holes,at:[0,.0045,0],rot:flat,...fibre})
  if (!b.far) for (let f=0;f<4;f++) for (const x of [-.013,.013]) {
    const a=f*Math.PI/2,p=y=>{const r=half(y)+.0002;return [x*Math.cos(a)+r*Math.sin(a),y,-x*Math.sin(a)+r*Math.cos(a)]}
    b.rod('rib.'+f+'.'+x,'earth',p(.016),p(.068),.0011,{n:6,...fibre})
  }
  // The label stands on the floor and leans on the back rim.
  const foot=[0,.0062,-.014],rest=[0,.0838,-.0425],d=unit(sub(rest,foot)),tip=add(foot,mul(d,(.1-foot[1])/d[1]))
  b.box('label','wood',mul(add(foot,tip),.5),[.012,Math.hypot(...sub(tip,foot)),.0015],
    {axis:d,color:0xd7c4a0,radius:.0005,dirt:(x,y)=>Math.min(1,.1+.8*(1-smooth(.01,.05,y)))})
}

// Wire, zinc and timber ----------------------------------------------------------

// Galvanised wire bowl on a flat foot ring, lined with sphagnum. Three S-hooks
// clip the chains to the rim. Set down, the chains are laid into the bowl.
function hangingBowl(b,m,plan) {
  const R=m.radius,yr=m.rimY,w=m.wire,rb=m.baseRadius,g=bowlShape(m),yc=g.yc,S=g.cage
  const zinc={color:0xa2a69c,wear:(x,y)=>.1+.5*smooth(yr-.004,yr+.004,y),dirt:(x,y)=>Math.min(1,.12+.6*(1-smooth(0,.04,y)))}
  const on=(S0,q,phi)=>around(S0*Math.sin(q),phi,yc-S0*Math.cos(q))
  const q0=Math.asin(rb/S),q1=Math.PI/2+Math.atan2(yr-yc,R)
  b.ring('cage.foot','zinc',[0,w,0],rb,w,{...zinc,sides:b.detail(8,8,4),n:b.detail(40,24,16)})
  b.ring('cage.rim','zinc',[0,yr,0],R,w*1.2,{...zinc,sides:b.detail(8,6,4),n:b.detail(64,40,24)})
  b.ring('cage.band','zinc',[0,.07,0],Math.sqrt(S*S-(.07-yc)**2),w*.85,{...zinc,sides:b.detail(6,5,4),n:b.detail(56,32,16)})
  for (let k=0;k<8;k++) {
    const phi=(k+.5)*tau/8
    b.tube('cage.rib.'+k,'zinc',Array.from({length:11},(_,i)=>on(S,lerp(q0,q1,i/10),phi)),w*.85,
      {...zinc,steps:b.detail(24,14,8),sides:b.detail(6,5,4)})
  }
  // Two floor wires, the second bridging over the first at the centre.
  b.tube('cage.floor.0','zinc',[[-rb-.002,w,0],[-rb+.003,3*w,0],[rb-.003,3*w,0],[rb+.002,w,0]],w*.8,{...zinc,steps:b.detail(12,8,4),sides:4})
  b.tube('cage.floor.1','zinc',[[0,w,-rb-.002],[0,3*w,-rb+.003],[0,3*w,-.014],[0,4.6*w,0],[0,3*w,.014],[0,3*w,rb-.003],[0,w,rb+.002]],
    w*.8,{...zinc,steps:b.detail(18,10,6),sides:4})
  // Moss liner: outer sphere from the flat bottom, a tucked lip under the rim
  // wire, inner sphere down to a flat floor.
  const So=g.outer,Si=g.inner,lb=g.bottom,fy=g.floor,top=.1465
  const qa=Math.acos((yc-lb)/So),qb=Math.acos((yc-top)/So),qc=Math.acos((yc-top)/Si),qd=Math.acos((yc-fy)/Si)
  const sphere=(r,a,c,n)=>Array.from({length:n+1},(_,i)=>{const q=lerp(a,c,i/n);return [r*Math.sin(q),yc-r*Math.cos(q)]})
  const moss={color:0x5b6638,shade:(x,y,z)=>.84+.16*Math.sin(x*190+z*60)*Math.sin(z*170-y*90),dirt:.3}
  b.lathe('liner','earth',[[0,lb],...sphere(So,qa,qb,12),[So-.0012,.1484],[So-.006,.1495],[Si+.005,.1492],[Si+.001,.1474],
    ...sphere(Si,qc,qd,12),[0,fy]],{...moss,n:b.detail(48,32,16)})
  if (b.near) for (let i=0;i<14;i++) {
    const a=(i+.3*Math.sin(i*2.1))*tau/14
    // Keep the lip tufts clear of the three S-hooks.
    if ([0,1,2,3].some(k=>Math.abs(Math.atan2(Math.sin(a-k*tau/3),Math.cos(a-k*tau/3)))<.16)) continue
    b.ball('moss.lip.'+i,'earth',around((So+Si)/2+.002*Math.sin(i*1.7),a,.1492),[.009,.0045,.007],{rot:[0,a,0],color:0x6a7a3e,n:8})
    if (i%2) {
      const y=.04+.075*((i*5)%7)/7,r=Math.sqrt(S*S-(yc-y)**2)
      b.ball('moss.tuft.'+i,'earth',around(r-.0015,a+.2,y),[.006,.005,.0035],{rot:[0,a+.2,0],color:0x66763c,n:8})
    }
  }
  // S-hooks over the rim wire, curling inside to take the end link.
  const hook=[[.0018,-.0049],[.0049,-.0018],[.0045,.0026],[.0009,.0051],[-.0033,.004],[-.012,.0025],[-.024,-.003],
    [-.032,-.014],[-.036,-.026],[-.039,-.032],[-.043,-.029],[-.042,-.024]]
  for (let k=0;k<3;k++) {
    const phi=k*tau/3
    b.tube('hook.'+k,'zinc',hook.map(([r,y])=>around(R+r,phi,yr+y)),.0018,{...zinc,color:0x8f938a,steps:b.detail(36,20,10),sides:b.detail(6,5,4),wear:.5})
  }
  const lie=p=>Math.hypot(p[0],p[2])<g.floorRadius+.001?Y:unit([-p[0],yc-p[1],-p[2]])
  for (const [k,{path}] of bowlChains(m).entries()) chain(b,'chain.'+k,path,lie,{inner:[.017,.008],wire:.0021,mat:'zinc',color:0x9a9d94,wear:.35})
  b.ring('ring','zinc',[0,fy+.0032,0],m.ring,.0032,{...zinc,color:0x8e9189,sides:b.detail(8,6,4),n:b.detail(32,20,12)})
  if (!b.far) b.tube('ring.hook','zinc',[[0,fy+.0021,m.ring],[.006,fy+.0021,.03],[0,fy+.0021,.041],[-.011,fy+.0021,.046],
    [-.019,fy+.0021,.039],[-.016,fy+.0021,.03]].map(([x,y,z])=>[z,y,x]),.0021,{...zinc,color:0x8e9189,steps:b.detail(20,12,6),sides:b.detail(6,4,4)})
}

// Painted larch window box with a lift-out zinc liner. Two flat-bar hooks on
// the back hang it over a balcony rail. Drain bores sit over the board gaps.
function windowBox(b,m,plan) {
  const L=m.length,D=m.depth,t=m.board,H=m.height,yb=.038,paint=paintOf(plan)
  const coat={color:paint,
    wear:(x,y,z,ny)=>Math.min(1,.1+.6*smooth(H-.008,H,y)*Math.max(0,ny)+.45*smooth(L/2-.025,L/2,Math.abs(x))),
    dirt:(x,y,z)=>Math.min(1,.06+.55*(1-smooth(.02,.08,y))+(z>0?.2*Math.exp(-(((y-.06)/.03)**2)):0))}
  const raw={color:0x7a5c3c,dirt:.7,wear:.4,radius:.003}
  for (const s of signs) b.box('batten.'+s,'wood',[s*.3,.01,0],[.05,.02,D],raw)
  for (let i=0;i<3;i++) b.box('bottom.'+i,'wood',[0,.029,(i-1)*.0653],[L,.018,.0593],{...raw,color:0x8a6a44})
  for (const s of signs) {
    b.box(s>0?'board.front':'board.back','paint',[0,(yb+H)/2,s*(D/2-t/2)],[L,H-yb,t],{...coat,radius:.003})
    b.box('board.end.'+s,'paint',[s*(L/2-t/2),(yb+H)/2,0],[t,H-yb,D-2*t],{...coat,radius:.003})
  }
  if (!b.far) for (const s of signs) for (const f of signs) for (const y of [.06,.105,.15]) {
    b.ball('nail.'+s+'.'+f+'.'+y,'steel',[s*(L/2-t/2),y,f*(D/2+.0003)],[.0028,.0028,.0008],{n:8,color:0x3c3c38,dirt:.5})
  }
  // Railing hooks: flat bar screwed to the back board, bent over a 50 mm rail.
  const bends=b.detail(12,8,4)
  const arc=Array.from({length:bends+1},(_,i)=>{const q=Math.PI*i/bends;return [-.1275+.03*Math.cos(q),.25+.03*Math.sin(q)]})
  const bar=stripOutline([[-.0975,.06],[-.0975,.2],...arc,[-.1575,.21],[-.1548,.1985]].map(([z,y])=>[-z,y]),.0025)
  for (const s of signs) {
    b.plate('bracket.'+s,'steel',bar,.025,{at:[s*m.bracketX,0,0],rot:side,color:0x45484a,bevel:.0006,
      wear:(x,y)=>.15+.6*smooth(.27,.282,y),dirt:.25})
    if (!b.far) for (const y of [.085,.145]) {
      b.ball('bracket.screw.'+s+'.'+y,'steel',[s*m.bracketX,y,-.1003],[.0045,.0045,.0013],{n:10,color:0x5b5a52})
      if (b.near) b.box('bracket.slot.'+s+'.'+y,'steel',[s*m.bracketX,y,-.1015],[.0065,.0008,.0005],{color:0x22221f,radius:0})
    }
  }
  b.rig='liner'
  const A=.378,C=.0745,rc=.01
  const zinc={color:0xa9aba1,wear:(x,y)=>.1+.55*smooth(.172,.178,y),
    dirt:(x,y,z)=>Math.min(1,.08+.45*(1-smooth(.04,.16,y))*(Math.abs(z)<C-.0005&&Math.abs(x)<A-.0005?1:.3))}
  const rows=[[-.0045,.0398],[-.003,.0386],[-.0012,.0392],[0,.043],[0,.166],[.0015,.1698],[.0045,.1726],[.0075,.1745],
    [.0085,.1765],[.0068,.1778],[.0035,.1771],[.0008,.175],[-.001,.1715],[-.001,.045],[-.0025,.0408],[-.0055,.0402]]
  b.add('liner.shell','zinc',squareShell(rows.map(([d,y])=>[A+d,y,C+d,rc+d]),b.detail(96,56,28)),zinc)
  const holes=boxDrains.map(([x,z])=>circle(.005,b.detail(12,8,6),x,-z))
  b.plate('liner.floor','zinc',roundRectOutline(A-.005,C-.005,rc-.005,b.detail(96,56,28)),.001,{holes,at:[0,.0396,0],rot:flat,...zinc})
  for (const s of signs) {
    const slotHole=slot(.032,.009).map(([u,v])=>[s*.3935+v,u])
    b.plate('liner.tab.'+s,'zinc',[[s*.381,-.03],[s*.409,-.03],[s*.409,.03],[s*.381,.03]],.0012,
      {holes:[slotHole],at:[0,.1772,0],rot:flat,...zinc,wear:.7})
    b.box('liner.lip.'+s,'zinc',[s*.4096,.1735,0],[.0012,.008,.06],{...zinc,radius:.0004,wear:.8})
    if (!b.far) for (const z of [-.02,.02]) b.ball('liner.rivet.'+s+'.'+z,'zinc',[s*.3835,.1782,z],[.0022,.0012,.0022],{...zinc,n:8})
  }
  b.rig='fixed'
}

// Three-sided pine potting tray for the bench, open to the front. A zinc
// sheet lines the floor and wraps its front edge; compost is heaped at the back.
function pottingTray(b,m,plan) {
  const W=m.width,D=m.depth,t=m.board,yF=.04,Hb=m.back,Hf=m.front,top=m.floor
  const pine={color:0xb8875a,wear:(x,y,z)=>Math.min(1,.12+.5*smooth(Hb-.02,Hb,y)*smooth(-.2,-.28,z)+.35*smooth(.25,.28,z)),
    dirt:(x,y)=>Math.min(1,.1+.6*(1-smooth(.03,.12,y)))}
  for (const s of signs) b.box('runner.'+s,'wood',[s*.3,.011,0],[.045,.022,D-.02],{color:0x8c6a46,dirt:.8,wear:.4,radius:.003})
  for (let i=0;i<6;i++) b.box('floor.'+i,'wood',[0,.031,-D/2+D/12+i*D/6],[W,.018,D/6-.002],{...pine,radius:.002})
  b.box('back','wood',[0,(Hb+yF)/2,-D/2+t/2],[W-2*t,Hb-yF,t],{...pine,radius:.003})
  const outline=[[-.28,yF],[.28,yF],[.28,Hf-.012],[.2765,Hf-.0035],[.268,Hf],[-.25,Hb],[-.274,Hb-.0015],[-.28,Hb-.006]].map(([z,y])=>[-z,y])
  for (const s of signs) {
    b.plate('side.'+s,'wood',outline,t,{holes:[slot(.09,.028,.17,.235,b.detail(8,5,3))],at:[s*(W/2-t/2),0,0],rot:side,...pine,bevel:.001})
    if (!b.far) for (const y of [.09,.17,.25]) b.ball('screw.'+s+'.'+y,'steel',[s*(W/2+.0002),y,-D/2+t/2],[.0009,.0042,.0042],{n:10,color:0x55544c})
    // Angle brackets brace the back corners against racking.
    b.box('angle.side.'+s,'steel',[s*(W/2-t-.0015),.265,-.244],[.003,.04,.034],{color:0x4e504b,radius:.0008})
    b.box('angle.back.'+s,'steel',[s*(W/2-t-.019),.265,-D/2+t+.0015],[.034,.04,.003],{color:0x4e504b,radius:.0008})
  }
  b.box('liner','zinc',[0,top-.0006,.009],[W-2*t-.004,.0012,.54],{color:0xa6a89d,radius:.0005,
    wear:(x,y,z)=>.1+.5*smooth(.1,.27,z)*(1-Math.min(1,Math.abs(x)/.3)),dirt:.5})
  b.rod('liner.bead','zinc',[-(W/2-t-.002),.0395,.2795],[W/2-t-.002,.0395,.2795],.0022,{color:0xb4b6aa,wear:.7,n:b.detail(10,8,6)})
  if (!b.far) for (let i=0;i<9;i++) b.ball('liner.tack.'+i,'steel',[-.32+i*.08,top+.0002,.272],[.002,.0007,.002],{n:6,color:0x4d4c46})
  // Compost heap, slightly flattened by the trowel towards the work area.
  b.lathe('compost','earth',[[.215,0],[.19,.014],[.15,.04],[.1,.072],[.05,.095],[.018,.1018],[0,.103]],
    {at:[.06,top,-.09],scale:[1,1,.75],n:b.detail(40,24,12),color:0x3d2a1c,shade:(x,y,z)=>.85+.15*Math.sin(x*90+z*70)*Math.cos(z*110-x*40),dirt:.2})
  if (b.near) for (let i=0;i<8;i++) {
    const a=i*.85-.6,r=.2+.012*Math.sin(i*3.1)
    b.ball('compost.clod.'+i,'earth',[.06+r*Math.sin(a),top+.005,-.09+.75*r*Math.cos(a)],[.007,.005,.006],{color:0x35251a,n:8})
  }
  // Turned dibber resting on its shoulder and knob, depth rings scored into it.
  const hd=[.95,0,.31].map(v=>v/Math.hypot(.95,.31)),k=Math.sqrt(1-.0463**2),axis=[hd[0]*k,.0463,hd[2]*k]
  const tip=[.14,top+.0067,.175]
  b.lathe('dibber','wood',[[0,0],[.0035,.012],[.0075,.04],[.009,.05],[.0098,.1],[.011,.115],[.009,.122],[.009,.132],
    [.0125,.142],[.014,.158],[.0125,.172],[.006,.18],[0,.181]],{axis,at:tip,n:b.detail(20,12,8),color:0xc8a070,
    wear:(x,y,z)=>.2+.5*smooth(.25,.3,x),dirt:(x)=>Math.min(1,.15+.75*(1-smooth(.14,.2,x)))})
  if (b.near) for (const [l,r] of [[.04,.0075],[.07,.0093]]) b.ring('dibber.mark.'+l,'wood',add(tip,mul(axis,l)),r+.0002,.0005,
    {axis,n:16,sides:4,color:0x4a3020})
}

// Hand-blown bell cloche with a solid knob. The bell lifts straight off its
// seat by the knob for watering and airing.
function gardenCloche(b,m,plan) {
  b.rig='bell'
  const glass={color:0xc9dccf,dirt:(x,y)=>Math.min(1,.12+.7*(1-smooth(0,.04,y))),wear:(x,y)=>.1+.5*(1-smooth(0,.006,y))}
  const n=b.detail(64,40,20)
  b.lathe('bell.outer','window',[[.148,0],[.1555,0],[.1578,.0035],[.158,.0085],[.1555,.0125],[.1512,.0155],[.1495,.05],
    [.1478,.1],[.1452,.13],[.1385,.16],[.1245,.19],[.1035,.214],[.0775,.232],[.0485,.2432],[.0262,.2478],[.0185,.2512],
    [.0162,.2565],[.0162,.2602]],{...glass,n})
  b.lathe('bell.inner','window',[[0,.2435],[.0245,.2425],[.0462,.2388],[.0742,.2278],[.0995,.2108],[.1205,.1878],
    [.1342,.1588],[.1408,.129],[.1436,.1],[.1452,.05],[.1462,.016],[.1475,.0045],[.148,0]],{...glass,n})
  b.lathe('knob','glass',[[.0158,.2585],[.0172,.2625],[.0215,.2685],[.0268,.2755],[.029,.2835],[.0272,.2925],[.0215,.2995],
    [.0125,.3035],[.004,.3045],[0,.304]],{color:0x93b39b,n:b.detail(32,20,12),wear:(x,y)=>.1+.6*smooth(.28,.3,y)})
  if (b.near) {
    b.ball('knob.pontil','glass',[0,.3036,0],[.006,.0012,.006],{color:0x6e8d77,n:10})
    // Seeds: small gas bubbles trapped inside the wall of the blown glass.
    for (let i=0;i<7;i++) b.ball('seed.'+i,'glass',around(.1466,i*2.1,.03+.012*i+.003*Math.sin(i*2.3)),.0007,{color:0xe8f0ea,n:6})
  }
  b.rig='fixed'
}

// Box between two points with a [width, depth] section, long axis along a→b.
function seg(b,id,slot,a,c,[w,d],o={}) {
  const dir=sub(c,a)
  b.box(id,slot,mul(add(a,c),.5),[w,Math.hypot(...dir),d],{...o,axis:dir})
}

// Five bamboo canes for a large pot, lashed with twine where they cross and
// held apart by a sliding galvanised spreader ring. Lifts out whole.
function caneTeepee(b,m,plan) {
  const canes=teepeeCanes(m),c=canes[0].dir[1],s=Math.sqrt(1-c*c),yg=m.gorge,ls=(m.ringY-yg)/c
  for (const [k,cane] of canes.entries()) {
    const bamboo={color:mixHex(0xcdb274,0xa58a50,((plan.seed>>>(k*3))%8)/8),
      wear:(x,y)=>.08+.55*Math.exp(-(((y-yg)/.025)**2)),dirt:(x,y)=>Math.min(1,.05+.85*(1-smooth(.02,.15,y)))}
    const nodes=[]
    for (let l=cane.lb+.05+.04*((k*7+plan.seed)%5)/5;l<cane.lt-.04;l+=.19) {
      if (Math.abs(l-ls)>.022&&Math.abs(l)>.026) nodes.push(l)
    }
    const stops=[cane.lb,...nodes,cane.lt]
    for (let i=0;i+1<stops.length;i++) {
      b.rod('cane.'+k+'.'+i,'wood',cane.at(stops[i]),cane.at(stops[i+1]),cane.radius(stops[i]),
        {...bamboo,end:cane.radius(stops[i+1]),open:i+2===stops.length,n:b.detail(14,10,6)})
    }
    for (const l of nodes) b.ring('cane.'+k+'.node.'+l.toFixed(3),'wood',cane.at(l),cane.radius(l)+.0004,.0011,
      {...bamboo,axis:cane.dir,n:b.detail(20,12,8),sides:b.detail(6,4,3)})
    // Saw cut at the top: the hollow ends at the next diaphragm.
    const r1=cane.radius(cane.lt)
    b.lathe('cane.'+k+'.cut','wood',[[r1,0],[r1*.55,0],[r1*.55,-.012],[0,-.012]],
      {axis:cane.dir,at:cane.at(cane.lt),n:b.detail(14,10,6),color:0x8f7748,dirt:.3})
  }
  // Lashing: five turns of twine around the crossing, knotted at the front.
  const r0=canes[0].radius(0),turns=5,count=turns*b.detail(16,10,6)
  const wrap=Array.from({length:count+1},(_,i)=>{
    const q=i/count,a=q*turns*tau,y=yg-.014+.028*q
    return around(Math.hypot(m.gorgeRadius,(y-yg)*s/c)+r0+.0016,a,y)
  })
  const twine={color:0x9c8458,wear:.3,dirt:.3}
  b.tube('lashing.wrap','cloth',wrap,.0014,{...twine,steps:count*2,sides:b.detail(6,4,3)})
  const knot=wrap.at(-1)
  b.ball('lashing.knot','cloth',add(knot,[0,0,.0012]),.0032,{...twine,n:b.detail(10,6,4)})
  if (!b.far) for (const [i,x] of [-.004,.005].entries()) {
    b.tube('lashing.tail.'+i,'cloth',[add(knot,[x*.3,0,.002]),add(knot,[x,-.012,.005]),add(knot,[x*1.5,-.032,.007]),
      add(knot,[x*1.2,-.046,.006])],.0012,{...twine,steps:b.detail(10,6,4),sides:4})
  }
  // Spreader: a wire hoop with one twisted eye round each cane.
  const zinc={color:0x9fa29a,dirt:.2,wear:.3}
  const P0=canes[0].at(ls),rho=Math.hypot(P0[0],P0[2]),re=canes[0].radius(ls),hoop=rho+re+.0048
  b.ring('spreader.hoop','zinc',[0,m.ringY,0],hoop,.0016,{...zinc,n:b.detail(48,32,16),sides:b.detail(6,4,4)})
  for (const [k,cane] of canes.entries()) {
    const p=cane.at(ls),u=unit([p[0],0,p[2]])
    b.ring('spreader.eye.'+k,'zinc',p,re+.0019,.0015,{...zinc,axis:cane.dir,n:b.detail(16,10,8),sides:b.detail(6,4,3)})
    if (!b.far) b.tube('spreader.twist.'+k,'zinc',[add(p,mul(u,re+.0026)),add(add(p,mul(u,re+.0036)),[0,.0016,0]),
      add(add(p,mul(u,re+.0044)),[0,-.0014,0]),add(p,mul(u,re+.0052))],.0011,{...zinc,steps:8,sides:4})
  }
}

// Single-row push seeder. The banded drive wheel turns a seed roller under the
// hopper through a round leather belt. The shoe opens the drill and a drag
// chain closes it. Lid hinged at the far edge, ash handles, folding-free stand.
function seedSower(b,m,plan) {
  const A=m.axle,f=sowerFrame(m),px=m.pulleyX,[ra,rc]=m.pulleys,Rr=m.roller,H=m.hinge,paint=paintOf(plan)
  const iron={color:0x46484a,wear:.25,dirt:(x,y)=>Math.min(1,.12+.6*(1-smooth(0,.15,y)))}
  const oxide={color:0x8a3a2a,wear:.3,dirt:(x,y)=>Math.min(1,.15+.5*(1-smooth(0,.2,y)))}
  const ash={color:0xb58a58,dirt:.12,wear:(x,y)=>Math.min(1,.1+.6*smooth(.7,.8,y))}
  const coat={color:paint,wear:(x,y)=>.12+.5*smooth(.43,.447,y),dirt:(x,y)=>Math.min(1,.1+.4*(1-smooth(.29,.36,y)))}
  b.rig='wheel'
  b.lathe('wheel.tyre','steel',[[.1235,-.02],[.1345,-.02],[.137,-.0175],[.137,.0175],[.1345,.02],[.1235,.02],[.1235,-.02]],
    {...iron,axis:X,at:A,n:b.detail(64,40,24),wear:.65,dirt:.55})
  for (let i=0;i<12;i++) {
    const q=i*tau/12
    b.box('wheel.cleat.'+i,'steel',add(A,[0,-.1385*Math.cos(q),.1385*Math.sin(q)]),[.034,.003,.01],
      {...iron,rot:[Math.PI-q,0,0],wear:.8,dirt:.6,radius:.0008})
  }
  for (let i=0;i<8;i++) {
    const q=(i+.5)*tau/8,d=[0,Math.cos(q),Math.sin(q)]
    b.rod('wheel.spoke.'+i,'paint',add(A,mul(d,.02)),add(A,mul(d,.1245)),.0045,{...oxide,n:b.detail(10,8,6)})
  }
  b.lathe('wheel.hub','steel',[[.0095,-.03],[.018,-.03],[.022,-.026],[.022,.026],[.018,.03],[.0095,.03],[.0095,-.03]],
    {...iron,axis:X,at:A,n:b.detail(24,16,8)})
  b.rod('wheel.sleeve','steel',add(A,[.03,0,0]),add(A,[px-.0025,0,0]),.013,{...iron,n:b.detail(16,10,6)})
  pulley(b,'wheel.pulley',[px,A[1],A[2]],ra,4,iron,oxide)
  b.rig='roller'
  b.rod('roller.shaft','steel',[-.047,Rr[1],Rr[2]],[.05,Rr[1],Rr[2]],.006,{...iron,n:b.detail(12,8,6)})
  b.rod('roller.collar','steel',[-.047,Rr[1],Rr[2]],[-.04,Rr[1],Rr[2]],.0095,{...iron,n:b.detail(12,8,6)})
  if (!b.far) b.rod('roller.setscrew','steel',[-.0435,Rr[1]+.009,Rr[2]],[-.0435,Rr[1]+.0125,Rr[2]],.0018,{...iron,n:6})
  pulley(b,'roller.pulley',[px,Rr[1],Rr[2]],rc,3,iron,oxide)
  b.rig='fixed'
  b.rod('axle','steel',[-.072,A[1],A[2]],[.072,A[1],A[2]],.0085,{...iron,n:b.detail(14,10,6)})
  for (const [i,s] of signs.entries()) {
    const B=f.beams[i],G=f.grips[i],dir=f.dirs[i],knee=[s*.06,B[1],B[2]]
    b.rod('axle.nut.'+s,'steel',[s*.063,A[1],A[2]],[s*.071,A[1],A[2]],.012,{...iron,n:6})
    b.rod('fork.boss.'+s,'steel',[s*.057,A[1],A[2]],[s*.063,A[1],A[2]],.017,{...iron,n:b.detail(16,10,6)})
    seg(b,'fork.lower.'+s,'steel',[s*.06,A[1],A[2]],add(knee,[0,.0017,.006]),[.006,.028],iron)
    seg(b,'fork.upper.'+s,'steel',add(knee,mul(dir,-.006)),add(knee,mul(dir,.09)),[.006,.028],iron)
    seg(b,'beam.'+s,'wood',B,add(G,mul(dir,-.035)),[.026,.04],ash)
    for (const t of [.03,.065]) {
      const P=add(B,mul(dir,t))
      b.rod('beam.bolt.'+s+'.'+t,'steel',[P[0]-s*.019,P[1],P[2]],[P[0]+s*.017,P[1],P[2]],.004,{...iron,n:8})
      if (!b.far) {
        b.ball('beam.bolt.head.'+s+'.'+t,'steel',[P[0]-s*.019,P[1],P[2]],[.0025,.006,.006],{...iron,n:8})
        b.rod('beam.bolt.nut.'+s+'.'+t,'steel',[P[0]+s*.013,P[1],P[2]],[P[0]+s*.0175,P[1],P[2]],.0065,{...iron,n:6})
      }
    }
    // Turned ash grip on a tenon, polished by hands at its widest part.
    b.lathe('grip.'+s,'wood',[[.012,0],[.0145,.004],[.0155,.02],[.017,.06],[.018,.09],[.0172,.102],[.013,.108],[0,.11]],
      {axis:dir,at:add(G,mul(dir,-.055)),n:b.detail(24,16,8),color:0x9c6c3e,wear:.9,dirt:.15})
    b.ring('grip.ferrule.'+s,'brass',add(G,mul(dir,-.032)),.0153,.0013,{axis:dir,n:b.detail(24,16,8),sides:4,color:0x9a7a42,wear:.5})
    // Stand leg bolted to the beam, a brace between the feet.
    const at=f.on(s,.17),top=[at[0]+s*.013,at[1],at[2]],foot=[s*m.stand[0],.008,m.stand[2]]
    b.rod('stand.leg.'+s,'steel',top,foot,.007,{...iron,n:b.detail(10,8,6)})
    b.box('stand.foot.'+s,'steel',[s*m.stand[0],.004,m.stand[2]],[.03,.008,.045],{...iron,radius:.002,dirt:.8})
    b.rod('stand.bolt.'+s,'steel',[at[0]-s*.016,at[1],at[2]],[at[0]+s*.022,at[1],at[2]],.004,{...iron,n:8})
    // Stay from the hopper side to the beam top.
    const P=f.on(s,-.03)
    b.rod('stay.'+s,'steel',[s*.0635,.4,-.09],add(P,[0,.0142,-.0138]),.0035,{...iron,n:b.detail(8,6,4)})
  }
  const brace=f.on(1,.2421)
  b.rod('stand.brace','steel',[-.147,.14,brace[2]],[.147,.14,brace[2]],.005,{...iron,n:b.detail(10,8,6)})
  const cross=f.on(1,.42)
  b.rod('crossbar','wood',[-(cross[0]-.005),cross[1],cross[2]],[cross[0]-.005,cross[1],cross[2]],.011,{...ash,n:b.detail(16,10,6)})
  // Housing on lugs to the forks. No front lug on the belt side.
  b.box('housing','steel',[0,Rr[1],-.115],[.07,.05,.09],{...iron,radius:.004})
  for (const s of signs) b.rod('housing.boss.'+s,'steel',[s*.035,Rr[1],Rr[2]],[s*.039,Rr[1],Rr[2]],.011,{...iron,n:b.detail(16,10,6)})
  for (const [s,z] of [[-1,-.155],[-1,-.075],[1,-.075]]) {
    b.box('housing.lug.'+s+'.'+z,'steel',[s*.047,.2375,z],[.028,.045,.01],{...iron,radius:.0015})
  }
  b.add('hopper','paint',squareShell([[.0265,.29,.0235,.004],[.075,.436,.064,.008],[.0768,.4385,.0658,.0098],
    [.0778,.4415,.0668,.0108],[.0772,.4442,.0662,.0102],[.0752,.4438,.0642,.0082],[.0738,.441,.0628,.0068],
    [.0735,.436,.0625,.0065],[.025,.292,.022,.0025]],b.detail(48,32,16)),{...coat,at:[0,0,-.12]})
  b.box('hinge.strap','steel',[0,.4375,-.1874],[.07,.013,.0012],{...iron,radius:.0004})
  b.rod('hinge.knuckle','steel',[-.04,H[1],H[2]],[.04,H[1],H[2]],.0035,{...iron,n:b.detail(12,8,6)})
  b.rod('hinge.pin','steel',[-.078,H[1],H[2]],[.078,H[1],H[2]],.0016,{...iron,n:6})
  b.tube('belt','rubber',beltLoop([A[2],A[1]],ra,[Rr[2],Rr[1]],rc,px,b.detail(16,10,6)),.0032,
    {closed:true,steps:b.detail(96,56,28),sides:b.detail(8,6,4),color:0x6b4426,wear:.4})
  // Shoe of two cheeks around the seed tube, clamped to a bar between the forks.
  const shoe=[[-.19,.035],[-.17,.016],[-.135,.012],[-.1,.014],[-.092,.03],[-.095,.1],[-.14,.1],[-.17,.07]].map(([z,y])=>[-z,y])
  for (const s of signs) b.plate('coulter.cheek.'+s,'steel',shoe,.004,{...iron,at:[s*.005,0,0],rot:side,
    wear:(x,y)=>.2+.7*(1-smooth(.012,.04,y)),dirt:.7})
  b.rod('coulter.nose','steel',[-.007,.03,-.183],[.007,.03,-.183],.0035,{...iron,n:8})
  seg(b,'coulter.shank','steel',[0,.095,-.098],[0,.226,-.1],[.006,.02],iron)
  b.rod('coulter.bar','steel',[-.066,.222,-.1],[.066,.222,-.1],.008,{...iron,n:b.detail(12,8,6)})
  b.box('coulter.clamp','steel',[0,.222,-.1],[.018,.024,.022],{...iron,radius:.002})
  b.rod('seed.tube','zinc',[0,.245,-.12],[0,.096,-.12],.008,{n:b.detail(12,8,6),color:0x8f9389,dirt:.4})
  b.ring('coulter.eye','steel',[0,.024,-.088],.004,.0013,{...iron,axis:X,n:b.detail(12,8,8),sides:4})
  chain(b,'chain',[[0,.02,-.086],[0,.0105,-.074],[0,.0018,-.058],[.006,.0018,-.032],[.012,.0018,0],[.004,.0018,.035],
    [-.008,.0018,.07],[-.006,.0018,.1]],()=>Y,{inner:[.014,.0065],wire:.0018,mat:'steel',color:0x3e3c38,dirt:.7,wear:.5})
  b.rig='lid'
  b.box('lid.sheet','paint',[0,.4468,-.1185],[.162,.0015,.137],{...coat,radius:.0006})
  b.box('lid.skirt.front','paint',[0,.4413,-.0503],[.162,.011,.0012],{...coat,radius:.0004})
  for (const s of signs) {
    b.box('lid.skirt.'+s,'paint',[s*.0806,.4413,-.1185],[.0012,.011,.137],{...coat,radius:.0004})
    b.rod('lid.knuckle.'+s,'steel',[s*.045,H[1],H[2]],[s*.075,H[1],H[2]],.0035,{...iron,n:b.detail(12,8,6)})
  }
  b.box('lid.tab','paint',[0,.4468,-.044],[.04,.0015,.014],{...coat,wear:.9})
  b.rod('lid.tab.roll','paint',[-.02,.4475,-.037],[.02,.4475,-.037],.002,{...coat,wear:.9,n:8})
  b.rig='fixed'
}
function pulley(b,id,at,r,spokes,iron,oxide) {
  const disc=r-.0048,big=r>.04,holes=[]
  for (let i=0;i<spokes;i++) {
    const q=i*tau/spokes
    holes.push(circle(disc*.2,b.detail(12,8,6),disc*.6*Math.cos(q),disc*.6*Math.sin(q)))
  }
  b.plate(id+'.web','paint',circle(disc,b.detail(32,20,12)),.005,{...oxide,holes,at,rot:side})
  for (const s of signs) b.ring(id+'.flange.'+s,'steel',add(at,[s*(big?.0055:.005),0,0]),r+.0005,big?.0018:.0015,
    {...iron,axis:X,n:b.detail(40,24,12),sides:b.detail(6,4,4)})
  b.rod(id+'.boss','steel',add(at,[-.004,0,0]),add(at,[.004,0,0]),big?.013:.0075,{...iron,n:b.detail(14,10,6)})
}

// Beech dibbing board for pricking out. Twenty-four tapered pegs on the seed
// tray pitch are wedged through the board; notches on the front edge line up
// the next press with the last row. Lifted by a turned bar on two posts.
function transplantBoard(b,m,plan) {
  const L=m.length,W=m.width,t=m.board,yb=m.peg,[nx,nz]=m.grid,r=.014
  const beech={color:0xc49a68,dirt:(x,y)=>Math.min(1,.12+.7*(1-smooth(yb-.002,yb+.004,y))),
    wear:(x,y,z)=>Math.min(1,.1+.4*smooth(yb+t-.001,yb+t,y)*(1-Math.min(1,Math.hypot(x,z)/.12)))}
  const steps=b.detail(5,3,2)
  const arc=(cx,cy,a0)=>Array.from({length:steps+1},(_,i)=>{const a=a0+Math.PI/2*i/steps;return [cx+r*Math.cos(a),cy+r*Math.sin(a)]})
  const front=[]
  for (let i=0;i<nx;i++) {
    const [x]=pegAt(m,i,0)
    front.push([x-.004,-W/2],[x,-W/2+.005],[x+.004,-W/2])
  }
  const outline=[...front,...arc(L/2-r,-W/2+r,-Math.PI/2),...arc(L/2-r,W/2-r,0),...arc(-L/2+r,W/2-r,Math.PI/2),...arc(-L/2+r,-W/2+r,Math.PI)]
  b.plate('board','wood',outline,t,{...beech,holes:[circle(.0065,b.detail(16,10,8),L/2-.022,0)],at:[0,yb+t/2,0],rot:flat})
  for (let i=0;i<nx;i++) for (let j=0;j<nz;j++) {
    const [x,z]=pegAt(m,i,j)
    b.lathe('peg.'+i+'.'+j,'wood',[[0,0],[.0016,.0005],[.003,.002],[.0045,.006],[.006,.016],[.0062,.026],[.0062,yb+t+.0004],
      [.0045,yb+t+.0006],[0,yb+t+.0006]],{at:[x,0,z],n:b.detail(16,12,8),color:0xd8b98a,wear:.3,
      dirt:(px,y)=>Math.min(1,.2+.75*(1-smooth(.004,.03,y)))})
    if (b.near) b.box('peg.wedge.'+i+'.'+j,'wood',[x,yb+t+.0007,z],[.0085,.0003,.0012],{color:0x5a3c22,radius:0,rot:[0,Math.PI/4,0]})
  }
  for (const s of signs) {
    b.lathe('handle.post.'+s,'wood',[[.012,0],[.0125,.003],[.0105,.008],[.0085,.03],[.0095,.05],[.011,.057],[0,.057]],
      {...beech,at:[s*.07,yb+t,0],n:b.detail(20,12,8),color:0xb9895a})
    if (!b.far) b.ball('handle.screw.'+s,'steel',[s*.07,yb-.0006,0],[.0042,.0012,.0042],{n:10,color:0x5a5850})
  }
  b.lathe('handle.bar','wood',[[0,-.09],[.0095,-.09],[.0128,-.087],[.0138,-.075],[.0142,0],[.0138,.075],[.0128,.087],
    [.0095,.09],[0,.09]],{axis:X,at:[0,.115,0],n:b.detail(24,16,8),color:0xb9895a,dirt:.08,
    wear:(x)=>.25+.6*(1-smooth(.02,.07,Math.abs(x)))})
}

// Root trainer rack. Four hinged zinc books of four deep ribbed cells stand on
// slats so roots air-prune at the open cell bottoms. The front book's leaf
// swings down on its bottom hinge to show the root balls without disturbing them.
function rootTrainer(b,m,plan) {
  const [nc,nb]=m.cells,y0=m.base,h=m.cell[1],yt=y0+h,hz=m.hinge[2],hy=m.hinge[1]
  const beech={color:0xa87b4e,wear:(x,y)=>.1+.4*smooth(.15,.17,y),dirt:(x,y)=>Math.min(1,.12+.6*(1-smooth(0,.04,y)))}
  const zinc={color:0xa7aaa0,wear:(x,y)=>.1+.5*smooth(yt-.004,yt,y),dirt:(x,y)=>Math.min(1,.12+.55*(1-smooth(y0,y0+.04,y)))}
  const frame=[[-.1,.0006],[-.068,.0006],[-.064,.004],[-.06,.014],[.06,.014],[.064,.004],[.068,.0006],[.1,.0006],
    [.1,.162],[.096,.1694],[-.096,.1694],[-.1,.162]].map(([z,y])=>[-z,y])
  for (const s of signs) {
    b.plate('frame.'+s,'wood',frame,.018,{...beech,holes:[slot(.06,.022,0,.14,b.detail(8,5,3))],at:[s*.103,0,0],rot:side,bevel:.0006})
    for (const z of [-.08,.08]) if (b.near) b.box('dowel.wedge.'+s+'.'+z,'wood',[s*.1148,.016,z],[.0006,.014,.0025],{color:0x5d4128,radius:0})
  }
  for (const z of [-.08,.08]) b.rod('dowel.'+z,'wood',[-.115,.016,z],[.115,.016,z],.008,{...beech,n:b.detail(14,10,6)})
  for (const x of [-.084,0,.084]) b.box('slat.'+x,'wood',[x,.032,0],[.012,.016,.2],{...beech,radius:.0015})
  b.rod('rail','wood',[-.112,.152,-.092],[.112,.152,-.092],.006,{...beech,n:b.detail(12,8,6)})
  for (let k=0;k<nb;k++) {
    const zc=bookZ(m,k),zh=zc+.0205
    b.box('book.'+k+'.back','zinc',[0,y0+h/2,zc-.0195],[.17,h,.001],{...zinc,radius:.0004})
    b.rod('book.'+k+'.roll','zinc',[-.085,yt,zc-.0195],[.085,yt,zc-.0195],.0012,{...zinc,n:6})
    for (let i=0;i<=nc;i++) b.box('book.'+k+'.fin.'+i,'zinc',[(i-nc/2)*m.pitch[0],y0+h/2,zc],[.0012,h,.038],{...zinc,radius:.0004})
    for (let i=0;i<nc;i++) b.box('book.'+k+'.plug.'+i,'earth',[cellX(m,i),y0+.0555,zc-.001],[.039,.108,.034],
      {color:0x3f2c1d,radius:.003,dirt:.3})
    for (const x of [-.03,.03]) b.rod('book.'+k+'.knuckle.'+x,'zinc',[x-.015,hy,zh],[x+.015,hy,zh],.0025,{...zinc,n:b.detail(10,8,6)})
    b.rod('book.'+k+'.pin','steel',[-.083,hy,zh],[.083,hy,zh],.001,{n:6,color:0x5a5a54})
    // Leaf: the front sheet with pressed root ribs facing into each cell.
    b.rig=k===0?'leaf':'fixed'
    b.box('book.'+k+'.leaf','zinc',[0,y0+h/2,zc+.0195],[.17,h,.001],{...zinc,radius:.0004})
    if (!b.far) for (let i=0;i<nc;i++) for (const d of [-.008,.008]) {
      b.rod('book.'+k+'.rib.'+i+'.'+d,'zinc',[cellX(m,i)+d,y0+.01,zc+.0185],[cellX(m,i)+d,yt-.01,zc+.0185],.0012,{...zinc,n:6})
    }
    b.box('book.'+k+'.tab','zinc',[0,yt+.001,zc+.0205],[.05,.008,.001],{...zinc,rot:[.45,0,0],radius:.0003,wear:.8})
    for (const x of [-.0625,0,.0625]) b.rod('book.'+k+'.leaf.knuckle.'+x,'zinc',[x-.0145,hy,zh],[x+.0145,hy,zh],.0025,{...zinc,n:b.detail(10,8,6)})
    b.rig='fixed'
  }
}
