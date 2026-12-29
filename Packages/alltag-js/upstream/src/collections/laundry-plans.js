import { X, Y, Z, O, hinge } from '../math.js'

// Farm wash day, Südliche Weinstraße around 1980. Metres, +Y up, +Z towards
// the operator. Every rig here is shared one-to-one with src/collections/laundry.js.
const signs=[-1,1]
const tau=Math.PI*2

export const specs = {
  // Sizes are the measured visible extents of the near model at rest.
  washBoard: {family:'market',size:[.313,.028,.6],
    measures:{width:.31,length:.6,stile:[.032,.024],ribZone:[-.165,.171],ribPitch:.016,ribTop:.0215}},
  laundryTub: {family:'market',size:[.872,.275,.47],
    measures:{rim:[.37,.23],bottom:[.3,.17],depth:.27,floor:.0168,handleY:.232,handleReach:.425,capacity:52}},
  wringer: {family:'market',size:[.614,.481,.141],state:{crank:0,press:0,clamp:0},
    measures:{roller:[.036,.38],bottomAxis:[0,.2,0],gap:.012,frameX:.215,crankArm:.14,seat:.07,
      screwPitch:.004,clampTravel:.025,clampPitch:.003,clampY:.035}},
  // Width includes the spring arms lying on the outer faces of the legs.
  clothesPeg: {family:'market',size:[.012,.0135,.0735],state:{squeeze:0},
    measures:{length:.073,width:.0095,leg:.0065,pivot:[.004,.0065],open:.17}},
  pegBasket: {family:'market',size:[.267,.284,.172],state:{fold:0},
    measures:{basket:[.24,.135,.16],bailRise:.12,pivot:[.129,.135],pegs:3}},
  wickerHamper: {family:'market',size:[.643,.597,.452],state:{lid:0},
    measures:{bottom:[.5,.34],rim:[.56,.4],height:.54,lidRise:.035,open:1.9,capacity:95}},
  collapsibleAirer: {family:'market',size:[1.082,1.2,.868],state:{fold:0},
    measures:{panel:[.5,1.2],stile:[.032,.022],open:1,firstBar:.3,barPitch:.22,bars:4}},
  flatIron: {family:'market',size:[.106,.125,.194],
    measures:{sole:[.095,.165],trivetY:.022,body:.034,gripY:.112,mass:2.6}},
  sleeveBoard: {family:'market',size:[.52,.134,.15],
    measures:{length:.5,heel:.12,nose:.066,base:[.52,.15],height:.136,heelX:.2}},
  ironingBoard: {family:'market',size:[1.37,.831,.396],state:{fold:0},
    measures:{top:[1.22,.38],leg:1,open:.88,closed:.045,pivotX:.38,foot:.016,frames:[.32,.26],nose:-.66}},
  soapDish: {family:'market',size:[.148,.039,.101],
    measures:{rim:[.073,.05],base:[.052,.032],depth:.024,soap:[.085,.028,.055],insert:.011}},
  carpetBeater: {family:'market',size:[.288,.029,.804],
    measures:{lobe:[.128,.09],apex:-.376,grip:[.16,.4],gripRadius:.0143,cane:.0045}},
  // Depth includes the hanging loop at the heel of the stock.
  clothBrush: {family:'market',size:[.054,.048,.222],
    measures:{back:[.055,.205],stock:.022,bristle:.022,tufts:[4,16]}},
  washBoiler: {family:'market',size:[.663,.897,.732],state:{lid:0,door:0},
    measures:{radius:.28,height:.8,feet:.06,capacity:60,lidOpen:1.75,doorOpen:1.9,door:[.2,.16],doorY:.21,flue:[.62,.06]}}
}

// Ironing board scissor geometry. Both frames are equal and cross at
// mid-length, so the cross bolt stays on both frames throughout the fold.
export function scissor(m,fold) {
  const alpha=m.open+(m.closed-m.open)*fold
  const top=m.foot+m.leg*Math.sin(alpha)
  return {alpha,top,reach:m.leg*Math.cos(alpha)}
}
export function airerAngle(m,fold) { return m.open+(Math.PI-m.open)*fold }

export function pose(plan,state,{result,rigs,anchor,contact,four,box,surface,access,spaces}) {
  const {kind,measures:m,size}=plan

  if (kind==='washBoard') {
    const hx=m.width/2-m.stile[0]/2, ez=m.length/2-.012
    for (const s of signs) for (const e of signs) contact('stile.'+s+'.'+e,[s*hx,0,e*ez],'fixed',.014)
    box('board',[0,m.stile[1]/2,0],[m.width,m.stile[1],m.length])
    surface('ribs',[0,m.ribTop,(m.ribZone[0]+m.ribZone[1])/2],[m.width-2*m.stile[0],m.ribZone[1]-m.ribZone[0]])
    anchor('grip','hand',[0,m.stile[1]*.5,-m.length/2+.006],'fixed',[0,0,-1],Y)
    anchor('scrub','work',[0,m.ribTop,(m.ribZone[0]+m.ribZone[1])/2],'fixed',Y,Z)
    for (const s of signs) anchor('leg.'+s,'support',[s*hx,m.stile[1]/2,m.length/2],'fixed',Z,Y)
    box('scrub',[0,.13,(m.ribZone[0]+m.ribZone[1])/2],[m.width-.06,.21,m.ribZone[1]-m.ribZone[0]],'fixed',spaces)
    access(.5,.5)
  } else if (kind==='laundryTub') {
    // The pressed foot bead touches along an ellipse of 0.27 × 0.15 m.
    four(.27*Math.SQRT1_2,.15*Math.SQRT1_2)
    box('body',[0,m.depth/2,0],[2*m.rim[0]+.013,m.depth+.01,2*m.rim[1]+.013])
    for (const s of signs) {
      box('handle.'+s,[s*(m.handleReach-.02),m.handleY,0],[.06,.05,.13])
      anchor('handle.'+s,'hand',[s*(m.handleReach-.006),m.handleY,0],'fixed',[s,0,0],Y)
    }
    surface('floor',[0,m.floor,0],[2*m.bottom[0]*.82,2*m.bottom[1]*.82])
    anchor('fill','fill',[0,m.depth,0],'fixed',Y,Z)
    anchor('board','support',[0,m.floor,-m.bottom[1]*.4],'fixed',Y,Z)
    anchor('rim','edge',[0,m.depth+.006,m.rim[1]+.006],'fixed',Z,Y)
    result.capacity=m.capacity
    access(.6,.8)
  } else if (kind==='wringer') {
    const [r]=m.roller, ax=m.bottomAxis, turn=state.crank*tau
    const drop=m.gap*state.press, top0=[0,ax[1]+2*r+m.gap,0], top=[0,top0[1]-drop,0]
    rigs.bottomRoller=hinge(X,turn,ax,ax)
    rigs.topRoller=hinge(X,-turn,top0,top)
    rigs.pressBlock=hinge(Y,0,O,[0,-drop,0])
    rigs.screw=hinge(Y,-drop/m.screwPitch*tau,O,[0,-drop,0])
    const travel=state.clamp*m.clampTravel
    for (const s of signs) {
      const axis=[s*m.frameX,m.clampY,0]
      rigs['clamp.'+s]=hinge(Z,-travel/m.clampPitch*tau,axis,[axis[0],axis[1],-travel])
      contact('jaw.'+s+'.inner',[s*m.frameX,0,-.042],'fixed',.012)
      contact('jaw.'+s+'.outer',[s*m.frameX,0,.042],'fixed',.012)
      anchor('clamp.'+s,'hand',[s*m.frameX,m.clampY,.079],'clamp.'+s,Z,Y)
      box('bracket.'+s,[s*m.frameX,m.seat/2,0],[.05,m.seat,.1])
      box('side.'+s,[s*m.frameX,(m.seat+.4)/2,0],[.018,.4-m.seat,.07])
    }
    const nip=ax[1]+r+(m.gap-drop)/2
    anchor('crank','hand',[.31,ax[1]+m.crankArm,0],'bottomRoller',X,Y)
    anchor('screw','hand',[0,.481,0],'screw',Y,Z)
    anchor('rim','mount',[0,m.seat,0],'fixed',Y,Z)
    anchor('nip','feed',[0,nip,-.07],'fixed',Z,Y)
    box('rollers',[0,ax[1]+r+m.gap/2,0],[2*m.frameX,4*r+m.gap,2*r+.01],'pressBlock')
    box('crossbar',[0,.415,0],[.47,.03,.05])
    box('screw',[0,.45,0],[.1,.06,.02],'screw')
    box('crank',[.31,ax[1]+m.crankArm/2,0],[.11,m.crankArm+.03,.03],'bottomRoller')
    box('crank',[.31,ax[1],0],[.13,2*m.crankArm+.04,2*m.crankArm+.04],'fixed',spaces)
    box('feed',[0,nip,-.2],[.4,.16,.24],'fixed',spaces)
    access(.55,.6)
    result.gap=m.gap-drop
    result.rollerTurn=turn
    result.clampGap=.034-.005-travel
  } else if (kind==='clothesPeg') {
    const angle=state.squeeze*m.open, pivot=[0,m.pivot[1],m.pivot[0]]
    rigs.jaw=hinge(X,angle,pivot,pivot)
    contact('leg.jaw',[0,0,-.03],'fixed',.004)
    contact('leg.handle',[0,0,.03],'fixed',.004)
    anchor('pinch','hand',[0,2*m.leg,.03],'jaw',Z,Y)
    anchor('thumb','hand',[0,0,.03],'fixed',Z,[0,-1,0])
    anchor('clip','clip',[0,m.leg,-m.length/2],'fixed',[0,0,-1],Y)
    box('peg',[0,m.leg/2,0],[m.width,m.leg,m.length])
    box('jaw',[0,m.leg*1.5,0],[m.width,m.leg,m.length],'jaw')
    box('pinch',[0,.03,.03],[.05,.06,.05],'fixed',spaces)
    access(.12,.08)
    result.opening=(m.length/2+m.pivot[0])*Math.sin(angle)
    // Handle faces sit 3.4 mm below the leg line each, 6.8 mm apart at rest.
    result.handleGap=.0068-(m.length/2-m.pivot[0])*Math.sin(angle)
  } else if (kind==='pegBasket') {
    const [w,h,d]=m.basket, pivot=[0,m.pivot[1],0]
    rigs.bail=hinge(X,-state.fold*Math.PI/2,pivot,pivot)
    four(w/2-.008,d/2-.008)
    box('basket',[0,h/2,0],[w+.01,h+.005,d+.01])
    box('bail',[0,h+m.bailRise*.6,0],[2*m.pivot[0]+.01,m.bailRise*1.2+.04,.03],'bail')
    anchor('bail','hand',[0,h+m.bailRise,0],'bail',X,Y)
    // Inner crown of the formed S-hook, where a line or nail bears.
    anchor('hook','mount',[0,h+m.bailRise+.0235,-.012],'bail',X,Y)
    anchor('pegs','cargo',[0,.006,0],'fixed',Y,Z)
    for (let i=0;i<m.pegs;i++) anchor('peg.'+i,'clip',[(i-(m.pegs-1)/2)*.072,h,d/2],'fixed',Y,Z)
    box('swing',[0,h+.05,-.05],[w,.2,.3],'fixed',spaces)
    access(.4,.4)
  } else if (kind==='wickerHamper') {
    const angle=state.lid*m.open, pivot=[0,m.height,-m.rim[1]/2]
    rigs.lid=hinge(X,-angle,pivot,pivot)
    // On the p=5 foot track of 0.242 × 0.162 m semi-axes.
    four(.21,.1416)
    box('body',[0,m.height/2,0],[m.rim[0]+.01,m.height,m.rim[1]+.01])
    box('lid',[0,m.height+m.lidRise/2+.008,0],[m.rim[0]+.02,m.lidRise+.03,m.rim[1]+.02],'lid')
    for (const s of signs) anchor('handle.'+s,'hand',[s*(m.rim[0]/2+.02),m.height-.07,0],'fixed',[s,0,0],Y)
    anchor('lid','hand',[0,m.height+.012,m.rim[1]/2+.022],'lid',Z,Y)
    if (state.lid>.55) {
      anchor('mouth','cargo',[0,m.height,0],'fixed',Y,Z)
      surface('floor',[0,.03,0],[m.bottom[0]-.08,m.bottom[1]-.08])
    }
    box('lid',[0,m.height+.26,-m.rim[1]/2-.1],[m.rim[0]+.04,.55,.45],'fixed',spaces)
    access(.55,.7)
    result.open=state.lid>.55
  } else if (kind==='collapsibleAirer') {
    const [w,h]=m.panel, angle=airerAngle(m,state.fold), off=m.stile[1]/2+.0015
    const pl=[-w/2,0,off], pr=[w/2,0,-off]
    rigs.leftPanel=hinge(Y,angle,pl,pl)
    rigs.rightPanel=hinge(Y,angle,pr,pr)
    const sx=m.stile[0]/2, gap=.003
    for (const s of signs) contact('foot.centre.'+s,[s*(w/2-sx),0,0],'fixed',.014)
    for (const [side,rig,sg] of [['left','leftPanel',-1],['right','rightPanel',1]]) {
      const zc=-sg*off
      contact('foot.'+side+'.inner',[sg*(w/2+gap+sx),0,0],rig,.014)
      contact('foot.'+side+'.outer',[sg*(w/2+gap+w-sx),0,0],rig,.014)
      box('panel.'+side,[sg*(w+gap),h/2,0],[w,h,m.stile[1]],rig)
      anchor('hinge.'+side,'joint',[sg*w/2,h*.5,zc],'fixed',Y,Z)
      for (let i=0;i<m.bars;i++) anchor('bar.'+side+'.'+i,'hang',[sg*(w+gap),m.firstBar+i*m.barPitch+.008,0],rig,[sg,0,0],Y)
    }
    box('panel.centre',[0,h/2,0],[w,h,m.stile[1]])
    for (let i=0;i<m.bars;i++) anchor('bar.centre.'+i,'hang',[0,m.firstBar+i*m.barPitch+.008,0],'fixed',X,Y)
    anchor('carry','hand',[0,h-.012,0],'fixed',X,Y)
    box('fold',[0,h/2,0],[2.1*w,h,2*w],'fixed',spaces)
    access(.6,1.1)
    result.openAngle=angle
  } else if (kind==='flatIron') {
    for (const [id,p] of [['foot.point',[0,0,.072]],['foot.heel.-1',[-.036,0,-.058]],['foot.heel.1',[.036,0,-.058]]]) contact(id,p,'fixed',.006)
    box('trivet',[0,m.trivetY/2,0],[.11,m.trivetY,.18])
    box('iron',[0,m.trivetY+m.body/2,0],[m.sole[0],m.body,m.sole[1]])
    box('handle',[0,(m.trivetY+m.body+m.gripY+.012)/2,-.004],[.03,m.gripY+.012-m.trivetY-m.body,.13])
    anchor('grip','hand',[0,m.gripY,-.004],'fixed',Z,Y)
    anchor('sole','work',[0,m.trivetY,0],'fixed',[0,-1,0],Z)
    anchor('point','work',[0,m.trivetY+.006,m.sole[1]/2],'fixed',Z,Y)
    box('lift',[0,.2,0],[.14,.16,.24],'fixed',spaces)
    access(.45,.45)
    result.mass=m.mass
  } else if (kind==='sleeveBoard') {
    const [bl,bw]=m.base
    for (const s of signs) for (const e of signs) contact('felt.'+s+'.'+e,[s*(bl/2-.03),0,e*(bw/2-.03)],'fixed',.009)
    box('base',[0,.012,0],[bl,.024,bw])
    box('board',[0,m.height-.012,0],[m.length,.024,m.heel])
    box('post',[m.heelX,m.height/2,0],[.07,m.height,.06])
    surface('pad',[-.02,m.height,0],[m.length-.08,m.nose])
    anchor('carry','hand',[m.heelX,m.height*.55,0],'fixed',[0,0,1],Y)
    anchor('sleeve','cargo',[-m.length/2+.01,m.height-.012,0],'fixed',[-1,0,0],Y)
    box('sleeve',[-.06,m.height*.55,0],[m.length-.16,m.height*.6,.2],'fixed',spaces)
    access(.45,.55)
  } else if (kind==='ironingBoard') {
    const k=scissor(m,state.fold), k0=scissor(m,0), lift=k.top-k0.top
    const pa0=[m.pivotX,k0.top,0], pa=[m.pivotX,k.top,0], fb=[m.pivotX,m.foot,0]
    rigs.board=hinge(Y,0,O,[0,lift,0])
    rigs.legA=hinge(Z,k.alpha-m.open,pa0,pa)
    rigs.legB=hinge(Z,m.open-k.alpha,fb,fb)
    const [outer,inner]=m.frames
    for (const s of signs) {
      contact('foot.a.'+s,[m.pivotX-k.reach,0,s*outer/2],'fixed',.016)
      contact('foot.b.'+s,[m.pivotX,0,s*inner/2],'fixed',.016)
    }
    // Pivot tube, 16 mm to the underside, 16 mm board and 12 mm felt pad.
    const bt=k0.top+.044, mid=[m.pivotX-k0.reach/2,m.foot+m.leg*Math.sin(m.open)/2,0]
    box('board',[m.nose+m.top[0]/2+.04,bt-.012,0],[m.top[0]+.08,.04,m.top[1]],'board')
    box('legs',[m.pivotX-k.reach/2,(k.top+.04)/2,0],[k.reach+.06,k.top,outer+.03])
    surface('cover',[m.nose+m.top[0]/2,bt,0],[m.top[0]-.1,m.top[1]-.06],'board')
    anchor('cross','joint',[mid[0],mid[1],outer/2+.012],'legA',Z,Y)
    anchor('carry','hand',[0,bt-.02,m.top[1]/2],'board',Z,Y)
    anchor('rest','support',[m.nose+m.top[0]+.075,bt-.012,0],'board',Y,X)
    anchor('nose','cargo',[m.nose+.02,bt-.01,0],'board',[-1,0,0],Y)
    box('iron',[0,bt+.35,.15],[1.2,.7,.5],'board',spaces)
    access(.7,1.3)
    result.height=bt+lift
    result.legAngle=k.alpha
  } else if (kind==='soapDish') {
    four(m.base[0]*.7,m.base[1]*.7)
    box('dish',[0,m.depth/2,0],[2*m.rim[0]+.004,m.depth+.003,2*m.rim[1]+.004])
    box('soap',[0,m.insert+m.soap[1]/2,0],m.soap)
    surface('insert',[0,m.insert,0],[2*m.base[0],2*m.base[1]])
    anchor('soap','cargo',[0,m.insert+m.soap[1],0],'fixed',Y,Z)
    anchor('rim','hand',[m.rim[0]+.002,m.depth,0],'fixed',X,Y)
    box('reach',[0,.09,0],[.18,.08,.14],'fixed',spaces)
    access(.3,.3)
  } else if (kind==='carpetBeater') {
    contact('grip',[0,0,m.grip[1]-.02],'fixed',.012)
    // The pretzel head lies flat: outer apex and the outermost lobe points.
    contact('apex',[0,0,m.apex],'fixed',.005)
    for (const s of signs) contact('lobe.'+s,[s*m.lobe[0],0,-m.lobe[1]],'fixed',.005)
    box('head',[0,.01,(m.apex+.03)/2],[size[0],.02,.03-m.apex])
    box('grip',[0,m.gripRadius,(m.grip[0]+m.grip[1])/2],[.032,2*m.gripRadius,m.grip[1]-m.grip[0]+.02])
    anchor('grip','hand',[0,m.gripRadius,(m.grip[0]+m.grip[1])/2+.02],'fixed',[0,0,-1],Y)
    anchor('eye','mount',[0,m.gripRadius,m.grip[1]+.012],'fixed',Z,Y)
    anchor('strike','work',[0,.009,-.16],'fixed',[0,-1,0],[0,0,-1])
    box('swing',[0,.35,-.15],[.4,.7,.9],'fixed',spaces)
    access(.6,.6)
  } else if (kind==='clothBrush') {
    const [w,l]=m.back
    for (const s of signs) for (const e of signs) contact('tufts.'+s+'.'+e,[s*(w/2-.008),0,e*(l/2-.016)],'fixed',.006)
    box('bristles',[0,m.bristle/2,0],[w-.004,m.bristle,l-.012])
    box('back',[0,m.bristle+m.stock/2+.002,0],[w,m.stock+.004,l])
    anchor('grip','hand',[0,m.bristle+m.stock+.004,0],'fixed',Z,Y)
    anchor('bristles','work',[0,0,0],'fixed',[0,-1,0],Z)
    anchor('eye','mount',[0,m.bristle+m.stock*.5,-l/2-.008],'fixed',[0,0,-1],Y)
    box('stroke',[0,.06,0],[.12,.12,.4],'fixed',spaces)
    access(.4,.4)
  } else if (kind==='washBoiler') {
    const r=m.radius, h=m.height
    const lid=state.lid*m.lidOpen, door=state.door*m.doorOpen
    // Lid pin on lugs behind the rim; door pin just left of the firing opening.
    const lp=[0,h+.012,-r-.022], dp=[-m.door[0]/2-.015,m.doorY,r+.017]
    rigs.lid=hinge(X,-lid,lp,lp)
    rigs.door=hinge(Y,-door,dp,dp)
    for (const a of [Math.PI/6,5*Math.PI/6,3*Math.PI/2]) {
      contact('foot.'+Math.round(a*100),[r*.86*Math.cos(a),0,r*.86*Math.sin(a)],'fixed',.022)
    }
    box('body',[0,h/2,0],[2*r+.02,h,2*r+.02])
    box('lid',[0,h+.045,0],[2*r,.09,2*r],'lid')
    box('door',[0,m.doorY,r+.022],[m.door[0]+.03,m.door[1]+.03,.025],'door')
    box('flue',[0,m.flue[0],-r-.06],[.13,.13,.13])
    anchor('lid','hand',[0,.885,0],'lid',X,Y)
    anchor('door','hand',[m.door[0]/2-.02,m.doorY-.058,.318],'door',Z,Y)
    if (state.lid>.5) anchor('fill','fill',[0,h-.01,0],'fixed',Y,Z)
    anchor('tap','outlet',[.07,.35,r+.034],'fixed',[0,-1,0],Z)
    anchor('flue','mount',[0,m.flue[0],-r-.12],'fixed',[0,0,-1],Y)
    anchor('stoke','fill',[0,m.doorY,r],'fixed',[0,0,-1],Y)
    for (const s of signs) anchor('handle.'+s,'hand',[s*(r+.045),.62,0],'fixed',[s,0,0],Y)
    box('door',[-.05,m.doorY,r+.13],[.32,.24,.24],'fixed',spaces)
    box('lid',[0,h+.3,-r],[2*r,.6,.4],'fixed',spaces)
    access(.7,.8)
    result.capacity=m.capacity
  } else throw new RangeError('Unknown laundry object '+kind)
  return result
}
