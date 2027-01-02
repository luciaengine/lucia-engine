import { X, Y, Z, O, hinge, dir, point, unit } from '../math.js'

// Farmyard gear of central Europe around 1900. Carts, barrow and plough travel
// towards +Z. Leaned and hung tools expect their wall at -Z.
const signs=[-1,1]

export const specs = {
  // Plank barrow. lift raises the grips about the axle, roll is one turn of the wheel.
  woodenBarrow: {family:'garden',size:[.694,.726,1.761],state:{lift:0,roll:0},
    measures:{radius:.24,axle:[0,.24,.62],grip:[.285,.505,-.90],foot:[.268,0,-.47],swing:.34,planks:0,capacity:80}},
  // One-horse tip cart. The body turns on the axle, the tailboard hangs free.
  dungCart: {family:'garden',size:[1.664,1.2,3.285],state:{tip:0,load:0,roll:0,hitched:0},
    measures:{radius:.60,track:.68,floor:.748,bed:[.92,1.55],side:.38,tailZ:-.80,swing:.70,shaft:[.36,.80,2.42],prop:1.05,heap:.52,capacity:450}},
  // Beam plough on a two-wheeled fore-carriage. It turns the furrow to its right, -X.
  swingPlough: {family:'garden',size:[.814,.926,2.84],state:{roll:0},
    measures:{radius:.27,track:.30,axleZ:1.08,point:[.02,.005,.56],grip:[.20,.91,-1.12],hitch:[0,.30,1.66]}},
  // Village plough of the 18th century: straight plank for a mouldboard, all wood but share, coulter and tyres.
  plankPlough: {family:'garden',size:[.974,.997,3.051],state:{roll:0},
    measures:{radius:.36,track:.36,axleZ:1.16,point:[.02,.005,.60],grip:[.23,.98,-1.20],hitch:[0,.38,1.80]}},
  // Triangular harrow with wooden pegs, drawn by its point. Lies on the pegs.
  pegHarrow: {family:'garden',size:[1.285,.276,1.506],
    measures:{length:1.30,width:1.22,barY:.20,pegs:6}},
  // Lies on its tines. stand 1 leans it on its rear edge with the tines outwards.
  tineHarrow: {family:'garden',size:[1.02,.247,1.488],state:{stand:0},
    measures:{bars:4,pitch:.32,rows:5,rowPitch:.225,barY:.175,length:1.10,angle:1.78,bridle:.62}},
  // Lies on its tines. stand 1 leans the handle on a wall.
  dungFork: {family:'garden',size:[.233,.071,1.681],state:{stand:0},measures:{tines:4,end:[0,.018,-1.13],belly:[0,0,.36],tip:.55,angle:1.36}},
  hayRake: {family:'garden',size:[.74,.135,1.939],state:{stand:0},measures:{teeth:11,headZ:-.88,headY:.108,end:[0,.016,1.03],angle:1.38}},
  // hang 1 turns the scythe up and holds it below the blade ring on a wall hook.
  scythe: {family:'garden',size:[.953,.149,1.555],state:{hang:0},measures:{length:1.5,ring:[0,.022,.70],hook:[0,0,.60],clear:.32}},
  // swing 0 lies on the threshing floor, 1 is the raised stroke.
  flail: {family:'garden',size:[.06,.06,1.995],state:{swing:0},
    measures:{staff:1.32,club:.60,shaft:.017,radii:[.0235,.030],gap:.075,butt:[0,.0235,-1.02],raise:1.0,staffAngle:1.05,clubAngle:3.0}},
  // cut lowers the frame saw through the log and draws it to and fro.
  sawBuck: {family:'garden',size:[1.3,1.333,.962],state:{cut:.2},
    measures:{frameX:.30,logY:.808,radius:.118,length:1.30,cutX:.49,stroke:.13,strokes:4}},
  // turn is one turn of the stone.
  grindstone: {family:'garden',size:[.539,.951,.98],state:{turn:0},measures:{radius:.28,width:.085,axis:.675,crank:.17,grip:.30,water:.455}},
  // Trough hollowed from one trunk on two bearers.
  waterTrough: {family:'garden',size:[2.024,.505,.54],state:{fill:.75},measures:{base:.17,rim:.505,opening:[.86,.158],floor:.245,capacity:112}},
  // Stone well head. wind raises the bucket on the rope, the crank follows the drum.
  drawWell: {family:'garden',size:[1.973,2.446,1.538],state:{wind:.7},
    measures:{ring:[.42,.61],rim:.78,drum:[0,1.42,0],drumRadius:.085,rope:.010,bucket:.14,bail:.38,low:.10,travel:.76,crank:.27,gripX:.98}},
  // Double-sided rack with sloped rungs.
  hayRack: {family:'garden',size:[1.88,1.319,.899],state:{fill:.75},measures:{frameX:.85,low:.797,rail:[1.2525,.298],height:1.30,heap:.60,capacity:40}},
  // Hen house on posts. door slides the pop-hole board up.
  chickenCoop: {family:'garden',size:[1.46,1.638,1.681],state:{door:0},
    measures:{floor:.52,half:[.60,.40],eave:1.25,ridge:1.58,hole:[-.24,.55,.26],travel:.25,foot:[-.24,0,1.17]}},
  beeSkeps: {family:'garden',size:[2.135,1.583,.972],measures:{bench:.46,pitch:.56,skeps:3,radius:.20,height:.37}},
  // Pole tripod. load heaps hay from the lowest rungs to the apex.
  sheafStook: {family:'garden',size:[1.69,1.418,1.098],measures:{sheaves:8,pitch:.36,foot:.40,ridge:1.18,band:.62,butt:.15,tie:.095,ears:.19}},
  // Threshed straw in tied bundles, two on the floor and one across them.
  strawSheaf: {family:'garden',size:[1.62,.565,.66],measures:{sheaves:3,length:1.34,radius:.155,tie:.122,pitch:.31}},
  // Stuffed clothes on a driven stake. They face +Z, the archer aims along +X.
  scarecrow: {family:'garden',size:[1.747,1.87,.456],measures:{pole:.026,shoulder:1.44,neck:1.52,hem:.74,head:1.665,reach:.74,bow:0}},
  archerScarecrow: {family:'garden',size:[1.24,2.143,.456],measures:{pole:.026,shoulder:1.44,neck:1.52,hem:.74,head:1.665,reach:.70,bow:1.36}},
  // Cord with rags over three stakes. Set several end to end across a seedbed.
  ragLine: {family:'garden',size:[6.07,1.035,.087],measures:{span:6,height:1,sag:.11,rags:11}},
  dryingRack: {family:'garden',size:[1.885,2.431,1.987],state:{load:.9},measures:{foot:1.05,apex:2.12,rung:.52,radius:1.0,top:2.24,capacity:90}},
}

/** Rigid pose turned about axis and set down so that its lowest [x,y,z,radius] point touches y. */
function settle(axis,angle,points,[x,y,z]) {
  const f=hinge(axis,angle),low=Math.min(...points.map(p=>dir(f,p)[1]-(p[3]??0)))
  return {...f,origin:[x,y-low,z]}
}
/** Lowest points of the harrow: tine tips, bar ends and cross bars. */
const harrowHull=m=>[-1,1].flatMap(s=>[[0,0,s*.4875],[0,m.barY-.0275,s*m.length/2],[0,m.barY+.0275,s*m.length/2],[0,m.barY+.0625,s*.355]])

/** The harrow frame, also read by the chain that hangs from it. */
export const harrowFrame=(m,stand)=>settle(X,-stand*m.angle,harrowHull(m),[0,0,-.10*stand])

const poses = {
  woodenBarrow(m,state,{rigs,anchor,contact,box,access,spaces,result}) {
    const turn=state.roll*2*Math.PI
    rigs.frame=hinge(X,state.lift*m.swing,m.axle)
    rigs.wheel=hinge(X,turn,O,m.axle)
    contact('tyre',[0,0,m.axle[2]],'fixed',.025)
    for (const s of signs) {
      contact('leg.'+s,[s*m.foot[0],0,m.foot[2]],'frame',.022,state.lift===0)
      anchor('grip.'+s,'hand',[s*m.grip[0],m.grip[1],m.grip[2]+.06],'frame',[0,.16,-.987117],Y)
      box('leg.'+s,[s*.25,.21,-.44],[.06,.42,.10],'frame')
      box('shaft.'+s,[s*.265,.47,-.66],[.07,.10,.46],'frame')
    }
    anchor('axle','joint',m.axle,'fixed',X,Y)
    anchor('load','cargo',[0,.42,-.06],'frame',Y,Z)
    box('body',[0,.52,-.03],[.56,.38,.90],'frame')
    box('wheel',[0,m.radius,m.axle[2]],[.07,2*m.radius,2*m.radius])
    box('operator',[0,.85,-1.25],[.7,1.7,.7],'fixed',spaces)
    access(.6,1)
    result.travel=turn*m.radius
  },
  dungCart(m,state,{rigs,anchor,contact,surface,box,access,spaces,result}) {
    const a=state.tip*m.swing,axle=[0,m.radius,0],top=[0,m.floor+m.side-.02,m.tailZ-.012],turn=state.roll*2*Math.PI
    rigs.wheels=hinge(X,turn,axle)
    rigs.prop=hinge(X,state.hitched*1.45,[0,.70,.985])
    rigs.body=hinge(X,-a,axle)
    rigs.load=rigs.body
    rigs.tail=hinge(X,0,O,point(rigs.body,top))
    for (const s of signs) {
      contact('wheel.'+s,[s*m.track,0,0],'fixed',.035)
      anchor('shaft.'+s,'mount',[s*m.shaft[0],m.shaft[1],m.shaft[2]-.25],'fixed',Z,Y)
      box('wheel.'+s,[s*m.track,m.radius,0],[.24,2*m.radius,2*m.radius])
      box('shaft.'+s,[s*.39,.74,1.62],[.10,.18,1.6])
    }
    contact('prop',[0,0,m.prop],'fixed',.03,!state.hitched)
    anchor('load','cargo',[0,m.floor,0],'body',Y,Z)
    anchor('tail','outlet',[0,m.floor,m.tailZ],'body',[0,0,-1],Y)
    anchor('front','hand',[0,m.floor+m.side,.77],'body',Z,Y)
    surface('floor',[0,m.floor,0],[m.bed[0]-.06,m.bed[1]-.06],'body')
    box('body',[0,m.floor+m.side/2-.04,-.02],[1.06,m.side+.10,1.62],'body')
    box('team',[0,1,1.75],[1.1,2,1.8],'fixed',spaces)
    box('dump',[0,.7,-1.2],[1.4,1.4,1.2],'fixed',spaces)
    access(.8,1.2)
    result.tipAngle=a
    result.travel=turn*m.radius
    result.kilograms=state.load*m.capacity
  },
  plankPlough(m,state,tools) { poses.swingPlough(m,state,tools) },
  pegHarrow(m,state,{anchor,contact,surface,box,access}) {
    for (const s of signs) contact('peg.'+s,[s*(m.width/2-.03),0,-m.length/2+.06],'fixed',.012)
    contact('peg.front',[0,0,m.length/2-.10],'fixed',.012)
    anchor('eye','mount',[0,m.barY,m.length/2+.14],'fixed',Z,Y)
    surface('top',[0,m.barY+.035,-.3],[.6,.5],'fixed')
    box('frame',[0,m.barY/2+.03,0],[m.width+.1,m.barY+.06,m.length+.1])
    access(.6,1.2)
  },
  swingPlough(m,state,{rigs,anchor,contact,box,access,spaces,result}) {
    const turn=state.roll*2*Math.PI
    rigs.wheels=hinge(X,turn,O,[0,m.radius,m.axleZ])
    for (const s of signs) {
      contact('wheel.'+s,[s*m.track,0,m.axleZ],'fixed',.02)
      anchor('grip.'+s,'hand',[s*m.grip[0],m.grip[1],m.grip[2]+.06],'fixed',[0,.2,-1],Y)
      box('wheel.'+s,[s*m.track,m.radius,m.axleZ],[.14,2*m.radius,2*m.radius])
    }
    contact('heel',[.035,0,-.36],'fixed',.02)
    contact('sole',[.035,0,.34],'fixed',.02)
    anchor('share','edge',m.point,'fixed',Z,Y)
    anchor('hitch','mount',m.hitch,'fixed',Z,Y)
    box('body',[-.16,.22,.08],[.46,.42,.98])
    box('beam',[.02,.56,.42],[.10,.30,1.80])
    box('handles',[0,.66,-.80],[.48,.50,.68])
    box('ploughman',[0,.9,-1.5],[.8,1.8,.8],'fixed',spaces)
    box('team',[0,.9,2.6],[1.6,1.8,1.8],'fixed',spaces)
    access(.7,1.4)
    result.travel=turn*m.radius
  },
  tineHarrow(m,state,{rigs,anchor,contact,surface,box,access,result}) {
    const a=state.stand*m.angle
    rigs.frame=harrowFrame(m,state.stand)
    rigs.chain=rigs.fixed
    const flat=state.stand===0,up=state.stand===1
    for (const x of signs) for (const z of signs) contact('tine.'+x+'.'+z,[x*1.5*m.pitch,0,z*2*m.rowPitch+x*.0375],'frame',.006,flat)
    for (const x of signs) {
      contact('bar.'+x,[x*1.5*m.pitch,m.barY+.0275,-m.length/2],'frame',.02,up)
      contact('wall.'+x,[x*1.5*m.pitch,m.barY+.0275,m.length/2],'frame',.02,up,'wall',Y,Z)
      anchor('eye.'+x,'mount',[x*1.5*m.pitch,m.barY,m.length/2+.03],'frame',Z,Y)
    }
    anchor('lift','hand',[0,m.barY+.045,.33],'frame',X,Y)
    surface('top',[0,m.barY+.0625,0],[.9,.6],'frame')
    box('frame',[0,m.barY/2+.031,0],[1.04,m.barY+.063,1.12],'frame')
    access(.6,1.2)
    result.angle=a
  },
  dungFork(m,state,{rigs,anchor,contact,box,access}) {
    const [,r,z]=m.end
    rigs.tool=settle(X,state.stand*m.angle,[[0,r,z,r],[0,.0065,.36,.0065],[0,.022,.47,.006],[0,.0705,m.tip,.003]],[0,0,-.42*state.stand])
    const flat=state.stand===0,up=state.stand===1
    contact('handle',[0,0,z+.03],'tool',.01,flat)
    for (const s of signs) {
      contact('tine.'+s,[s*.108,0,.36],'tool',.006,flat)
      contact('tip.'+s,[s*.105,.0705,m.tip],'tool',.004,up)
    }
    contact('wall',[0,0,z+.02],'tool',.012,up,'wall',Y,Z)
    anchor('grip','hand',[0,r+.02,-.75],'tool',Z,Y)
    anchor('lower','hand',[0,.042,-.15],'tool',Z,Y)
    box('handle',[0,.035,-.48],[.05,.07,1.32],'tool')
    box('tines',[0,.04,.36],[.24,.08,.40],'tool')
    access(.6,.7)
  },
  hayRake(m,state,{rigs,anchor,contact,box,access}) {
    const [,r,z]=m.end
    rigs.tool=settle(X,state.stand*m.angle,[[0,.0015,z],[0,2*r-.0015,z],[0,0,m.headZ]],[0,0,-.75*state.stand])
    const flat=state.stand===0,up=state.stand===1
    contact('handle',[0,0,z],'tool',.01,flat||up)
    for (const s of signs) {
      contact('tooth.'+s,[s*.33,0,m.headZ],'tool',.005,flat)
      contact('wall.'+s,[s*.33,0,m.headZ],'tool',.005,up,'wall',Y,Z)
    }
    anchor('grip','hand',[0,.05,.55],'tool',Z,Y)
    anchor('head','support',[0,m.headY+.02,m.headZ],'tool',X,Y)
    box('handle',[0,.05,.26],[.05,.10,1.56],'tool')
    box('head',[0,.07,m.headZ+.12],[.74,.14,.42],'tool')
    access(.6,.9)
  },
  scythe(m,state,{rigs,anchor,contact,box,access}) {
    const t=state.hang,rise=m.clear*t
    const hull=[[0,.02,-.74,.02],[0,.02,.60,.02],[.80,.004,.46],[.4,.004,.74],[-.12,.15,-.68,.02],[-.12,.15,.0,.02]]
    rigs.tool=settle(unit([0,1,1]),t*Math.PI,hull,[0,rise,0])
    contact('butt',[0,0,-.70],'tool',.01,t===0)
    contact('ring',[0,0,.60],'tool',.01,t===0)
    contact('blade',[.55,0,.68],'tool',.01,t===0)
    contact('hook',m.hook,'tool',.006,t===1,'hook',Y,Z)
    anchor('upper','hand',[-.075,.13,-.66],'tool',Z,Y)
    anchor('lower','hand',[-.075,.13,0],'tool',Z,Y)
    anchor('edge','edge',[.42,.006,.63],'tool',[0,0,-1],Y)
    box('snath',[0,.03,0],[.06,.06,1.52],'tool')
    box('blade',[.42,.03,.62],[.90,.06,.34],'tool')
    box('grips',[-.05,.10,-.33],[.12,.16,.80],'tool')
    access(.7,1)
  },
  flail(m,state,{rigs,anchor,contact,box,access,spaces,result}) {
    const s=state.swing,a=s*m.staffAngle,b=s*m.clubAngle,[r,R]=m.radii
    // The staff rises from its butt. The club turns freely about the leather joint.
    rigs.staff=hinge(X,-a,O,[0,m.butt[1]+s*m.raise,m.butt[2]])
    const joint=point(rigs.staff,[0,0,m.staff+m.gap/2])
    rigs.club=hinge(X,-b,O,[joint[0],joint[1]+(R-r)*(1-s),joint[2]])
    contact('butt',[0,-r,.05],'staff',.008,!s)
    contact('staff',[0,-r,m.staff-.10],'staff',.008,!s)
    contact('club',[0,-R,m.gap/2+.10],'club',.012,!s)
    contact('tip',[0,-R,m.gap/2+m.club-.05],'club',.012,!s)
    anchor('rear','hand',[0,r,.12],'staff',Z,Y)
    anchor('front','hand',[0,r,.62],'staff',Z,Y)
    anchor('joint','joint',[0,0,0],'club',X,Y)
    box('staff',[0,0,m.staff/2],[2*r,2*r,m.staff],'staff')
    box('club',[0,0,m.gap/2+m.club/2],[2*R,2*R,m.club],'club')
    box('stroke',[0,1.4,.2],[1,2.8,3],'fixed',spaces)
    access(.6,1)
    result.clubAngle=b
  },
  sawBuck(m,state,{rigs,anchor,four,contact,box,access,spaces,result}) {
    const top=m.logY+m.radius,h=top-state.cut*(2*m.radius-.022),slide=m.stroke*Math.sin(state.cut*m.strokes*2*Math.PI)
    rigs.saw=hinge(Y,0,O,[m.cutX,h,slide])
    rigs.kerf=rigs.fixed
    four(m.frameX,.35)
    anchor('log','cargo',[-.2,top,0],'fixed',Y,X)
    for (const s of signs) anchor('saw.'+s,'hand',[0,.14,s*.40],'saw',[0,0,s],Y)
    for (const s of signs) box('frame.'+s,[s*m.frameX,.49,0],[.12,.98,.76])
    box('log',[0,m.logY,0],[m.length,.25,.25])
    box('saw',[0,.22,0],[.05,.46,.90],'saw')
    box('stroke',[m.cutX,1,0],[.5,1.6,2.4],'fixed',spaces)
    access(.8,1.3)
    result.cutY=h
    result.stroke=slide
  },
  grindstone(m,state,{rigs,anchor,contact,box,access,result}) {
    const a=state.turn*2*Math.PI
    rigs.stone=hinge(X,a,O,[0,m.axis,0])
    for (const x of signs) for (const z of signs) contact('leg.'+x+'.'+z,[x*.20,0,z*.46],'fixed',.02)
    anchor('crank','hand',[m.grip-.045,m.crank,0],'stone',X,Y)
    anchor('stone','support',[0,m.axis+m.radius,0],'fixed',Z,Y)
    box('frame',[0,.33,0],[.44,.66,1.04])
    box('stone',[0,m.axis+.02,0],[m.width,2*m.radius-.04,2*m.radius])
    box('crank',[.27,m.axis,0],[.10,.40,.40])
    access(.7,.8)
    result.crankAngle=a
  },
  waterTrough(m,state,{rigs,anchor,four,surface,box,access,result}) {
    rigs.water=rigs.fixed
    four(.62,.22)
    const depth=m.rim-.045-m.floor
    result.level=m.floor+state.fill*depth
    result.litres=state.fill*m.capacity
    anchor('inlet','fill',[-.6,m.rim,0],'fixed',Y,Z)
    for (const s of signs) anchor('end.'+s,'hand',[s*1.0,m.rim-.03,0],'fixed',[s,0,0],Y)
    surface('rim',[0,m.rim,0],[2.0,.44])
    box('trough',[0,(m.base+m.rim)/2,0],[2.0,m.rim-m.base,.46])
    for (const s of signs) box('bearer.'+s,[s*.62,.10,0],[.18,.20,.54])
    access(.8,2)
  },
  drawWell(m,state,{rigs,anchor,contact,surface,box,access,spaces,result}) {
    const lift=state.wind*m.travel,r=m.drumRadius+m.rope
    // The rope leaves the drum at +Z, so raising turns that side upwards.
    rigs.drum=hinge(X,-lift/r,O,m.drum)
    rigs.bucket=hinge(Y,0,O,[0,m.low+lift,r])
    rigs.rope=rigs.fixed
    for (let i=0;i<4;i++) contact('ring.'+i,[.5*Math.cos((i+.5)*Math.PI/2),0,.5*Math.sin((i+.5)*Math.PI/2)],'fixed',.05)
    for (const s of signs) {
      contact('post.'+s,[s*.70,0,0],'fixed',.05)
      box('post.'+s,[s*.70,1.0,0],[.12,2.0,.12])
    }
    anchor('crank','hand',[m.gripX-.06,m.crank,0],'drum',X,Y)
    anchor('bail','hand',[0,m.bail,0],'bucket',X,Y)
    anchor('water','fill',[0,.25,0],'bucket',Y,Z)
    surface('rim',[0,m.rim,.52],[.4,.14])
    box('ring',[0,m.rim/2,0],[2*m.ring[1],m.rim,2*m.ring[1]])
    box('drum',[0,m.drum[1],0],[1.30,.2,.2])
    box('roof',[0,2.15,0],[1.94,.52,1.48])
    box('crank',[m.gripX-.06,m.drum[1],0],[.14,.62,.62],'fixed',spaces)
    access(.8,1.2)
    result.lift=lift
    result.crankAngle=lift/r
    result.ropeEnd=m.low+lift+m.bail
  },
  hayRack(m,state,{rigs,anchor,four,box,access,result}) {
    rigs.hay=rigs.fixed
    four(m.frameX,.40)
    anchor('hay','cargo',[0,m.low+.04+m.heap*state.fill,0],'fixed',Y,Z)
    for (const s of signs) {
      anchor('rail.'+s,'hand',[0,m.rail[0],s*m.rail[1]],'fixed',X,Y)
      box('frame.'+s,[s*m.frameX,.65,0],[.12,1.3,.88])
    }
    box('rack',[0,1.03,0],[1.7,.54,.70])
    access(.8,1.8)
    result.kilograms=state.fill*m.capacity
  },
  chickenCoop(m,state,{rigs,anchor,contact,four,box,access,spaces,result}) {
    const [x,y]=m.hole,lift=state.door*m.travel,[hx,hz]=m.half
    rigs.door=hinge(Y,0,O,[0,lift,0])
    four(hx-.04,hz-.04)
    contact('ladder',m.foot,'fixed',.03)
    anchor('door','hand',[x,y+.29,hz+.05],'door',Z,Y)
    anchor('entry','outlet',[x,y,hz+.03],'fixed',Z,Y)
    anchor('keeper','hand',[hx+.03,.92,.16],'fixed',X,Y)
    box('house',[0,(m.floor+m.eave)/2,0],[2*hx+.06,m.eave-m.floor+.06,2*hz+.06])
    box('roof',[0,1.42,0],[1.46,.40,1.14])
    box('ladder',[x,.28,.80],[.22,.56,.74])
    box('keeper',[1.1,.9,0],[.9,1.8,.9],'fixed',spaces)
    access(.7,1.3)
    result.opening=lift
  },
  beeSkeps(m,s,{anchor,contact,surface,box,access,spaces}) {
    for (const x of signs) for (const [k,z] of [['rear',-.30],['front',.34]]) contact(k+'.'+x,[x*.94,0,z],'fixed',.03)
    for (let i=0;i<m.skeps;i++) {
      const x=(i-(m.skeps-1)/2)*m.pitch
      anchor('flight.'+i,'outlet',[x,m.bench+.03,m.radius+.05],'fixed',Z,Y)
      anchor('skep.'+i,'hand',[x,m.bench+m.height,.03],'fixed',Y,Z)
      box('skep.'+i,[x,m.bench+m.height/2,.03],[2*m.radius,m.height,2*m.radius])
    }
    surface('bench',[0,m.bench,.25],[1.7,.06])
    box('bench',[0,m.bench/2,.02],[1.96,m.bench,.62])
    box('roof',[0,1.42,.03],[2.14,.36,1.02])
    box('flight',[0,.9,1.1],[2,1.4,1.4],'fixed',spaces)
    access(.9,1.9)
  },
  scarecrow(m,state,{anchor,contact,box,access}) {
    contact('pole',[0,0,0],'fixed',m.pole)
    for (const s of signs) if (s>0||!m.bow) anchor('hand.'+s,'support',[s*m.reach,m.shoulder,0],'fixed',[s,0,0],Y)
    anchor('crown','support',[0,m.head+.19,0],'fixed',Y,Z)
    box('body',[0,1.1,0],[.5,.86,.36])
    box('head',[0,m.head+.05,0],[.38,.40,.38])
    box('arms',[m.bow?.1:0,m.shoulder,0],[m.bow?1.3:1.7,m.bow||.24,.3])
    access(.6,.9)
  },
  archerScarecrow(...a) { poses.scarecrow(...a) },
  ragLine(m,state,{anchor,contact,box,access}) {
    for (const s of [-1,0,1]) contact('stake.'+(s+1),[s*m.span/2,0,0],'fixed',.018)
    for (const s of signs) anchor('end.'+s,'mount',[s*m.span/2,m.height-.05,0],'fixed',[s,0,0],Y)
    box('line',[0,.55,0],[m.span+.05,1,.14])
    access(.6,.9)
  },
  sheafStook(m,state,{anchor,contact,box,access}) {
    const n=m.sheaves/2
    for (const s of signs) for (let i=0;i<n;i++) {
      const x=(i-(n-1)/2)*m.pitch
      contact('sheaf.'+i+'.'+s,[x,0,s*m.foot],'fixed',m.butt*.7)
      anchor('band.'+i+'.'+s,'hand',[x,m.band,s*(m.foot*(1-m.band/m.ridge)+m.tie)],'fixed',[0,0,s],Y)
    }
    box('stook',[0,.62,0],[n*m.pitch+.1,1.24,2*(m.foot+m.butt)])
    access(.7,1.4)
  },
  strawSheaf(m,state,{anchor,contact,surface,box,access}) {
    for (const x of signs) for (const z of signs) contact('sheaf.'+x+'.'+z,[x*.45,0,z*m.pitch/2],'fixed',.05)
    for (const s of signs) anchor('band.'+s,'hand',[-.10,m.radius+m.tie,s*m.pitch/2],'fixed',Y,X)
    anchor('top','hand',[-.10,.50,0],'fixed',Y,X)
    box('floor',[0,m.radius,0],[1.5,2*m.radius,.64])
    box('upper',[0,.42,0],[1.4,.26,.36])
    access(.7,1.4)
  },
  dryingRack(m,state,{rigs,anchor,contact,box,access,result}) {
    rigs.hay=rigs.fixed
    for (let i=0;i<3;i++) {
      const a=Math.PI/2+i*2*Math.PI/3
      contact('pole.'+i,[m.foot*Math.cos(a),0,m.foot*Math.sin(a)],'fixed',.03)
    }
    anchor('hay','cargo',[0,m.rung+(m.top-m.rung)*state.load,0],'fixed',Y,Z)
    anchor('apex','joint',[0,m.apex,0],'fixed',Y,Z)
    box('rack',[0,m.apex/2,.1],[1.6,m.apex,1.5])
    access(.8,1.6)
    result.kilograms=state.load*m.capacity
  },
}
export function pose(plan,state,api) {
  const describe=Object.hasOwn(poses,plan.kind)&&poses[plan.kind]
  if (!describe) throw new RangeError('Unknown farmstead object '+plan.kind)
  describe(plan.measures,state,api)
  return api.result
}

export const adjust={woodenBarrow:{planks:[0,9]}}
export function fit(plan) {
  if (plan.kind!=='woodenBarrow') return
  const m=plan.measures
  if (!Number.isInteger(m.planks)) throw new RangeError('Expected a whole number for planks')
}
