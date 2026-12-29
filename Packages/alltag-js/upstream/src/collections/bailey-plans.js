import { X, Y, Z } from '../math.js'

// Gear of a castle yard and a field battery before 1700. Fronts and muzzles face +Z.
const signs=[-1,1]
export const specs = {
  // Bronze piece of about nine centimetres bore on a two-wheeled field carriage.
  fieldGun: {family:'garden',size:[1.62,1.32,3.978],measures:{wheel:.66,track:.67,trunnion:[.99,.10],barrel:[-1.02,1.42],lift:.045,bore:.046,trail:-2.36}},
  // Iron shot stacked four by four in a timber tray.
  shotPile: {family:'garden',size:[.622,.365,.621],measures:{rows:4,radius:.052,half:.31,rim:.10}},
  // Bottomless wicker basket filled with earth, the breastwork of a battery.
  gabion: {family:'garden',size:[.914,1.2,.914],measures:{radius:.42,height:1.06,stake:1.2,stakes:12}},
  // Powder barrel with a drawn leather neck instead of an upper head.
  budgeBarrel: {family:'garden',size:[.452,.69,.452],measures:{radius:.215,height:.50,neck:.69}},
  // Iron basket for a watch fire on a post with a crossed foot.
  fireBasket: {family:'garden',size:[1.0,2.12,1.0],measures:{foot:.5,post:1.62,rim:2.05,radius:.17}},
  // Three worn stone steps for getting into the saddle.
  mountingBlock: {family:'garden',size:[1.256,.72,.72],measures:{steps:3,rise:.24,going:.42,depth:.72}},
  // Low sled with dressed blocks and a drag rope.
  stoneSledge: {family:'garden',size:[.92,.658,2.35],measures:{half:.38,back:-.95,front:.95,deck:.23}},
  // Mason's bench of rough timber with an ashlar half dressed.
  masonBanker: {family:'garden',size:[1.16,.96,1.045],measures:{half:[.42,.32],top:.62,stone:[.62,.34,.40]}},
  // Rail between two posts for tying up horses.
  hitchingRail: {family:'garden',size:[2.6,1.22,.148],measures:{half:1.15,rail:1.02,post:1.22}},
}
const poses = {
  fieldGun(m,s,{anchor,contact,box,access,result}) {
    const [y,z]=m.trunnion,[back,front]=m.barrel
    for (const a of signs) contact('tyre.'+a,[a*m.track,0,0],'fixed',.03)
    contact('trail',[0,0,m.trail+.12],'fixed',.06)
    anchor('muzzle','outlet',[0,y+front*m.lift,z+front],'fixed',Z,Y)
    anchor('trail','hand',[0,.24,m.trail+.1],'fixed',Z,Y)
    anchor('vent','mount',[0,y+.13+back*m.lift*.8,z+back*.8],'fixed',Y,Z)
    box('barrel',[0,y,z+(back+front)/2],[.34,.40,front-back])
    box('trail',[0,.40,(m.trail-.2)/2],[.44,.62,-m.trail-.2])
    for (const a of signs) box('wheel.'+a,[a*m.track,m.wheel,0],[.13,2*m.wheel,2*m.wheel])
    access(1.2,1.6)
    result.kilograms=950
  },
  shotPile(m,s,{anchor,contact,box,access}) {
    for (const x of signs) for (const z of signs) contact('foot.'+x+'.'+z,[x*(m.half-.04),0,z*(m.half-.04)],'fixed',.03)
    anchor('top','cargo',[0,m.rim*.4+m.radius*(2+3*Math.SQRT2),0],'fixed',Y,Z)
    box('pile',[0,.15,0],[2*m.half,.30,2*m.half])
    access(.7,.8)
  },
  gabion(m,s,{anchor,contact,box,access,result}) {
    for (let i=0;i<4;i++) { const a=i*Math.PI/2;contact('rim.'+i,[m.radius*Math.cos(a),0,m.radius*Math.sin(a)],'fixed',.03) }
    anchor('top','fill',[0,m.height,0],'fixed',Y,Z)
    box('basket',[0,m.height/2,0],[2*m.radius,m.height,2*m.radius])
    access(.8,.95)
    result.kilograms=900
  },
  budgeBarrel(m,s,{anchor,contact,box,access}) {
    for (let i=0;i<4;i++) { const a=i*Math.PI/2;contact('rim.'+i,[m.radius*.8*Math.cos(a),0,m.radius*.8*Math.sin(a)],'fixed',.012) }
    anchor('neck','fill',[0,m.neck-.03,0],'fixed',Y,Z)
    box('barrel',[0,m.height/2,0],[2*m.radius,m.height,2*m.radius])
    access(.6,.6)
  },
  fireBasket(m,s,{anchor,contact,box,access}) {
    for (const a of signs) { contact('foot.x.'+a,[a*(m.foot-.05),0,0],'fixed',.04);contact('foot.z.'+a,[0,0,a*(m.foot-.05)],'fixed',.04) }
    anchor('flame','outlet',[0,m.rim-.06,0],'fixed',Y,Z)
    box('post',[0,m.post/2,0],[.14,m.post,.14])
    box('basket',[0,(m.post+m.rim)/2,0],[2*m.radius,m.rim-m.post,2*m.radius])
    access(.9,.9)
  },
  mountingBlock(m,s,{anchor,contact,box,surface,access}) {
    const X0=m.steps*m.going/2
    for (const x of signs) for (const z of signs) contact('corner.'+x+'.'+z,[x*(X0-.04),0,z*(m.depth/2-.04)],'fixed',.04)
    for (let i=0;i<m.steps;i++) {
      const w=(m.steps-i)*m.going,h=(i+1)*m.rise
      box('step.'+i,[X0-w/2,h-m.rise/2,0],[w,m.rise,m.depth])
      surface('step.'+i,[X0-w+m.going/2,h,0],[m.going-.04,m.depth-.06])
    }
    anchor('top','support',[X0-m.going/2,m.rise*m.steps,0],'fixed',Y,Z)
    access(1.2,1.4)
  },
  stoneSledge(m,s,{anchor,contact,box,access,result}) {
    for (const x of signs) for (const z of [m.back+.1,m.front-.35]) contact('runner.'+x+'.'+z,[x*m.half,0,z],'fixed',.03)
    anchor('drag','joint',[0,.20,m.front+.05],'fixed',Z,Y)
    anchor('load','cargo',[0,.62,-.15],'fixed',Y,Z)
    box('sled',[0,m.deck/2,0],[2*m.half+.12,m.deck,m.front-m.back])
    box('stones',[0,.44,-.15],[.72,.40,1.36])
    access(1.4,1)
    result.kilograms=780
  },
  masonBanker(m,s,{anchor,contact,box,access}) {
    for (const x of signs) for (const z of signs) contact('leg.'+x+'.'+z,[x*(m.half[0]-.07),0,z*(m.half[1]-.07)],'fixed',.06)
    anchor('stone','cargo',[-.05,m.top+m.stone[1]*.95,-.05],'fixed',Y,Z)
    anchor('mallet','hand',[.335,m.top+.07,.22],'fixed',X,Y)
    box('bench',[0,m.top/2,0],[2*m.half[0],m.top,2*m.half[1]])
    box('ashlar',[-.05,m.top+m.stone[1]/2,-.05],m.stone)
    access(.9,1.2)
  },
  hitchingRail(m,s,{anchor,contact,box,access}) {
    for (const x of signs) contact('post.'+x,[x*m.half,0,0],'fixed',.06)
    for (const x of signs) anchor('ring.'+x,'joint',[x*.45,m.rail-.09,.03],'fixed',Z,Y)
    box('rail',[0,m.rail,0],[2*m.half+.28,.10,.10])
    for (const x of signs) box('post.'+x,[x*m.half,m.post/2,0],[.14,m.post,.14])
    access(1.8,2.6)
  },
}
export function pose(plan,state,api) {
  const describe=Object.hasOwn(poses,plan.kind)&&poses[plan.kind]
  if (!describe) throw new RangeError('Unknown yard object '+plan.kind)
  describe(plan.measures,state,api)
  return api.result
}
