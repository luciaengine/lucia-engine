import { X, Y, Z, O, hinge, point } from '../math.js'
import { bucketMeasures, bucketPose } from '../cooperage-plans.js'

// The mouths face -X. The two broad hoops carry the baskets on the bank.
const signs=[-1,1]
const trap={length:1,radius:.15,mouth:.129,throat:.032,bearings:[-.335,.045]}
const net={length:3,depth:1.25,corks:12,leads:24,cork:.04,sinker:.012}
const {sin,cos,PI}=Math
const mix=(a,b,t)=>a+t*(b-a)
// The same head, mesh and weighted foot hang in three bays or lie in
// three folds. Use arc length along both returns of the folded headrope.
export function netPoint(m,u,v,detail=1) {
  if(m.rail) {
    const bay=Math.max(0,Math.min(2,Math.floor(3*u))),t=3*u-bay
    const sag=[.115,.167,.092][bay]*4*t*(1-t),slack=sin(PI*u)
    const x=m.length*(u-.5)+v*(.048*sin(PI*3*u+.36)-.06*(2*u-1))
    const y=m.rail-.063-sag-v*(m.depth-.07+.04*slack+.063*sin(PI*u*3+.4))
    const z=.086+slack*(.038*sin(12*u+2*v)+v*.057*sin(30*u-2*v))+.018*v
    return [x,y,z]
  }
  const R=.05,L=(m.length-2*PI*R)/3,s=u*m.length,k=PI*R
  let x=s-L/2,h=0
  if(s>L&&s<L+k) {
    const a=(s-L)/R
    x=L/2+R*sin(a);h=R*(1-cos(a))
  } else if(s>=L+k&&s<2*L+k) {
    x=1.5*L+k-s;h=2*R
  } else if(s>=2*L+k&&s<2*(L+k)) {
    const a=(s-2*L-k)/R
    x=-L/2-R*sin(a);h=R*(3-cos(a))
  } else if(s>=2*(L+k)) {
    x=s-2*(L+k)-L/2;h=4*R
  }
  // Three uneven passes of the headrope. Let the line sink onto the
  // boards between discs, leaving the short section in each bore straight.
  const head=Math.exp(-14*v),foot=Math.exp(-18*(1-v)),a=sin(PI*v)
  const sag=.023*cos(PI*m.corks*u)**4
  const bottom=.0038+(m.cork-.0038-sag)*head+(m.sinker-.0038)*foot
  const X=.882*x+.057*sin(6.6*u+2*v)+.04*a*sin(9*v+3*x)+.016*a*cos(15*x-6*v+23*h)
  const z=.194-.437*v+.041*sin(6*x+3*v)+.028*sin(16*x-5*v)+.022*sin(23*u+7*v)
    +h*(1.035+.15*cos(8*x-1))*Math.exp(-6*v)
  const Z=z+foot*(-.243+.044*sin(6*X+3)+.022*sin(16*X-3)+.035*sin(33*X+1.35)-h*.53-z)
  // Shape the ridges in board coordinates. The next layer drapes over
  // the previous one, with a different take-up at each return.
  const ridge=sin(28*Z+4*X+.98*sin(11*X+7*Z)+.32*sin(21*X-5*Z))
  // On a sparse cut average the short creases into the broad folds.
  const roll=.028*sin(14*X-9*Z)+.019*cos(23*X+8*Z)
  const fold=roll+mix(.035+.031*cos(10*Z-7*X),.078*ridge*ridge,detail)
  const lift=.177+.076*cos(10*X+8*Z)+.07*sin(8*X+24*Z)
  const crown=Math.max(.08,1.04-1.83*X*X-2.9*Z*Z)
  return [X,bottom+a**.72*crown*(.025+Math.max(-.024,fold)+h*lift),Z]
}
export const corkAt=(m,i)=>netPoint(m,(i+.5)/m.corks,0)
export const leadAt=(m,i)=>netPoint(m,(i+.5)/m.leads,1)
export function rackSeats(m) {
  const c=cos(m.lean),s=sin(m.lean)
  // The aft tangent of every shaft meets the same upper bearing.
  return ['port','starboard','hook','punt'].map((name,i)=>{
    const r=[.025,.025,.016,.023][i],x=(i-1.5)*m.pitch
    const base=[x,m.sill+s*r,.04+r/c+(m.rail+.043-m.sill-r*s)*s/c]
    return {name,r,x,base,axis:[0,c,-s],front:[0,s,c]}
  })
}
// Lay each iron on its actual points of support. The stock bears on its
// lower arris. A four-prong grapnel bears on two tips and a ring instead.
export function anchorBed(m) {
  const grapnel=!m.stock
  // The weight of the ring takes up the play on the downhill side of the eye.
  const ringX=-m.shank/2-m.ring-(grapnel?.003:.0024)
  const heel=grapnel?[ringX-m.ring,-.0054,0]:[-.412,-.048,0]
  const tip=grapnel?[.070,-m.spread/Math.sqrt(8)-.0006,0]:[.176,-m.spread/2,0]
  const angle=Math.atan2(heel[1]-tip[1],tip[0]-heel[0])
  const frame=hinge(Z,angle,heel,[heel[0],0,0])
  return {heel,tip,frame,ringX}
}
export const stackTie=.005
export const boardFrame=m=>hinge(X,-m.slope,O,m.board)
export function trapCentres(m) {
  const r=m.radius,h=r+stackTie
  return [[0,h,-r],[0,h,r],[0,h+Math.sqrt(3)*r,0]]
}

// Five hazel hoops, both throats and the tied cod end lie on one centre line.
export function fykeRings(m) {
  const {length:L,diameter:D,hoop}=m
  return [1,.92,.82,.71,.60].map((k,i)=>{
    const r=D*k/2-hoop
    return {x:-L/2+hoop+i*m.pitch,r,y:r+hoop}
  })
}
export const throatOf=(m,i)=>[fykeRings(m)[i].x+.325,.128-i*.016,0]

export const specs={
  eelTrap:{family:'street',size:[1.027,.30,.30],measures:{...trap}},
  fykeNet:{family:'street',size:[2.31,.453,.486],measures:{length:2.15,diameter:.45,hoop:.0075,pitch:.43,throat:[.049,.034],tie:[1.007,.034,0]}},
  fishTrapStack:{family:'street',size:[1.027,.581,.62],measures:{...trap,count:3}},
  fishBasket:{family:'street',size:[.40,.25,.276],state:{lid:0},
    measures:{hinge:[0,.224,-.117],foot:[.16,.108],flat:.14,rim:[.169,.114],slot:[.061,.026],height:.214,belly:[.184,.134]}},
  fishCrate:{family:'street',size:[.60,.15,.4],
    measures:{width:.60,depth:.4,height:.15,bedding:.092,fish:[.314,.346,.285]}},
  dryingNet:{family:'street',size:[3.43,1.94,.84],measures:{...net,rail:1.83,posts:1.59}},
  heapedNet:{family:'street',size:[1.003,.185,.962],measures:{...net}},
  corkFloat:{family:'street',size:[.032,.08,.08],measures:{radius:.04,bore:.007,length:.032}},
  glassFloat:{family:'street',size:[.131,.189,.131],measures:{radius:.0635,centre:.066,cord:.00235,eye:.186}},
  stockAnchor:{family:'street',size:[1.015,.416,.82],measures:{shank:.914,stock:.82,spread:.426,ring:.047}},
  grapnel:{family:'street',size:[.491,.296,.311],measures:{shank:.432,spread:.432,ring:.031}},
  oarRack:{family:'street',size:[1.36,4.03,1.02],
    measures:{rail:1.75,sill:.129,lean:.228,pitch:.257,width:1.36,pole:4}},
  washingPlank:{family:'street',size:[.783,.346,1.001],state:{bail:0},
    measures:{...bucketMeasures,length:1,width:.4,thick:.038,slope:.086,cleats:[-.334,.354],
      board:[-.192,.088,0],pail:[.221,0,.18]}},
}

const poses={
  eelTrap(m,s,{contact,anchor,box,access}) {
    for(const x of m.bearings)contact('hoop.'+x,[x,0,0],'fixed',.008)
    anchor('mouth','inlet',[-m.length/2,m.radius,0],'fixed',[-1,0,0],Y)
    anchor('stopper','hand',[.515,m.radius,0],'fixed',X,Y)
    anchor('tie','mount',[m.bearings[0],2*m.radius,0],'fixed',X,Y)
    box('body',[0,m.radius,0],[m.length,.30,.30])
    access(.52,1)
  },
  fykeNet(m,s,{contact,anchor,box,access}) {
    const rings=fykeRings(m)
    rings.forEach(({x,y},i)=>{
      contact('hoop.'+i,[x,0,0],'fixed',m.hoop)
      anchor('hoop.'+i,'mount',[x,2*y,0],'fixed',Y,X)
      box('bay.'+i,[x+m.pitch/2,y,0],[m.pitch,2*y,2*y+.035])
    })
    anchor('mouth','inlet',[rings[0].x,rings[0].y,0],'fixed',[-1,0,0],Y)
    for(const i of [0,2])anchor('throat.'+i/2,'inlet',throatOf(m,i),'fixed',[-1,0,0],Y)
    anchor('cord','hand',m.tie,'fixed',X,Y)
    contact('end',[1.18,0,.135],'fixed',.004)
    access(.6,1.8)
  },
  fishTrapStack(m,s,{contact,anchor,box,access}) {
    for(const x of m.bearings)for(const e of signs)
      contact('binding.'+x+'.'+e,[x,0,e*m.radius],'fixed',stackTie)
    trapCentres(m).forEach(([x,y,z],i)=>{
      anchor('mouth.'+i,'inlet',[-m.length/2,y,z],'fixed',[-1,0,0],Y)
      box('trap.'+i,[x,y,z],[m.length,2*m.radius,2*m.radius])
    })
    for(const x of m.bearings)anchor('binding.'+x,'hand',[x,trapCentres(m)[2][1]+m.radius+stackTie,0],'fixed',X,Y)
    access(.65,1.15)
  },
  fishBasket(m,s,{rigs,anchor,contact,surface,box,access,spaces}) {
    rigs.lid=hinge(X,-1.92*s.lid,m.hinge)
    for(const i of signs) {
      contact('base.x.'+i,[i*m.foot[0],0,0],'fixed',.007)
      contact('base.z.'+i,[0,0,i*m.foot[1]*(i<0?1-m.flat:1)],'fixed',.007)
      anchor('ear.'+i,'hand',[i*.193,.191,0],'fixed',Y,Z)
    }
    anchor('hinge','joint',m.hinge,'fixed',X,Y)
    anchor('tongue','hand',[0,.188,.132],'lid',X,Y)
    anchor('slot','inlet',[0,.238,0],'lid',Y,Z)
    anchor('catch','cargo',[0,.013,0],'fixed',Y,Z)
    surface('floor',[0,.013,0],[.24,.14])
    box('creel',[0,m.height/2,0],[.38,m.height,.269])
    box('cover',[0,.232,0],[.35,.03,.245],'lid')
    box('open',[0,.334,-.075],[.40,.29,.45],'fixed',spaces)
    access(.42,.52)
  },
  fishCrate(m,s,{four,anchor,box,access}) {
    four(.223,.16)
    for(const i of signs)anchor('grip.'+i,'hand',[i*.29,.129,0],'fixed',Z,Y)
    anchor('catch','cargo',[0,m.bedding,0],'fixed',Y,Z)
    box('case',[0,m.height/2,0],[m.width,m.height,m.depth])
    access(.52,.67)
  },
  dryingNet(m,s,{anchor,contact,box,access}) {
    for(const e of signs) {
      for(const k of signs)contact('foot.'+e+'.'+k,[e*m.posts,0,k*.366],'fixed',.036)
      anchor('post.'+e,'support',[e*m.posts,m.rail,0],'fixed',Y,X)
      box('post.'+e,[e*m.posts,.97,0],[.095,1.94,.098])
      box('foot.'+e,[e*m.posts,.043,0],[.112,.086,.84])
    }
    box('rail',[0,m.rail,.071],[3.43,.082,.08])
    box('net',[0,1.05,.106],[3,1.62,.24])
    netAnchors(m,anchor)
    access(.7,3)
  },
  heapedNet(m,s,{anchor,contact,box,access}) {
    for(const i of [0,2]) {
      const [x,,z]=corkAt(m,i),[u,,v]=leadAt(m,2*i)
      contact('cork.'+i,[x,0,z],'fixed',.012)
      contact('lead.'+2*i,[u,0,v],'fixed',.012)
    }
    netAnchors(m,anchor)
    box('net',[0,.094,.052],[1.02,.188,.98])
    access(.57,1.1)
  },
  corkFloat(m,s,{anchor,box,contact,access}) {
    contact('rim',O,'fixed',m.length/2)
    for(const e of signs)anchor('bore.'+e,'mount',[e*m.length/2,m.radius,0],'fixed',[e,0,0],Y)
    box('cork',[0,m.radius,0],[m.length,m.radius*2,m.radius*2])
    access(.3,.3)
  },
  oarRack(m,s,{rigs,anchor,box,contact,access}) {
    for(const s of signs)for(const e of signs)
      contact('sole.'+s+'.'+e,[s*.562,0,e*.462],'fixed',.044)
    for(const {name,x,base,axis,front,r} of rackSeats(m)){
      const length=name==='punt'?m.pole:name==='hook'?3.09:3.62
      rigs[name]={origin:base,x:X,y:axis,z:front}
      anchor('grip.'+name,'hand',[0,.12,0],name, Y,Z)
      anchor('head.'+name,'work',[0,length,0],name,Y,Z)
      anchor('rest.'+name,'support',[x,m.rail+.043,.04],'fixed',Z,Y)
      box(name,[0,length*.5,0],[name==='punt'||name==='hook'?.13:.16,length,2*r+.015],name)
    }
    box('frame',[0,.971,0],[m.width,1.942,.24])
    box('feet',[0,.065,0],[1.24,.13,1.02])
    access(.7,1.45)
  },
  glassFloat(m,s,{anchor,box,contact,access}) {
    for(const i of signs)for(const e of signs)contact('foot.'+i+'.'+e,[i*.0155,0,e*.0155],'fixed',.003)
    anchor('eye','mount',[0,m.eye,0],'fixed',Y,Z)
    anchor('seal','support',[0,m.centre+m.radius,0],'fixed',Y,Z)
    box('globe',[0,m.centre,0],[.14,.135,.14])
    box('eye',[0,.163,0],[.041,.066,.015])
    access(.3,.3)
  },
  stockAnchor:anchorPose,grapnel:anchorPose,
  washingPlank(m,s,api) {
    const {rigs,anchor,contact,box,surface,access}=api
    rigs.plank=boardFrame(m)
    rigs.pail=hinge(Y,0,O,m.pail)
    bucketPose(m,s,api,'pail')
    for(const z of m.cleats) {
      const [x,y,d]=point(rigs.plank,[0,-m.thick/2,z])
      for(const e of signs)contact('cleat.'+z+'.'+e,[x+.157*e,0,d],'fixed',.022)
      box('cleat.'+z,[x,y/2,d],[.374,y,.068])
    }
    box('plank',O,[m.width,m.thick,m.length],'plank')
    surface('board',[0,m.thick/2,-.057],[.345,.77],'plank')
    anchor('wash','work',[0,m.thick/2-.0028,-.057],'plank',Y,Z)
    anchor('edge','mount',[0,-m.thick/2,-m.length/2],'plank',[0,0,-1],Y)
    anchor('handle','hand',[0,.065,.413],'plank',X,Y)
    access(.72,.86)
  },
}

function anchorPose(m,state,{rigs,anchor,contact,box,access}) {
  const {heel,tip,frame,ringX}=anchorBed(m),x=m.shank/2
  rigs.iron=frame
  anchor('ring','mount',[ringX,0,0],'iron',Y,X)
  anchor('shank','hand',[-.04,0,0],'iron',X,Y)
  anchor('crown','support',[x,0,0],'iron',X,Y)
  box('shank',[0,0,0],[m.shank,.052,.054],'iron')
  box('ring',[ringX,0,0],[m.ring*2+.02,.02,m.ring*2+.02],'iron')
  if(m.stock){
    for(const s of signs)contact('stock.'+s,[heel[0],heel[1],s*.06],'iron',.007)
    contact('palm',tip,'iron',.006)
    box('stock',[-.371,0,0],[.09,.10,m.stock],'iron')
    box('arms',[.32,0,0],[.32,m.spread,.16],'iron')
  }else{
    for(const s of signs)contact('point.'+s,[tip[0],tip[1],s*-tip[1]],'iron',.003)
    contact('ring',heel,'iron',.005)
    box('prongs',[.147,0,0],[.177,-2*tip[1],-2*tip[1]],'iron')
  }
  access(.54,m.shank+.16)
}

function netAnchors(m,anchor) {
  for(const u of [0,1]){
    anchor('head.'+u,'hand',netPoint(m,u,0),'fixed',X,Y)
    anchor('foot.'+u,'hand',netPoint(m,u,1),'fixed',X,Y)
  }
  for(let i=0;i<m.corks;i++)anchor('cork.'+i,'mount',corkAt(m,i),'fixed',X,Y)
}

export function pose(plan,state,api) {
  poses[plan.kind](plan.measures,state,api)
  return api.result
}
