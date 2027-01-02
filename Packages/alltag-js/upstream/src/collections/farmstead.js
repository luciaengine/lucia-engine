import { signs } from '../geometry.js'
import { add, sub, mul, cross, unit, point, X, Y } from '../math.js'
import { TAU, mix, rnd, noise, path, curve, limit, aboveFloor, softClamp } from '../skin.js'
import { outdoor, crafted, beam, pole, cord, sheet, block, stone, log, turned, wheel, tone, wobble, pine, iron, wisp } from '../craft.js'
import { plank, shell, nails, shingles, chain, links, heap, reshape, weathered, oak, ash, elm, straw } from './farmstead-parts.js'
import { harrowFrame } from './farmstead-plans.js'

// Meadow hay keeps some green, unlike threshed straw.
const meadow=0xa8a386,grass=[0xbfb797,0xa3a284,0xcac1a2,0xaeac8f,0xb6a981]
const {sin,cos,abs,PI}=Math,forged=0x3d3a36,bright=0x77756d,hide=0x4c3324,rock=[0x8b867a,0x7b7568,0x99917f,0x6f6a60]
const side={side:[1,0,0]}
const rail=(w,id,a,b,size,k,tones,o={})=>beam(w,id,a,b,size,{color:tone(w,k,tones),key:k,...o})
const stave=(w,id,a,b,r,k,tones,o={})=>pole(w,id,a,b,r,{color:tone(w,k,tones),key:k,bow:.0015,...o})
const board=(w,id,p,q,th,k,tones,o={})=>plank(w,id,p,q,th,{color:tone(w,k,tones),key:k,...o})
const bar=(w,id,points,r,o={})=>w.sweep(id,'steel',forged,points,r,{n:w.detail(8,6,4),wear:.4,...o})
const between=(a,b,t)=>a.map((v,i)=>mix(v,b[i],t))

/** Rounded rectangle in XZ, sampled by u from the middle of its +X side. */
function oblong(hx,hz,r,u) {
  const p=((u%1)*4+.5)%4,k=Math.floor(p),f=2*(p-k)-1
  const [x,z]=[[hx,-f*hz],[-f*hx,-hz],[-hx,f*hz],[f*hx,hz]][k],c=[Math.max(-hx+r,Math.min(hx-r,x)),Math.max(-hz+r,Math.min(hz-r,z))]
  const d=Math.hypot(x-c[0],z-c[1])
  return d>r?[c[0]+(x-c[0])*r/d,c[1]+(z-c[1])*r/d]:[x,z]
}

/** Loose straw that sticks out of a seam at p along d. */
function tuft(w,id,p,d,n,spread,length) { // The outer nine are the same in every level, so the outline holds.
  const u=unit(cross(d,abs(d[1])<.8?Y:X)),v=cross(d,u)
  for (let j=0;j<n;j++) {
    const e=q=>rnd(w.seed,5200+j*11+q+id.length*97),rim=j<9,a=rim?TAU*j/9:TAU*e(0),q=rim?1:.72*Math.sqrt(e(1)),l=length*(rim?1:.5+.45*e(2)),out=add(mul(u,cos(a)*q),mul(v,sin(a)*q))
    const at=t=>add(add(add(p,mul(out,spread*(.45+1.1*t))),mul(d,l*(t*1.25-.25))),[0,-.22*l*t*t*e(3),0])
    w.sweep(id+'.'+j,'paper',straw[j%4],[0,.5,1].map(at),.0024*w.detail(1,1.5,2.6),{n:3,cap:false,wear:0,dirt:0})
  }
}

/** Clothes stuffed with straw on a stake with a cross bar. A bow turns the figure into an archer. */
function dummy(w,b,m) {
  const {shoulder:sh,neck,hem,head,reach,bow}=m,many=w.detail(34,18,9),wool=tone(w,3,[0x7b5a3c,0x6d6a58,0x85714e]),patch=[0x5d6a74,0x8f4a36,0xa99468]
  stave(w,'stake',[0,0,0],[0,head,0],[m.pole,.021],1,ash,{bow:.010})
  if (!bow) stave(w,'arms',[-reach-.04,sh,-.012],[reach+.04,sh+.012,-.012],[.017,.015],2,ash,{bow:.008})
  // Tunic, girt with cord. It hangs in folds below the waist.
  const body=curve([[0,neck,0],[0,sh+.035,0],[0,1.28,.008],[0,1.10,.006],[0,.98,0],[0,.86,-.004],[0,hem,.004]],w.detail(26,14,7)),R=(t)=>{
    const y=mix(neck,hem,t),k=y>sh?mix(.055,.185,limit((neck-y)/(neck-sh))):y>1.04?mix(.178,.200,limit((sh-y)/.3)):mix(.150,.225,limit((1.04-y)/.28))
    return [k*.70,k]
  }
  w.sweep('tunic','cloth',wool,body,(t,i)=>R(limit((neck-body[i][1])/(neck-hem))),{n:w.detail(28,16,9),normal:[0,0,1],flute:0,
    light:(t,a)=>.86+.16*sin(a*TAU*7+2*sin(t*5))*limit(t*2-.7)+.10*noise(a,t,9,6,w.seed+3)})
  cord(w,'girdle',path(w.detail(30,18,10),t=>{const [z,x]=R((neck-1.045)/(neck-hem));return [(x+.006)*cos(t*TAU),1.045+.008*sin(t*TAU*2),(z+.006)*sin(t*TAU)]}),.007,{closed:true})
  tuft(w,'straw.hem',[0,hem+.03,0],[0,-1,0],many*3,.15,.20)
  const sleeve=(id,points,k)=>{
    const line=curve(points,16),d=unit(sub(line.at(-1),line.at(-2)))
    w.sweep('sleeve.'+id,'cloth',wool,line,(t,i)=>mix(.080,.058,t)*(1+.09*wobble(w.seed,k,t,3)),{n:w.detail(16,12,8),normal:Y,light:(t,a)=>.90+.12*sin(t*26+3*sin(a*TAU))})
    cord(w,'cuff.'+id,path(w.detail(18,12,7),t=>{const u=unit(cross(d,abs(d[1])<.8?Y:X)),v=cross(d,u),c=add(line.at(-1),mul(d,-.035));return add(c,add(mul(u,.056*cos(t*TAU)),mul(v,.056*sin(t*TAU))))}),.005,{closed:true})
    tuft(w,'hand.'+id,line.at(-1),d,many,.036,.13)
  }
  if (!bow) for (const s of signs) sleeve(s,[[s*.10,sh-.005,0],[s*.30,sh+.004,0],[s*.55,sh-.006,0],[s*reach,sh+.002,0]],s+21)
  else {
    sleeve('bow',[[.10,sh,0],[.30,sh+.012,.012],[.50,sh+.008,.03],[reach-.13,sh+.02,.05]],22)
    sleeve('string',[[-.10,sh-.005,0],[-.27,sh+.01,-.005],[-.40,sh+.02,.05],[-.28,sh+.035,.12],[-.10,sh+.02,.15]],23)
    const c=[reach-.04,sh+.02,.07],H=bow/2,draw=[.05,sh+.02,.17]
    const limb=path(w.detail(26,16,9),t=>{const u=2*t-1;return [c[0]-.17*u*u,c[1]+u*H,c[2]+.012*u*u]})
    w.sweep('bow','wood',tone(w,7,[0x8a6338,0x7a5631]),limb,t=>{const k=mix(.0145,.0065,abs(2*t-1)**1.3);return [k*1.15,k]},{n:w.detail(10,7,5),normal:X})
    cord(w,'string',[limb[0],draw,limb.at(-1)],.002)
    stave(w,'arrow',draw,[reach+.07,sh+.024,.066],.0042,9,ash,{bow:.001})
  }
  for (const [i,[x,y,W,H]] of [[-.085,1.27,.10,.11],[.09,1.16,.09,.08],[.05,.86,.11,.10]].entries()) sheet(w,'patch.'+i,patch[i],w.detail(6,4,2),w.detail(6,4,2),(u,v)=>{
    const q=x+(u-.5)*W,h=y+(.5-v)*H,[rz,rx]=R((neck-h)/(neck-hem));return [q,h,rz*Math.sqrt(Math.max(0,1-(q/rx)**2))+.014]
  },{size:[W,H],reverse:true})
  // Head: a sack tied at the neck, below a worn straw hat.
  const face=[[neck-.02,.045],[neck+.012,.040],[neck+.05,.082],[head-.035,.104],[head+.02,.108],[head+.075,.090],[head+.115,.045],[head+.125,.006]]
  w.sweep('head','cloth',tone(w,5,[0xe2d5b4,0xd8c8a2]),face.map(q=>[0,q[0],.012]),(t,i)=>[face[i][1]*1.04,face[i][1]],{n:w.detail(22,14,8),normal:[0,0,1],light:(t,a)=>.92+.12*noise(a,t,8,5,w.seed+9)})
  cord(w,'tie',path(w.detail(16,10,6),t=>[.045*cos(t*TAU),neck+.012,.012+.045*sin(t*TAU)]),.006,{closed:true})
  if (w.lod!=='far') for (const s of signs) b.ball('eye.'+s,'cloth',[s*.036,head+.018,.120],.0085,{n:8,color:0x2b241d,rig:w.rig})
  const brim=t=>t<.45?[mix(.004,.100,Math.sqrt(t/.45)),mix(.205,.085,(t/.45)**2.2)]:[mix(.104,.185,(t-.45)/.55),.085-.028*((t-.45)/.55)]
  for (const reverse of [false,true]) w.skin(reverse?'hat.under':'hat','paper',0xc2a55c,w.detail(40,22,12),w.detail(14,9,5),(u,t)=>{
    const a=u*TAU,[r,y]=brim(t),sagging=limit((t-.45)/.55)*(.020*sin(a*2+1)+.012*sin(a*5));return [r*cos(a),head+y+sagging-(reverse?.003:0)-.05*r*cos(a+.6),.008+r*sin(a),u*9,t*3,.82+.22*sin(t*70)*.5+.1*rnd(w.seed,Math.floor(u*40))]
  },{seam:true,reverse,wear:0,dirt:.1})
}

const emitters={
  woodenBarrow(w,b,m) {
    const [ax,R,az]=m.axle,[gx,gy,gz]=m.grip,z1=.70,k=(gy-R)/(az-gz)
    const X0=z=>mix(gx,.105,(z-gz)/(z1-gz)),H=z=>gy-k*(z-gz),n=unit([0,1,k])
    // Everything on the shafts is measured along their slope.
    const P=(x,z,h)=>[x,H(z)+h*n[1],z+h*n[2]]
    w.rig='frame'
    for (const s of signs) {
      const S=(z,out,h=0)=>P(s*(X0(z)+out),z,h)
      rail(w,'shaft.'+s,S(-.62,0),S(z1,0),[.05,.06],s+2,oak,{...side,cut:.007,wear:.35})
      w.sweep('grip.'+s,'wood',tone(w,s+2,oak),[S(-.60,0),S(-.66,0),S(-.72,0,.002),S(-.80,0,.005),S(-.87,0,.006),S(-.885,0,.006),S(-.90,0,.005)],
        (t,i)=>[.0245,.0245,.0215,.0195,.021,.021,.015][i],{n:w.detail(14,9,6),wear:.6})
      rail(w,'leg.'+s,[s*m.foot[0],.0066,m.foot[2]],S(-.40,.0,.0),[.045,.05],s+6,oak,{...side,cut:.007,rough:0})
      bar(w,'brace.'+s,[[s*(m.foot[0]-.003),.13,m.foot[2]+.032],[s*(X0(-.30)+.008),.24,-.33],[s*X0(-.14),H(-.14)-.033,-.14],[s*X0(-.08),H(-.08)-.034,-.08]],[.009,.005],{normal:X})
      // Flared sides of two boards, held by stakes let into the shafts.
      const F=(q,g)=>P(s*(X0(mix(-.44,mix(.330,.390,g),q))+.012+.075*g),mix(-.44,mix(.330,.390,g),q),.055+.25*g)
      for (let i=0;i<2;i++) board(w,'side.'+s+'.'+i,[F(0,i*.5+.004),F(1,i*.5+.004)],[F(0,i*.5+.496),F(1,i*.5+.496)],.020,s*3+i+12,weathered,{wear:.35})
      for (const [i,z] of [-.36,-.02,.27].entries()) {
        rail(w,'stake.'+s+'.'+i,S(z,.037,-.028),S(z,.112,.31),[.034,.022],s*4+i+22,oak,{side:[0,-k,1],cut:.004,rough:0})
        nails(w,b,'nail.'+s+'.'+i,[.10,.24].map(h=>S(z,.037+.075*(h+.028)/.338+.012,h)),.0045)
      }
      const strap=z=>path(w.detail(16,10,8),t=>{const [x,h]=oblong(.0275,.0325,.006,t);return S(z,x,h)})
      w.sweep('strap.'+s,'steel',forged,strap(az),[.016,.002],{closed:true,n:w.detail(8,6,4),normal:[0,-k,1],wear:.4})
    }
    for (let i=0;i<5;i++) {
      const z0=-.44+i*.156,z=z0+.152,e=q=>[P(-X0(q)-.012,q,.041),P(X0(q)+.012,q,.041)]
      board(w,'floor.'+i,e(z0),e(z),.020,i+32,weathered)
    }
    // Short offcuts are stacked along the sloped floor, three abreast.
    for (let i=0;i<m.planks;i++) {
      const x=(i%3-1)*.094,h=.068+.034*Math.floor(i/3)
      rail(w,'offcut.'+i,P(x,-.38+.015*(i%3),h),P(x,.27-.012*(i%4),h),[.089,.034],70+i,pine,{...side,cut:.002,rough:0})
    }
    // The front board leans over the wheel, the low tailboard drops between the sides.
    const F=(x,q,g)=>{const z=mix(-.426,mix(.330,.390,g)-.013,q);return P(x*(X0(z)+.001+.075*g),z,.055+.25*g)}
    for (const [i,[lo,hi]] of [[.004,.496],[.504,.97],[.978,1.30]].entries()) board(w,'front.'+i,[F(-1,1,lo),F(1,1,lo)],[F(-1,1,hi),F(1,1,hi)],.020,i+40,weathered)
    board(w,'tail',[F(-1,0,.004),F(1,0,.004)],[F(-1,0,.56),F(1,0,.56)],.018,46,weathered)
    stave(w,'spindle.rear',P(-X0(-.50),-.50,0),P(X0(-.50),-.50,0),.015,50,oak)
    stave(w,'spindle.front',P(-X0(.24),.24,0),P(X0(.24),.24,0),.015,51,oak)
    rail(w,'stretcher',[-.258,.17,-.451],[.258,.17,-.451],[.022,.040],52,oak,{rough:0})
    w.rig='wheel'
    wheel(w,'wheel',[0,0,0],R,{width:.05,spokes:8,hub:.062,key:5})
    turned(w,'axle','steel',iron,[[0,-.150],[.010,-.150],[.012,-.146],[.012,.146],[.010,.150],[0,.150]],{axis:'x',n:w.detail(14,9,6)})
  },
  dungCart(w,b,m) {
    const R=m.radius,F=m.floor,[sx,sy,sz]=m.shaft,[bw]=m.bed,z0=m.tailZ,z1=.74,A=.045
    w.rig='wheels'
    for (const s of signs) wheelOn(w,'wheel.'+s,[s*m.track,R,0],R,{spokes:12,key:s+3,hub:.12},s)
    w.rig='fixed'
    for (const s of signs) {
      // Shafts run from the axle bed to the horse and stay level while the body tips.
      const line=curve([[s*.39,.690,-.05],[s*.39,.690,.45],[s*.40,.698,.95],[s*.41,.725,1.45],[s*.395,.775,2.0],[s*sx,sy,sz]],w.detail(22,12,7))
      w.sweep('shaft.'+s,'wood',tone(w,s+8,ash),line,t=>[mix(.029,.022,t),mix(.030,.022,t)],{n:w.detail(12,8,6),normal:X,wear:.4})
      turned(w,'shaft.tip.'+s,'steel',forged,[[.0225,-.05],[.0255,-.05],[.0255,.012],[0,.016]],{at:[s*sx,sy-.001,sz],axis:'z',n:w.detail(14,9,6)})
      bar(w,'yoke.'+s,[[s*.355,.725,-.02],[s*.355,.60,-.056],[s*.39,.552,-.056],[s*.425,.60,-.056],[s*.425,.725,-.02]],[.014,.004],{normal:[0,0,1]})
      for (const z of [1.30,2.05]) {
        const [x,y]=z<2?[.407,.717]:[.392,.779]
        w.sweep('ring.'+s+'.'+z,'steel',forged,path(w.detail(16,10,7),t=>[s*x+.028*cos(t*TAU),y-.004+.036*sin(t*TAU),z]),.0045,{closed:true,n:w.detail(6,4,3)})
      }
    }
    rail(w,'axle',[-m.track+.10,R,0],[m.track-.10,R,0],[2*A,2*A],14,oak,{cut:.022})
    rail(w,'crossbar',[-.40,.692,.94],[.40,.692,.94],[.06,.05],15,oak)
    // A prop on the crossbar carries the shafts while the horse is away. Hitched, it swings up below the bed.
    w.rig='prop'
    rail(w,'prop',[0,.0025,m.prop],[0,.70,.985],[.05,.05],16,oak,{...side,rough:0})
    w.rig='body'
    for (const s of signs) {
      rail(w,'sill.'+s,[s*.30,F-.058,z0+.02],[s*.30,F-.058,z1],[.065,.056],s+18,oak,side)
      const at=(z,g)=>[s*(bw/2+.05*g),F-.0025+m.side*g,z]
      for (let i=0;i<2;i++) board(w,'side.'+s+'.'+i,[at(z0,i/2+.004),at(z1+.03,i/2+.004)],[at(z0,i/2+.496),at(z1+.03,i/2+.496)],.024,s*3+i+24,weathered,{wear:.35})
      for (const [i,z] of [-.66,-.24,.24,.62].entries()) {
        rail(w,'stake.'+s+'.'+i,[s*(bw/2+.026),F-.075,z],[s*(bw/2+.083),F+m.side+.035,z],[.045,.026],s*5+i+34,oak,{cut:.005})
        nails(w,b,'nail.'+s+'.'+i,[.10,.29].map(h=>[s*(bw/2+.040+.0133*h/.1),F+h,z]),.006)
      }
      bar(w,'hinge.'+s,[[s*.30,F+.25,z0-.030],[s*.30,F+m.side+.006,z0-.030],[s*.30,F+m.side+.006,z0+.004]],[.016,.003],{normal:X})
    }
    for (const [i,z] of [-.66,-.24,.24,.62].entries()) rail(w,'bearer.'+i,[-bw/2-.045,F-.052,z],[bw/2+.045,F-.052,z],[.050,.045],i+50,oak)
    for (let i=0;i<6;i++) {
      const q=bw/6,x=(i-2.5)*q
      board(w,'floor.'+i,[[x+q/2-.002,F-.014,z0],[x+q/2-.002,F-.014,z1]],[[x-q/2+.002,F-.014,z0],[x-q/2+.002,F-.014,z1]],.026,i+56,weathered)
    }
    for (let i=0;i<2;i++) {
      const y=g=>F-.0025+m.side*1.1*g,x=g=>bw/2-.012+.055*g
      board(w,'front.'+i,[[-x(i/2),y(i/2+.004),z1],[x(i/2),y(i/2+.004),z1]],[[-x(i/2+.5),y(i/2+.496),z1],[x(i/2+.5),y(i/2+.496),z1]],.024,i+64,weathered)
    }
    for (const x of [-.24,.24]) rail(w,'front.batten.'+x,[x,F-.075,z1+.026],[x,F+m.side*1.1+.02,z1+.026],[.05,.026],x*10+70,oak,side)
    rail(w,'tail.rail',[-.545,F+m.side-.02,z0-.012],[.545,F+m.side-.02,z0-.012],[.034,.034],72,oak,{cut:.012})
    bar(w,'latch',[[0,F+.02,z1+.018],[0,F-.03,z1+.022],[0,F-.04,.86],[0,F-.040,.955],[0,F-.012,.985]],[.016,.004],{normal:X})
    w.rig='tail'
    for (let i=0;i<2;i++) {
      const y=g=>-m.side+.028+(m.side-.05)*g,x=g=>bw/2-.016+.045*g
      board(w,'tail.'+i,[[-x(i/2),y(i/2+.004),0],[x(i/2),y(i/2+.004),0]],[[-x(i/2+.5),y(i/2+.496),0],[x(i/2+.5),y(i/2+.496),0]],.024,i+76,weathered)
    }
    for (const x of [-.24,.24]) rail(w,'tail.batten.'+x,[x,-m.side+.035,-.024],[x,-.03,-.024],[.06,.024],x*10+82,oak,side)
    // Strawy dung settles towards the floor as it is unloaded.
    w.rig='load'
    const top=(u,v)=>{const x=2*u-1,z=2*v-1;return m.heap*(1-abs(x)**3.4)**.7*(1-abs(z)**4)**.8*(.92+.10*sin(5*u+3*v))}
    heap(w,'dung',(u,v)=>{
      // The heap closes along its base, so one surface covers it.
      const x=limit(u),h=top(x,v),W=bw/2-.018+.05*limit(h/m.side)
      return [(1-2*x)*W,F+.003+h,mix(z0+.012,z1-.014,v)]
    },[w.detail(40,22,12),w.detail(56,30,16)],w.detail(420,120,0),{color:0x5a4026,tones:[0x8d7440,0x6d5530,0xa58a4e,0x4d3820],name:'earth',rough:.045,length:[.05,.15],seam:false,
      calm:(u,v)=>limit(top(u,v)*8)})
    reshape(b,'load','load',([x,y,z],t)=>[x,F+.003+(y-F-.003)*t,z])
    w.rig='fixed'
  },
  swingPlough(w,b,m) {
    const o={wear:.55,dirt:.15},E=z=>[mix(.035,0,(z+.47)/1.77),mix(.47,.62,(z+.47)/1.77),z],Z=m.axleZ
    rail(w,'sole',[.035,.030,-.40],[.035,.030,.42],[.045,.056],2,oak,side)
    beam(w,'sole.iron',[.0615,.030,-.40],[.0615,.030,.44],[.052,.007],{side:Y,name:'steel',color:bright,cut:.001,rough:0,...o})
    rail(w,'beam',E(-.47),E(1.30),[.070,.085],3,oak,{...side,cut:.010})
    rail(w,'sheath',[.035,.05,.27],[...E(.10).slice(0,2),.10],[.040,.080],4,oak,side)
    // Share, twisted mouldboard and the knife that cuts ahead of them.
    shell(w,'share','steel',bright,w.detail(10,6,3),w.detail(4,2,1),(u,v)=>[mix(.022,mix(-.19,-.095,v),u),mix(.006,.058+.030*u,v**1.2),mix(mix(.56,.44,v),mix(.17,.10,v),u)],.008,o)
    const board=(u,v)=>{
      const x=mix(-.21*u**1.1,-.40*u**1.55,v**.9),bulge=.045*sin(PI*v)*(.25+u)
      return [.022+x+bulge,mix(.054+.07*u,.35+.035*sin(PI*u*.8),v),mix(.445-.17*v,-.16-.20*v,u)]
    }
    shell(w,'mouldboard','steel',0x6a6760,w.detail(22,12,6),w.detail(12,7,4),board,.007,{light:(u,v)=>.92+.10*sin(9*u+5*v),...o})
    const cut=[.036,.055,.63],eye=E(.55)
    shell(w,'coulter','steel',bright,2,w.detail(8,4,2),(u,v)=>{
      const c=[.036,mix(cut[1],.74,v),mix(cut[2],.535,v)],q=(u-.5)*mix(.035,.050,limit(v*4))
      return [c[0],c[1]+q*.14,c[2]+q]
    },.011,o)
    b.box('coulter.clamp','steel',[eye[0]+.004,eye[1],.561],[.092,.030,.085],{color:forged,radius:.003,wear:.4})
    rail(w,'coulter.wedge',[.036,eye[1]+.10,.592],[.036,eye[1]-.055,.590],[.024,.018],6,oak,{...side,rough:0,taper:.6})
    const left=[[.040,.04,-.30],[.052,.25,-.375],[.070,.47,-.475],[.125,.70,-.74],[.185,.865,-.98],[m.grip[0],m.grip[1],m.grip[2]]]
    const right=[[-.085,.10,.02],[-.115,.27,-.14],[-.145,.47,-.40],[-.170,.70,-.73],[-.19,.865,-.98],[-m.grip[0],m.grip[1],m.grip[2]]]
    for (const [id,line] of [['left',left],['right',right]]) w.sweep('handle.'+id,'wood',tone(w,id.length+8,ash),curve(line,w.detail(22,12,7)),t=>[mix(.022,.0165,t),mix(.030,.0165,t)],{n:w.detail(12,8,6),normal:X,wear:.5})
    stave(w,'rung.0',left[2],right[2],.013,20,ash)
    stave(w,'rung.1',left[3],right[3],.012,21,ash)
    stave(w,'rung.low',[.045,.22,-.355],[-.110,.24,-.115],.012,22,ash)
    // The stay is riveted to the back of the plate and ends there.
    const back=board(.80,.72)
    bar(w,'stay',[[back[0]+.006,back[1],back[2]],[mix(back[0],-.137,.5),mix(back[1],.405,.55),mix(back[2],-.305,.5)],[-.137,.405,-.305]],[.012,.004],{normal:Y})
    bar(w,'stay.sheath',[[.030,.17,.20],[-.03,.17,.10],[-.095,.17,-.05]],[.012,.004],{normal:Y})
    // Fore-carriage: the beam rides on a bolster between two pegged posts.
    w.rig='wheels'
    for (const s of signs) wheel(w,'wheel.'+s,[s*m.track,0,0],m.radius,{width:.045,spokes:8,hub:.075,key:s+30})
    w.rig='fixed'
    for (const s of signs) journal(w,'wheel.'+s,[s*m.track,m.radius,Z],.075,s)
    rail(w,'axle',[-.222,m.radius,Z],[.222,m.radius,Z],[.075,.070],34,oak)
    for (const s of signs) {
      rail(w,'post.'+s,[s*.125,m.radius,Z],[s*.125,.76,Z],[.045,.050],s+36,oak,side)
      if (w.lod!=='far') for (const y of [.40,.45,.64,.69]) b.rod('hole.'+s+'.'+y,'wood',[s*.125,y,Z-.0258],[s*.125,y,Z+.0258],.006,{color:0x2a2018})
    }
    const seat=E(Z)[1]-.0425
    rail(w,'bolster',[-.165,seat-.026,Z],[.165,seat-.026,Z],[.055,.050],40,oak)
    bar(w,'bolster.pin',[[-.165,seat-.056,Z],[.165,seat-.056,Z]],.006)
    bar(w,'keeper',[[-.158,.70,Z],[-.150,.70,Z],[.150,.70,Z],[.158,.70,Z]],.007)
    rail(w,'block',[0,m.radius+.03,Z],[0,seat-.05,Z],[.10,.05],41,oak,side)
    rail(w,'pole',[0,m.radius+.002,Z-.10],[0,m.hitch[1],m.hitch[2]-.02],[.055,.050],42,oak,{...side,taper:.8})
    for (const s of signs) bar(w,'pole.stay.'+s,[[s*.17,m.radius+.03,Z+.034],[s*.09,m.radius+.03,Z+.20],[s*.026,.294,Z+.36]],[.010,.004],{normal:Y})
    bar(w,'hitch',curve([[0,m.hitch[1],m.hitch[2]-.09],[0,m.hitch[1],m.hitch[2]-.01],[0,m.hitch[1]-.008,m.hitch[2]+.035],[0,m.hitch[1]-.040,m.hitch[2]+.050],[0,m.hitch[1]-.066,m.hitch[2]+.030],[0,m.hitch[1]-.060,m.hitch[2]+.004]],w.detail(16,10,6)),t=>.0075-.002*t)
    turned(w,'pole.band','steel',forged,[[.0235,-.016],[.0285,-.016],[.0285,.012],[0,.014]],{at:[0,m.hitch[1]-.001,m.hitch[2]-.018],axis:'z',n:w.detail(16,10,7)})
    // The draught chain takes the pull from the beam to the axle.
    const from=add(E(.80),[0,-.052,0]),to=[0,m.radius+.040,Z-.045]
    chain(w,b,'fixed','chain',()=>links(path(12,t=>{const p=between(from,to,t);return [p[0],p[1]-.035*sin(PI*t),p[2]]}),9),{link:.050,wire:.005})
    bar(w,'chain.eye',path(w.detail(14,9,6),t=>[.0,from[1]+.018+.022*cos(t*TAU),from[2]+.022*sin(t*TAU)]),.006)
  },
  plankPlough(w,b,m) {
    const o={wear:.6,dirt:.2},E=z=>[mix(.035,0,(z+.50)/1.98),mix(.44,.735,(z+.50)/1.98),z],Z=m.axleZ
    rail(w,'sole',[.035,.036,-.42],[.035,.036,.40],[.060,.070],2,oak,side)
    beam(w,'sole.iron',[.0685,.036,-.36],[.0685,.036,.42],[.040,.006],{side:Y,name:'steel',color:bright,cut:.001,rough:0,...o})
    rail(w,'beam',E(-.50),E(1.48),[.080,.100],3,oak,{...side,cut:.014})
    rail(w,'sheath',[.035,.06,.24],[...E(.08).slice(0,2),.08],[.045,.095],4,oak,side)
    // A flat iron share, socketed on the sole, and a straight sawn plank that shoves the furrow over.
    shell(w,'share','steel',bright,w.detail(8,5,3),w.detail(4,2,1),(u,v)=>[mix(.024,mix(-.17,-.06,v),u),mix(.006,.075+.02*u,v),mix(mix(.60,.40,v),mix(.16,.08,v),u)],.009,o)
    const p0=[.000,.215,.36],p1=[-.365,.255,-.50]
    board(w,'mouldboard',[[.004,.07,.40],[-.330,.09,-.48]],[[-.010,.35,.30],[-.400,.41,-.52]],.028,5,oak,{wear:.8,dirt:.35})
    for (const [i,t] of [.10,.55,.93].entries()) { const c=between(p0,p1,t); bar(w,'board.strap.'+i,[[c[0]-.030,c[1]-.12,c[2]+.018],[c[0]-.019,c[1],c[2]-.006],[c[0]-.008,c[1]+.12,c[2]-.018]],[.013,.003],{normal:[-.9,0,.4]}) }
    rail(w,'board.brace',[.035,.20,-.30],[-.245,.24,-.30],[.040,.045],6,ash)
    const cut=[.036,.060,.70],eye=E(.60)
    shell(w,'coulter','steel',bright,2,w.detail(8,4,2),(u,v)=>{const q=(u-.5)*mix(.030,.052,limit(v*4));return [.036-.036*limit((v-.7)*3),mix(cut[1],.86,v)+q*.14,mix(cut[2],.575,v)+q]},.013,o)
    rail(w,'coulter.wedge',[.030,eye[1]+.11,.640],[.030,eye[1]-.075,.636],[.028,.022],6,oak,{...side,rough:0,taper:.6})
    const left=[[.040,.05,-.32],[.056,.28,-.42],[.080,.52,-.56],[.140,.77,-.84],[m.grip[0],m.grip[1],m.grip[2]]],right=[[-.110,.20,-.18],[-.135,.36,-.32],[-.165,.56,-.52],[-.200,.79,-.85],[-m.grip[0],m.grip[1],m.grip[2]]]
    for (const [id,line] of [['left',left],['right',right]]) w.sweep('handle.'+id,'wood',tone(w,id.length+8,ash),curve(line,w.detail(22,12,7)),t=>[mix(.026,.019,t),mix(.034,.019,t)],{n:w.detail(10,8,6),normal:X,wear:.6})
    stave(w,'rung.0',left[2],right[2],.016,20,ash); stave(w,'rung.1',left[3],right[3],.015,21,ash); stave(w,'rung.low',[.050,.25,-.40],[-.120,.25,-.24],.015,22,ash)
    // Fore-carriage with two spoked wheels. The beam lies on a bolster between pegged posts, held by a twisted withy.
    w.rig='wheels'
    for (const s of signs) wheel(w,'wheel.'+s,[s*m.track,0,0],m.radius,{width:.050,spokes:8,hub:.095,key:s+30})
    w.rig='fixed'
    for (const s of signs) journal(w,'wheel.'+s,[s*m.track,m.radius,Z],.095,s)
    rail(w,'axle',[-.262,m.radius,Z],[.262,m.radius,Z],[.090,.090],34,oak)
    const seat=E(Z)[1]-.050
    for (const s of signs) rail(w,'post.'+s,[s*.145,m.radius,Z],[s*.145,.93,Z],[.050,.055],s+36,oak,side)
    rail(w,'bolster',[-.200,seat-.032,Z],[.200,seat-.032,Z],[.065,.060],40,oak); rail(w,'cap',[-.185,.90,Z],[.185,.90,Z],[.045,.050],43,ash)
    rail(w,'block',[0,m.radius+.04,Z],[0,seat-.06,Z],[.12,.06],41,oak,side)
    rail(w,'pole',[0,m.radius+.004,Z-.12],[0,m.hitch[1],m.hitch[2]-.02],[.062,.058],42,oak,{...side,taper:.8})
    for (const s of signs) stave(w,'pole.stay.'+s,[s*.215,m.radius+.012,Z+.05],[s*.030,m.radius+.014,Z+.44],.013,s+50,ash)
    cord(w,'withy',path(w.detail(40,24,12),t=>{const a=t*3*TAU,c=E(Z+.075+.05*t);return [c[0]+.058*cos(a),c[1]+.068*sin(a)-.004,c[2]]}),.0085)
    bar(w,'hitch',path(w.detail(16,10,6),t=>[0,m.hitch[1]-.030+.034*cos(t*TAU),m.hitch[2]+.034*sin(t*TAU)]),.007)
    turned(w,'pole.band','steel',forged,[[.0260,-.016],[.0315,-.016],[.0315,.012],[0,.014]],{at:[0,m.hitch[1]-.001,m.hitch[2]-.018],axis:'z',n:w.detail(14,9,7)})
    const from=add(E(.88),[0,-.062,0]),to=[0,m.radius+.050,Z-.055]
    chain(w,b,'fixed','chain',()=>links(path(12,t=>{const p=between(from,to,t);return [p[0],p[1]-.030*sin(PI*t),p[2]]}),7),{link:.058,wire:.006})
    bar(w,'chain.eye',path(w.detail(14,9,6),t=>[0,from[1]+.018+.024*cos(t*TAU),from[2]+.024*sin(t*TAU)]),.0065)
  },
  pegHarrow(w,b,m) {
    const L=m.length/2,W=m.width/2,by=m.barY,front=[0,by,L+.04]
    // Two spars meet at the draught end; rungs between them stiffen the triangle.
    const peg=(id,x,z,k)=>{const lean=.012*(rnd(w.seed,k)-.5);w.sweep('peg.'+id,'wood',tone(w,k,ash),[[x+lean,0,z+.028],[x,by*.45,z+.012],[x,by+.075,z]],t=>t<.12?mix(.004,.012,t/.12):.0145,{n:w.detail(8,6,5),wear:.7,dirt:.35})}
    for (const s of signs) {
      const back=[s*W,by,-L]
      rail(w,'spar.'+s,[back[0],by,back[2]-.05],[s*.030,by,front[2]],[.070,.070],s+3,oak,{...side,cut:.010})
      for (let i=0;i<m.pegs;i++) { const t=(i+.55)/(m.pegs+.35),q=between(back,[s*.030,by,front[2]],t); peg(s+'.'+i,q[0],q[2],i+20*(s+2)) }
    }
    for (const [i,t] of [.04,.42,.72].entries()) {
      const x=mix(W,.030,t),z=mix(-L,front[2],t); rail(w,'rung.'+i,[-x,by+.006,z],[x,by+.006,z],[.050,.050],i+12,ash,{cut:.008})
      const n=[4,2,0][i]; for (let k=0;k<n;k++) peg('rung.'+i+'.'+k,((k+.5)/n*2-1)*x*.72,z,60+i*9+k)
    }
    cord(w,'lashing',path(w.detail(48,28,14),t=>[.082*cos(t*4*TAU),by+.046*sin(t*4*TAU),front[2]-.075+.055*t]),.0075)
    bar(w,'eye',path(w.detail(16,10,6),t=>[.034*cos(t*TAU),by,L+.095+.040*sin(t*TAU)]),.0075)
  },
  tineHarrow(w,b,m) {
    const L=m.length/2,by=m.barY,X0=1.5*m.pitch
    w.rig='frame'
    for (let i=0;i<m.bars;i++) {
      const x=(i-1.5)*m.pitch,off=(i-1.5)*.025
      rail(w,'bar.'+i,[x,by,-L],[x,by,L],[.055,.055],i+2,weathered,{...side,cut:.007})
      for (let j=0;j<m.rows;j++) {
        const z=(j-2)*m.rowPitch+off
        // Square forged tines, driven from above and drawn to a point.
        block(w,'tine.'+i+'.'+j,'steel',tone(w,i*7+j+90,[forged,0x4b443c,0x56483a]),[[0,.0012,.0012,x,z+.004],[.05,.0055,.0055,x,z+.003],[.13,.008,.008,x,z],[by+.030,.008,.008,x,z],[by+.034,.011,.011,x,z],[by+.041,.009,.009,x,z]],{cut:.0012,wear:(p,y)=>y<.09?.8:.2})
      }
    }
    for (const [i,z] of [-.33,.33].entries()) {
      rail(w,'cross.'+i,[-X0-.03,by+.045,z],[X0+.03,by+.045,z],[.050,.035],i+12,weathered,{cut:.006})
      nails(w,b,'bolt.'+i,[0,1,2,3].map(k=>[(k-1.5)*m.pitch,by+.063,z]),.008)
    }
    for (const s of signs) {
      b.box('eye.plate.'+s,'steel',[s*X0,by,L+.002],[.040,.040,.004],{rig:'frame',color:forged,radius:.001})
      bar(w,'eye.'+s,path(w.detail(14,9,6),t=>[s*X0,by+.016*sin(t*TAU),L+.018+.016*cos(t*TAU)]),.0045)
      for (const z of signs) w.sweep('band.'+s+'.'+z,'steel',forged,path(w.detail(16,10,8),t=>{const [x,y]=oblong(.0285,.0285,.007,t);return [s*X0+x,by+y,z*(L-.03)]}),[.011,.0016],{closed:true,n:w.detail(8,6,4),normal:[0,0,1],wear:.4})
    }
    w.rig='fixed'
    const n=2*Math.round(m.bridle/.036)
    chain(w,b,'chain','chain',state=>{
      const t=state.stand,frame=point.bind(null,harrowFrame(m,state.stand))
      const drop=Math.sqrt(m.bridle**2-X0**2)
      const pts=signs.flatMap(s=>{
        const q=path(12,u=>{
          const v=s<0?u:1-u,sag=sin(PI*v)
          // Flat: pulled out over the ground. Leaned: a slack loop below the top edge.
          const ground=[s*X0*(1-v),Math.max(v>.92?.0175:.0135,(by-.012)*(1-v)**2.2),L+.03+.345*v]
          const a=frame([s*X0,by,L+.03]),hung=[s*X0*(1-v)-s*.02*sag,a[1]-drop*v-.02*sag,a[2]+.044*limit(v*6)+.213*(drop*v+.02*sag)]
          return between(ground,hung,t).map((c,i)=>i===1?Math.max(.0135,c):c)
        })
        return s<0?q:q.slice(1)
      })
      return links(pts,n)
    },{link:.047,wire:.0042,key:'stand',scale:i=>i===n/2?1.45:1})
  },
  dungFork(w,b,m) {
    w.rig='tool'
    const [,r,z]=m.end
    w.sweep('handle','wood',tone(w,3,ash),path(w.detail(16,9,5),t=>[0,mix(r,.0435,t)+.004*sin(PI*t),mix(z,.07,t)]),t=>t<.03?.0165:mix(.018,.0152,t),{n:w.detail(14,9,6),wear:.5,light:(t,a)=>.95+.05*sin(TAU*a*2+9*t)})
    turned(w,'socket','steel',forged,[[.0175,-.10],[.0195,-.10],[.0195,-.085],[.018,-.08],[.0125,.075],[.011,.09],[0,.095]],{at:[0,.0435,.11],axis:'z',n:w.detail(16,10,7),wear:.35})
    nails(w,b,'rivet',[[0,.062,.045]],.005)
    for (let i=0;i<m.tines;i++) {
      const x=(i-1.5)*.072
      const line=curve([[x*.12,.0435,.19],[x*.55,.043,.206],[x*.90,.037,.230],[x*1.01,.025,.268],[x,.013,.312],[x,.0068,.36],[x*.99,.022,.47],[x*.97,.0705,m.tip]],w.detail(34,16,9))
      w.sweep('tine.'+i,'steel',0x5a5751,line,t=>t<.4?mix(.0085,.0065,t/.4):mix(.0065,.0012,((t-.4)/.6)**2),{n:w.detail(9,6,4),wear:(px,py,pz)=>pz>.3?.9:.3})
    }
  },
  hayRake(w,b,m) {
    w.rig='tool'
    const [,r,z]=m.end,H=m.headY,h=m.headZ,split=-.40,sy=.082
    w.sweep('handle','wood',tone(w,3,ash),path(w.detail(18,10,6),t=>[0,mix(r,sy,t)+.004*sin(PI*t),mix(z,split,t)]),t=>t<.02?.0145:.016,{n:w.detail(14,9,6),wear:.5,light:(t,a)=>.95+.05*sin(TAU*a*2+9*t)})
    // The green handle is sawn down the middle and spread, a cord stops the split.
    for (const s of signs) w.sweep('bow.'+s,'wood',tone(w,3,ash),curve([[s*.0065,sy-.003,split+.05],[s*.011,sy+.002,split-.04],[s*.055,sy+.009,split-.18],[s*.125,sy+.018,split-.33],[s*.175,H,h-.004],[s*.180,H+.001,h-.026]],w.detail(18,10,6)),[.0085,.0115],{n:w.detail(9,6,4),normal:X,wear:.3})
    cord(w,'binding',path(w.detail(64,36,18),t=>[.0185*cos(t*TAU*5),sy+.0185*sin(t*TAU*5),split+.022-.040*t]),.0035,{n:w.detail(6,4,3)})
    rail(w,'head',[-.37,H,h],[.37,H,h],[.034,.038],5,elm,{cut:.007})
    for (let i=0;i<m.teeth;i++) {
      const x=(i-(m.teeth-1)/2)*.066
      w.sweep('tooth.'+i,'wood',tone(w,i+10,ash),[[x,H+.027,h],[x,H,h],[x,.035,h],[x,.008,h],[x,0,h]],(t,j)=>[.0075,.0075,.007,.0055,.003][j],{n:w.detail(8,6,4),wear:.4})
    }
  },
  scythe(w,b,m) {
    w.rig='tool'
    const [,ry,rz]=m.ring,sway=z=>.026*sin((z+.75)*TAU/1.7)
    w.sweep('snath','wood',tone(w,3,ash),path(w.detail(24,13,7),t=>{const z=mix(-.75,.74,t);return [sway(z),.02,z]}),t=>t<.02?.0165:mix(.0185,.020,t),{n:w.detail(14,9,6),wear:.45,light:(t,a)=>.95+.05*sin(TAU*a*2+9*t)})
    for (const [i,z] of [-.66,0].entries()) {
      const x=sway(z)
      stave(w,'stem.'+i,[x+.004,.018,z],[-.075,.128,z],.0115,i+12,ash)
      w.sweep('grip.'+i,'wood',tone(w,i+15,ash),path(w.detail(10,6,3),t=>[-.075,.132,z+mix(-.062,.062,t)]),t=>.0125+.0035*sin(PI*t),{n:w.detail(12,8,6),wear:.6})
      turned(w,'collar.'+i,'wood',tone(w,i+18,ash),[[.018,-.018],[.0255,-.013],[.0255,.013],[.018,.018]],{at:[x,.0255,z],axis:'z',n:w.detail(14,9,6)})
    }
    // Hammered blade: a raised rib along the back stiffens the thin web.
    const back=u=>[mix(.012,.86,u),.0075+.004*sin(PI*u),rz+.035+.115*sin(PI*u**.85*.72)-.42*u**2.6],wide=u=>.074*(1-u**3.2)**.62*(.72+.28*limit(u*6))
    const inward=u=>unit([-.35*u,0,-1])
    shell(w,'blade','steel',bright,w.detail(34,18,9),w.detail(4,2,1),(u,v)=>add(add(back(u),mul(inward(u),wide(u)*v)),[0,-.0045*sin(PI*v)-.001*v,0]),.0022,{wear:(x,y,z)=>.5,light:(u,v)=>v>.85?1.35:.92+.06*sin(u*90)*(v>.1?1:0)})
    w.sweep('blade.rib','steel',forged,path(w.detail(34,18,9),u=>add(back(u),[0,.002,0])),t=>[mix(.0055,.002,t),mix(.0045,.002,t)],{n:w.detail(7,5,4),wear:.4})
    // The tang lies along the snath under a ring, tightened by a wedge.
    bar(w,'tang',[[.030,.010,rz+.030],[.026,.030,rz+.010],[.020,.0415,rz-.030],[sway(.62)+.004,.0425,.62]],[.011,.0035],{normal:X})
    for (const [i,z] of [rz-.012,rz-.058].entries()) w.sweep('ring.'+i,'steel',forged,path(w.detail(20,12,8),t=>{const a=t*TAU;return [sway(z)+.0225*cos(a),.0238+.0226*sin(a),z]}),[.009,.0022],{closed:true,n:w.detail(8,6,4),normal:[0,0,1]})
    rail(w,'wedge',[sway(.6)-.008,.0420,.60],[sway(.7)-.008,.0425,.712],[.011,.007],22,oak,{...side,rough:0,cut:.001})
  },
  flail(w,b,m) {
    const r=m.shaft,R=.028,L=m.staff,g=m.gap/2,leather={n:w.detail(8,6,4),wear:.3}
    w.rig='staff'
    w.sweep('staff','wood',tone(w,3,ash),path(w.detail(16,9,5),t=>[.002*wobble(w.seed,5,t,1)*sin(PI*t),0,mix(0,L-.012,t)]),t=>t<.13?m.radii[0]-(r*.35)*limit((t-.02)/.08):r,{n:w.detail(14,9,6),wear:.55,light:(t,a)=>.95+.05*sin(TAU*a*2+9*t)})
    // Greased leather caps on both sticks meet in two linked loops.
    turned(w,'staff.cap','cloth',hide,[[r+.0002,-.075],[r+.0035,-.073],[r+.0035,-.006],[r-.004,.004],[0,.006]],{at:[0,0,L-.004],axis:'z',n:w.detail(16,10,7)})
    cord(w,'staff.lace',path(w.detail(48,28,14),t=>[(r+.0045)*cos(t*TAU*3),(r+.0045)*sin(t*TAU*3),L-.062+.018*t]),.0018,{color:0x8a6a45,n:w.detail(5,4,3)})
    w.sweep('staff.loop','cloth',hide,path(w.detail(20,12,8),t=>[.0115*cos(t*TAU),0,L+g-.014+(g-.004)*sin(t*TAU)]),[.0035,.006],{closed:true,normal:Y,...leather})
    w.rig='club'
    w.sweep('club','wood',tone(w,7,oak),path(w.detail(14,8,5),t=>[0,0,g+mix(.012,m.club,t)]),t=>R*(t<.02||t>.98?.88:.93+.07*sin(PI*limit(t*1.1))),{n:w.detail(16,10,7),wear:.5,light:(t,a)=>.92+.07*sin(TAU*a*3+5*t)})
    turned(w,'club.cap','cloth',hide,[[0,-.006],[R-.006,-.004],[R+.0002,.006],[R+.0002,.070],[R-.002,.072]],{at:[0,0,g+.004],axis:'z',n:w.detail(16,10,7)})
    cord(w,'club.lace',path(w.detail(48,28,14),t=>[(R+.0002)*cos(t*TAU*3),(R+.0002)*sin(t*TAU*3),g+.040+.018*t]),.0018,{color:0x8a6a45,n:w.detail(5,4,3)})
    w.sweep('club.loop','cloth',hide,path(w.detail(20,12,8),t=>[0,.0115*cos(t*TAU),.014+(g-.004)*sin(t*TAU)]),[.0035,.006],{closed:true,normal:X,...leather})
    w.rig='fixed'
  },
  sawBuck(w,b,m) {
    const cy=m.logY,r=m.radius,c=m.cutX,h=m.length/2
    for (const s of signs) {
      for (const q of signs) rail(w,'leg.'+s+'.'+q,[s*m.frameX+q*.004,0,-q*.36],[s*m.frameX+q*.004,.98,q*.30],[.070,.070],s*2+q+4,oak,{...side,cut:.009,rough:0})
      if (w.lod!=='far') b.rod('peg.'+s,'wood',[s*m.frameX-.046,.535,0],[s*m.frameX+.046,.535,0],.012,{color:tone(w,s+8,pine)})
    }
    for (const q of signs) {
      const z=y=>-q*.36+q*.66*y/.98
      rail(w,'stretcher.'+q,[-.36,.22,z(.22)],[.36,.22,z(.22)],[.032,.055],q+12,weathered)
    }
    stave(w,'spreader',[-.35,.44,0],[.35,.44,0],.018,15,weathered)
    log(w,'log',[-h,cy,0],[c-.0022,cy,0],r,{key:17,n:w.detail(26,16,10),rings:w.detail(10,4,2)})
    log(w,'log.off',[c+.0022,cy,0],[h,cy,0],r,{key:17,n:w.detail(26,16,10),rings:w.detail(10,4,2)})
    // Space the cut arc along its chord. Clamping only the height folds
    // the rim back over itself once the cut passes the centre.
    const nu=w.detail(40,26,14),q=r*.93
    const rim=(cut,u,v)=>{
      const a=u*TAU,t=a>PI?a-TAU:a,level=r-cut*(2*r-.022)
      const angle=Math.acos(Math.max(-1,Math.min(1,level/q)))
      const z=abs(t)<angle?sin(angle)*t/angle:sin(t)
      return [c+(v-.5)*.0046,cy+Math.min(level,q*cos(t)),q*z]
    }
    w.rig='kerf'
    w.skin('kerf','wood',0xc49c66,nu,1,(u,v)=>[...rim(0,u,v),v*.02,u*2,.8])
    b.bindings.set('kerf',mesh=>{
      const g=mesh.geometry,p=g.attributes.position
      return ({state})=>{
        for (let j=0,k=0;j<2;j++) for (let i=0;i<=nu;i++) p.setXYZ(k++,...rim(state.cut,i/nu,j))
        p.needsUpdate=true
        g.computeVertexNormals();g.computeBoundingBox();g.computeBoundingSphere()
      }
    })
    // Frame saw: two arms about a middle bar, the cord above strains the blade.
    w.rig='saw'
    const n=w.detail(66,0,0),K=.41
    const teeth=n?path(2*n,t=>[mix(-K+.02,K-.02,t),0]).map(([x],i)=>[x,i%2?0:.006]):[[-K+.02,0],[K-.02,0]]
    b.plate('blade','steel',[...teeth,[K+.012,.012],[K+.012,.042],[-K-.012,.042],[-K-.012,.012]],.0016,{rot:[0,PI/2,0],bevel:0,color:bright,wear:.6,rig:'saw'})
    for (const s of signs) {
      w.sweep('arm.'+s,'wood',tone(w,20,ash),curve([[0,-.004,s*(K+.004)],[0,.10,s*(K+.012)],[0,.27,s*(K+.004)],[0,.40,s*(K+.010)],[0,.445,s*(K+.028)]],w.detail(14,8,5)),(t)=>[.0125,mix(.022,.013,abs(2*t-1)**1.5)],{n:w.detail(10,7,5),normal:X,wear:.45})
      b.rod('blade.pin.'+s,'steel',[-.017,.027,s*(K+.002)],[.017,.027,s*(K+.002)],.004,{rig:'saw',color:iron})
      for (const x of signs) cord(w,'strain.'+s+'.'+x,path(w.detail(10,6,3),t=>[x*mix(.012,.003,t),.420,s*mix(K+.012,.0,t)]),.0032,{n:w.detail(6,4,3)})
    }
    rail(w,'bar',[0,.27,-K],[0,.27,K],[.018,.030],22,ash,{...side,rough:0})
    rail(w,'toggle',[0,.435,0],[0,.255,.021],[.020,.007],23,ash,{side:[0,0,1],rough:0,cut:.002})
    w.rig='fixed'
  },
  grindstone(w,b,m) {
    const R=m.radius,A=m.axis,bx=.115,h=.062,top=.655,T=.052
    for (const s of signs) {
      rail(w,'beam.'+s,[s*bx,top-.035,-.49],[s*bx,top-.035,.49],[.058,.070],s+2,oak,{...side,cut:.008})
      for (const z of signs) rail(w,'leg.'+s+'.'+z,[s*.20,0,z*.46],[s*(bx+.004),top-.03,z*.39],[.055,.055],s*2+z+6,oak,{...side,cut:.008,rough:0})
      rail(w,'foot.rail.'+s,[s*.178,.16,-.442],[s*.178,.16,.442],[.030,.055],s+12,weathered,side)
      // Half-open bearing blocks carry the axle.
      block(w,'bearing.'+s,'wood',tone(w,s+15,oak),[[top-.002,.026,.050,s*bx,0],[top+.030,.026,.042,s*bx,0]],{cut:.005})
      bar(w,'bearing.cap.'+s,[[s*bx,top+.004,-.058],[s*bx,top+.030,-.030],[s*bx,A+.016,0],[s*bx,top+.030,.030],[s*bx,top+.004,.058]],[.014,.0028],{normal:X})
      board(w,'trough.side.'+s,[[s*(bx-.039),.335,-.40],[s*(bx-.039),.335,.40]],[[s*(bx-.039),top-.012,-.40],[s*(bx-.039),top-.012,.40]],.018,s+20,weathered)
    }
    for (const z of signs) {
      rail(w,'end.'+z,[-.20,.50,z*.445],[.20,.50,z*.445],[.040,.060],z+24,oak)
      rail(w,'foot.end.'+z,[-.195,.24,z*.452],[.195,.24,z*.452],[.032,.050],z+27,weathered)
      board(w,'trough.end.'+z,[[-.066,.335,z*.375],[.066,.335,z*.375]],[[-.066,top-.02,z*.395],[.066,top-.02,z*.395]],.020,z+30,weathered)
    }
    board(w,'trough.base',[[-.085,.327,-.41],[-.085,.327,.41]],[[.085,.327,-.41],[.085,.327,.41]],.020,33,weathered)
    for (const z of [-.24,.24]) rail(w,'trough.bearer.'+z,[-.178,.298,z],[.178,.298,z],[.045,.040],z*10+36,oak)
    w.skin('water','water',0x5e6b5c,1,1,(u,v)=>[mix(-.066,.066,v),m.water,mix(-.372,.372,u),u,v,1],{wear:0,dirt:0})
    w.rig='stone'
    // Sandstone, worn slightly out of round and darker where the grit is wet.
    const n=w.detail(64,36,20),wear=u=>R-.0025+.0025*wobble(w.seed,40,u,3),q=m.width/2
    const rows=[[.05,-q],[.985,-q],[1,-q+.005],[1,q-.005],[.985,q],[.05,q]]
    w.skin('stone','clay',0xae9f86,n,rows.length*2-3,(u,v,i,j)=>{
      const [k,x]=rows[(j+1)>>1],a=u*TAU,p=k*wear(u)
      return [x,p*cos(a),p*sin(a),(j===4||j===5?u*TAU*R:p*cos(a))/.28,(j===4||j===5?x:p*sin(a))/.28,(k>.9?.90:1)+.07*wobble(w.seed,44,u,2)]
    },{seam:true,wear:.05,dirt:.1})
    for (const s of signs) {
      block(w,'nave.'+s,'wood',tone(w,46,oak),[[-.040,.006,.040,s*(q+.004),0],[.040,.006,.040,s*(q+.004),0]],{cut:.003})
    }
    beam(w,'axle',[-.165,0,0],[.175,0,0],[.022,.022],{name:'steel',color:forged,cut:.006,rough:0,wear:.5})
    const g=m.grip,C=m.crank
    bar(w,'crank',[[.168,0,0],[.190,.004,0],[.205,.03,0],[.208,C*.5,0],[.210,C-.03,0],[.222,C-.004,0],[.240,C,0],[g+.012,C,0]],[.011,.009],{normal:[0,0,1]})
    turned(w,'crank.grip','wood',tone(w,48,ash),[[.010,-.046],[.0165,-.044],[.0195,-.015],[.0185,.02],[.0165,.044],[.010,.046]],{at:[g-.040,C,0],axis:'x',n:w.detail(16,10,7),wear:.6})
    w.rig='fixed'
  },
  waterTrough(w,b,m) {
    const T=m.rim,D=T-m.base,L=1.0,[ox,oz]=m.opening,Z=.225,n=w.detail(22,14,8),N=w.detail(30,14,6),wood=tone(w,3,weathered)
    const section=(t,x)=>{
      const a=PI*t,c=cos(a),s=sin(a),f=s*(.004*wobble(w.seed,8,x*.5+.5+t*.13,3)+.003*sin(t*40+x*3)),k=1-.03*x
      return [T-(D*k+f)*s**.72,(Z*k+f)*Math.sign(c)*abs(c)**.72]
    }
    w.skin('trunk','wood',wood,n,N,(u,v)=>{const x=mix(-L,L,v),[y,z]=section(u,x);return [x,y,z,v*2*L/.28,u*2.2,.86+.14*abs(cos(u*n*PI/2))]},{wear:.3})
    for (const s of signs) w.skin('trunk.end.'+s,'wood',tone(w,5,pine),n,w.detail(10,4,2),(u,v)=>{
      const [y,z]=section(u,s*L),p=mix(T,y,v),q=z*v,d=Math.hypot(T-.06-p,q)
      return [s*L,p,q,p/.28,q/.28,.74+(w.lod==='near'?.10*cos(d*330):0)]
    },{centre:true,reverse:s>0})
    // Rim boards and basin share one outline, so no edge stays open.
    const nu=w.detail(48,32,20),deep=[[0,T],[.007,T-.012],[.018,mix(T,m.floor,.6)],[.034,m.floor+.03],[.062,m.floor+.006],[.10,m.floor]]
    const ring=(d,u)=>oblong(ox-d,oz-d*.8,.06,u)
    w.skin('rim','wood',wood,nu,1,(u,v)=>{
      const i=ring(0,u),e=oblong(L,Z,0,u),k=1-.03*e[0],x=mix(i[0],e[0],v),z=mix(i[1],e[1]*k,v)
      return [x,T,z,x/.28,z/.28,1.04-.06*v]
    },{reverse:true,wear:.5})
    w.skin('basin','wood',tone(w,3,elm),nu,deep.length,(u,v,i,j)=>{
      const [d,y]=deep[Math.min(j,deep.length-1)],[x,z]=j<deep.length?ring(d,u):[0,0]
      return [x,y,z,x/.28,(z+y)/.28,mix(1,.55,limit((T-y)/.25))]
    },{dirt:.35})
    for (const s of signs) {
      rail(w,'bearer.'+s,[s*.62,.10,-.27],[s*.62,.10,.27],[.17,.20],s+12,oak,{...side,cut:.014})
      for (const z of signs) block(w,'chock.'+s+'.'+z,'wood',tone(w,s+z*2+16,oak),[[.198,.050,.050,s*.62,z*.186],[.262,.046,.0245,s*.62,z*.2115]],{cut:.004})
      bar(w,'dog.'+s,[[s*(L+.002),T-.045,-.075],[s*(L+.008),T-.045,-.07],[s*(L+.008),T-.045,.07],[s*(L+.002),T-.045,.075]],[.009,.004],{normal:Y})
    }
    const level=state=>m.floor+Math.max(.004,state.fill*(T-.045-m.floor)),inset=y=>{
      let i=1
      while (i<deep.length-1&&deep[i][1]>y) i++
      return mix(deep[i-1][0],deep[i][0],limit((deep[i-1][1]-y)/(deep[i-1][1]-deep[i][1])))
    }
    w.rig='water'
    w.skin('water','water',0x55675f,nu,1,(u,v)=>{const y=level(w.plan.state),[x,z]=ring(inset(y),u);return [x*v,y,z*v,x*v,z*v,1]},{centre:true,reverse:true,wear:0,dirt:0})
    w.rig='fixed'
    b.bindings.set('water',mesh=>({state})=>{
      mesh.visible=state.fill>0
      const g=mesh.geometry,p=g.attributes.position,y=level(state),d=inset(y)
      for (let j=0,k=0;j<2;j++) for (let i=0;i<=nu;i++) {const [x,z]=ring(d,i/nu);p.setXYZ(k++,x*j,y,z*j)}
      p.needsUpdate=true
      g.computeBoundingBox();g.computeBoundingSphere()
    })
  },
  drawWell(w,b,m) {
    const [ri,ro]=m.ring,rc=(ri+ro)/2,[,dy]=m.drum,r=m.drumRadius,H=m.rim,PX=.70
    // Coursed field stone around a dark shaft, closed by a dressed coping.
    turned(w,'core','clay',0x4e4a43,[[ro-.03,0],[ro-.03,H-.10],[ri+.03,H-.10],[ri+.03,.02],[0,.02]],{n:w.detail(28,20,14),light:(u,q,y)=>q<ri+.04?mix(.16,.7,limit(y/H)**2):.8,dirt:.3})
    let y=0
    ;[.18,.17,.17,.16].forEach((h,j)=>{
      const n=[13,14,13,15][j]
      for (let i=0;i<n;i++) {
        const k=j*37+i,a=TAU*(i+j*.5+.18*(rnd(w.seed,k)-.5))/n,c=rc+.006*(rnd(w.seed,k+9)-.5)
        stone(w,'stone.'+j+'.'+i,[c*sin(a),y+h/2,c*cos(a)],[PI*ro/n*(.96+.05*rnd(w.seed,k+4)),h*.52,(ro-ri)/2],{key:k+3,turn:a,color:tone(w,k,rock),rough:.05,edge:.42,n:w.detail(12,8,6)})
      }
      y+=h
    })
    for (let i=0;i<9;i++) {
      const a=TAU*(i+.5)/9,g=.017
      shell(w,'coping.'+i,'clay',tone(w,i+160,[0x9a9383,0x8d8779,0xa49c8a]),w.detail(6,4,2),1,(u,v)=>{const q=a+(u-.5)*(TAU/9-g),R=mix(ri-.02,ro+.02,v);return [R*sin(q),H-.050+.002*sin(i*7+u*3),R*cos(q)]},.098,{light:()=>.96+.06*rnd(w.seed,i)})
    }
    for (const s of signs) {
      rail(w,'post.'+s,[s*PX,0,0],[s*PX,1.99,0],[.105,.105],s+3,oak,{...side,cut:.012})
      rail(w,'tie.'+s,[s*PX,1.965,-.64],[s*PX,1.965,.64],[.080,.085],s+6,oak,{...side,cut:.009})
      for (const z of signs) {
        rail(w,'brace.'+s+'.'+z,[s*PX,1.60,z*.045],[s*PX,1.93,z*.36],[.055,.055],s*2+z+12,oak,{...side,rough:0})
        rail(w,'rafter.'+s+'.'+z,[s*PX,1.965,z*.66],[s*PX,2.375,z*.012],[.060,.065],s*2+z+20,oak,{...side,rough:0})
      }
      rail(w,'king.'+s,[s*PX,2.0,0],[s*PX,2.33,0],[.06,.06],s+28,oak,{...side,rough:0})
      turned(w,'bush.'+s,'steel',forged,[[.022,-.062],[.034,-.062],[.034,.062],[.022,.062]],{at:[s*PX,dy,0],axis:'x',n:w.detail(16,10,7)})
    }
    for (const z of signs) {
      for (let j=0;j<4;j++) {const t=.07+j*.29,q=[mix(1.965,2.375,t),z*mix(.66,.012,t)];rail(w,'lath.'+z+'.'+j,[-.94,q[0]+.044,q[1]+z*.022],[.94,q[0]+.044,q[1]+z*.022],[.035,.022],z+j*3+34,weathered,{side:[0,-.53*z,.845],rough:0})}
      shingles(w,'shingle.'+z,[-.97,.97],[1.957,z*.755],[2.405,z*.020],6,w.detail(15,11,7))
    }
    for (const z of signs) rail(w,'cap.'+z,[-.985,2.408,z*.040],[.985,2.408,z*.040],[.115,.020],z+50,weathered,{side:[0,-.53*z,.845],wear:.3})
    w.rig='drum'
    w.skin('drum','wood',tone(w,54,oak),w.detail(12,12,8),w.detail(8,4,1),(u,v)=>{const a=u*TAU;return [mix(-.53,.53,v),r*cos(a),r*sin(a),v*1.06/.28,u*2,.95]},{seam:true,wear:.4})
    for (const s of signs) {
      w.skin('drum.end.'+s,'wood',tone(w,55,pine),w.detail(12,12,8),1,(u,v)=>{const a=u*TAU;return [s*.53,r*v*cos(a),r*v*sin(a),v*cos(a)*r/.28,v*sin(a)*r/.28,.85]},{seam:true,centre:true,reverse:s>0})
      turned(w,'drum.band.'+s,'steel',forged,[[r,-.014],[r+.004,-.014],[r+.004,.014],[r,.014]],{at:[s*.47,0,0],axis:'x',n:w.detail(24,14,8)})
    }
    b.rod('spindle','steel',[-.775,0,0],[.80,0,0],.016,{rig:'drum',color:iron,wear:.4})
    // Turns already on the drum. The free end leaves the last one at +Z.
    cord(w,'coil',path(w.detail(26*6,14*6,8*4),t=>{const a=TAU*(6*t);return [-.005-.024*6*(1-t),(r+m.rope)*sin(a),(r+m.rope)*cos(a)]}),m.rope,{n:w.detail(7,5,3)})
    const C=m.crank,g=m.gripX
    bar(w,'crank',[[.78,0,0],[.815,0,0],[.830,.03,0],[.832,C*.5,0],[.834,C-.03,0],[.846,C,0],[.87,C,0],[g+.008,C,0]],[.013,.011],{normal:[0,0,1]})
    turned(w,'crank.grip','wood',tone(w,58,ash),[[.012,-.058],[.018,-.055],[.0205,-.01],[.0195,.03],[.0175,.054],[.012,.057]],{at:[g-.058,C,0],axis:'x',n:w.detail(16,10,7),wear:.6})
    // Rope between drum and bail, measured again whenever the drum turns.
    w.rig='rope'
    const end=state=>m.low+state.wind*m.travel+m.bail,z=r+m.rope,low=end({wind:.5})
    cord(w,'rope',path(w.detail(48,20,2),t=>[0,mix(dy,low,t),z]),m.rope,{n:w.detail(7,5,3)})
    b.bindings.set('rope',mesh=>{
      const g=mesh.geometry,p=g.attributes.position,rest=Array.from({length:p.count},(_,i)=>(dy-p.getY(i))/(dy-low))
      return ({state})=>{
        rest.forEach((q,i)=>p.setY(i,mix(dy,end(state),q)))
        p.needsUpdate=true
        g.computeBoundingBox();g.computeBoundingSphere()
      }
    })
    w.rig='bucket'
    pail(w,b,'bucket',m.bucket,.25,m.bail)
    w.rig='fixed'
  },
  hayRack(w,b,m) {
    const F=m.frameX,[ry,rz]=m.rail,leg=y=>-.42+.82*y/m.height
    for (const s of signs) {
      for (const q of signs) rail(w,'leg.'+s+'.'+q,[s*F+q*.004,0,-q*.42],[s*F+q*.004,m.height,q*.40],[.070,.070],s*2+q+4,oak,{...side,cut:.009,rough:0})
      if (w.lod!=='far') b.rod('peg.'+s,'wood',[s*F-.046,.666,0],[s*F+.046,.666,0],.012,{color:tone(w,s+8,pine)})
      rail(w,'tie.'+s,[s*(F-.052),.30,leg(.30)+.03],[s*(F-.052),.30,-leg(.30)-.03],[.034,.070],s+10,weathered,side)
    }
    stave(w,'rail.low',[-F-.09,m.low,0],[F+.09,m.low,0],.036,12,oak,{n:w.detail(12,8,6)})
    rail(w,'stretcher',[-F-.06,.345+.02,0],[F+.06,.365,0],[.045,.060],14,weathered)
    for (const q of signs) {
      stave(w,'rail.'+q,[-F-.09,ry,q*rz],[F+.09,ry,q*rz],.027,q+16,oak)
      for (let i=0;i<13;i++) {
        const x=(i-6)*.127
        stave(w,'rung.'+q+'.'+i,[x,m.low+.012,q*.012],[x+.004*(rnd(w.seed,i+q*20)-.5),ry+.055,q*(rz+.036)],[.0125,.0105],i+q*20+40,ash,{n:w.detail(8,6,4),steps:w.detail(3,2,1),bow:.004})
      }
    }
    // Rounded ends take a share of the grid, the bale between them stays even.
    const end=v=>{const k=.13,L=F-.055,q=Math.min(v,1-v),s=v<.5?-1:1,a=limit(q/k)*PI/2;return q<k?[s*(L-.08*(1-cos(a))),sin(a)**.55]:[mix(-L+.08,L-.08,(v-k)/(1-2*k)),1]}
    const y0=m.low+.040,yt=y0+m.heap,edge=ry+.01,W=y=>.018+(Math.min(y,edge)-y0)*.60
    w.rig='hay'
    heap(w,'hay',(u,v)=>{
      const q=abs(2*(((u+.5)%1))-1),s=((u+.5)%1)<.5?-1:1,[x,e]=end(v)
      const [y,z]=q>.45?[mix(edge,y0,((q-.45)/.55)),W(mix(edge,y0,(q-.45)/.55))]:[edge+(yt-edge)*cos(q/.45*PI/2)**.8,W(edge)*sin(q/.45*PI/2)**.7]
      const c=y0+.30
      return [x,c+(y-c)*e,s*z*e]
    },[w.detail(48,28,16),w.detail(60,30,14)],w.detail(700,240,0),{name:'hay',fibre:[10,2],color:meadow,tones:grass,rough:.055,wisps:w.detail(1500,700,230),wisp:w.lod==='far'?[.3,.48]:[.18,.36],length:[.07,.24],calm:(u,v)=>limit((.5-abs(u%1-.5))*14)*limit(end(v)[1]*2-.8),
      bound:([x,y,z])=>[Math.max(-F-.05,Math.min(F+.05,x)),y,z]})
    // Compress the top of the load smoothly. A hard cut flattens both
    // sides of the stalks into the same plane.
    const cap=m.heap*.1
    reshape(b,'hay','fill',([x,y,z],t)=>{
      const top=yt-aboveFloor(yt-y,0,cap)
      const q=y0+(top-y0)*t
      return [x,q,z*Math.max(.3,W(Math.max(y0,q))/W(Math.max(y0,y)))]
    })
    w.rig='fixed'
  },
  chickenCoop(w,b,m) {
    const [hx,hz]=m.half,F=m.floor,E=m.eave,top=z=>mix(m.ridge,E,abs(z)/hz),[px,py,ph]=m.hole,T=.020
    for (const x of signs) for (const z of signs) rail(w,'post.'+x+'.'+z,[x*(hx-.04),0,z*(hz-.04)],[x*(hx-.04),E-.01,z*(hz-.04)],[.062,.062],x*2+z+4,oak,{...side,cut:.007,rough:0})
    for (const z of signs) {
      rail(w,'sill.'+z,[-hx+.002,F-.040,z*(hz-.034)],[hx-.002,F-.040,z*(hz-.034)],[.050,.070],z+10,oak)
      rail(w,'plate.'+z,[-hx+.002,E-.045,z*(hz-.034)],[hx-.002,E-.045,z*(hz-.034)],[.050,.055],z+13,oak)
    }
    for (const x of signs) rail(w,'cross.'+x,[x*(hx-.034),F-.041,-hz+.06],[x*(hx-.034),F-.041,hz-.06],[.050,.068],x+16,oak,side)
    for (let i=0;i<6;i++) {const q=(2*hz-.02)/6,z=(i-2.5)*q;board(w,'floor.'+i,[[-hx+.005,F+.006,z+q/2-.001],[hx-.005,F+.006,z+q/2-.001]],[[-hx+.005,F+.006,z-q/2+.001],[hx-.005,F+.006,z-q/2+.001]],.018,i+20,weathered)}
    // Upright boards; two of them leave the pop-hole open.
    const n=10,q=2*hx/n
    for (const s of signs) for (let i=0;i<n;i++) {
      const x=-hx+(i+.5)*q,open=s>0&&abs(x-px)<q,z=s*(hz+T/2-.004)
      const piece=(id,lo,hi)=>board(w,id,[[x+q/2-.0015,lo,z],[x+q/2-.0015,hi,z]],[[x-q/2+.0015,lo,z],[x-q/2+.0015,hi,z]],T,i+s*20+50,weathered,{wear:.3})
      const drop=.012*rnd(w.seed,i+s*9)
      if (open) {piece('wall.'+s+'.'+i,F-.065-drop,py);piece('wall.top.'+s+'.'+i,py+ph,E+.006)}
      else piece('wall.'+s+'.'+i,F-.065-drop,E+.006)
      nails(w,b,'nail.'+s+'.'+i,[[x,F-.04,z+s*T/2],[x,E-.045,z+s*T/2]],.004)
    }
    for (const s of signs) for (let i=0;i<7;i++) {
      const k=2*hz/7,z=-hz+(i+.5)*k,x=s*(hx+T/2-.004),a=z-k/2+.0015,c=z+k/2-.0015,drop=F-.065-.012*rnd(w.seed,i+s*11+5)
      const t=p=>top(p)+(i===3?0:.0)-.004
      if (i===3) for (const [e,[u,v]] of [[a,0],[0,c]].entries()) board(w,'gable.'+s+'.'+i+'.'+e,[[x,drop,u],[x,t(u),u]],[[x,drop,v],[x,t(v),v]],T,i+s*12+90,weathered,{cut:.001})
      else board(w,'gable.'+s+'.'+i,[[x,drop,a],[x,t(a),a]],[[x,drop,c],[x,t(c),c]],T,i+s*12+90,weathered,{wear:.3})
    }
    // Keeper's door on the end wall, hung on two strap hinges.
    const dx=hx+T+.004,dz=[-.20,.20]
    for (let i=0;i<3;i++) {const z=mix(...dz,i/3)+.002,e=mix(...dz,(i+1)/3)-.002;board(w,'door.board.'+i,[[dx,.62,z],[dx,1.17,z]],[[dx,.62,e],[dx,1.17,e]],.016,i+110,pine)}
    for (const y of [.72,1.07]) {
      rail(w,'door.ledge.'+y,[dx+.014,y,dz[0]+.012],[dx+.014,y,dz[1]-.012],[.016,.055],y*10+114,pine,{side:X,rough:0})
      bar(w,'door.hinge.'+y,[[dx+.0235,y,dz[0]-.055],[dx+.0235,y,dz[0]+.02],[dx+.0235,y,.08]],[.013,.0022],{normal:Y})
      b.rod('door.pin.'+y,'steel',[dx+.020,y-.026,dz[0]-.012],[dx+.020,y+.026,dz[0]-.012],.007,{color:forged})
      nails(w,b,'door.nail.'+y,[[dx+.0255,y,-.13],[dx+.0255,y,-.02],[dx+.0255,y,.06]],.004)
    }
    rail(w,'door.catch',[dx+.012,.895,.155],[dx+.012,.895,.265],[.014,.030],120,oak,{side:X,rough:0})
    b.rod('door.catch.pin','steel',[dx+.004,.895,.185],[dx+.023,.895,.185],.006,{color:forged})
    // Lapped roof boards under a capped ridge.
    for (const s of signs) {
      const rise=m.ridge-E,run=hz,l=Math.hypot(rise,run),u=[-rise/l,s*run/l],v=[run/l,s*rise/l],R=5,span=.625
      const at=(x,d,h)=>[x,m.ridge+.012+u[0]*d+v[0]*h,u[1]*d+v[1]*h]
      for (let j=0;j<R;j++) {
        const d1=span-j*span/R,d0=Math.max(.004,d1-span/R*1.24)
        board(w,'roof.'+s+'.'+j,[at(-.72,d1,.030),at(.72,d1,.030)],[at(-.72,d0,.012),at(.72,d0,.012)],.018,j+s*7+130,weathered,{wear:.35})
      }
      for (const x of signs) rail(w,'barge.'+s+'.'+x,at(x*.700,.02,-.028),at(x*.700,span-.015,-.028),[.022,.052],s*2+x+146,oak,{side:X,rough:0})
      rail(w,'cap.'+s,at(-.73,.040,.044),at(.73,.040,.044),[.100,.018],s+152,weathered,{side:[0,u[0],u[1]]})
    }
    // Pop-hole frame, sliding board and its cord.
    const z=hz+T-.004
    for (const s of signs) rail(w,'guide.'+s,[px+s*.142,py-.012,z+.014],[px+s*.142,1.185,z+.014],[.030,.028],s+160,oak,{...side,rough:0})
    rail(w,'threshold',[px-.157,py-.018,z+.022],[px+.157,py-.018,z+.022],[.044,.022],163,oak,{rough:0})
    w.skin('inside','wood',0x18130f,1,1,(u,v)=>[mix(-hx+.04,.30,u),mix(F+.016,E-.07,v),hz-.20,u,v,.5])
    for (let i=0;i<w.detail(60,20,0);i++) {
      const d=k=>rnd(w.seed,600+i*5+k),a=TAU*d(2),l=.03+.06*d(3),x=px+(d(0)-.5)*.17,q=hz-.03-.05*d(1)
      w.sweep('litter.'+i,'cloth',straw[i%4],[[x-l*.4*cos(a),F+.017,q],[x+l*.4*cos(a),F+.018+.02*d(4),q+.03*abs(sin(a))]],.0016,{n:3,cap:false,dirt:0,wear:0})
    }
    w.rig='door'
    board(w,'pop.door',[[px+.124,py-.006,z+.013],[px+.124,py+ph+.030,z+.013]],[[px-.124,py-.006,z+.013],[px-.124,py+ph+.030,z+.013]],.015,170,pine,{wear:.4})
    rail(w,'pop.batten',[px-.115,py+.075,z+.027],[px+.115,py+.075,z+.027],[.014,.032],171,pine,{rough:0})
    b.ball('pop.knob','wood',[px,py+ph-.005,z+.030],[.013,.013,.012],{rig:'door',color:0x6d543b})
    w.rig='fixed'
    const foot=m.foot,A=[px,py-.030,z+.052],B=[px,.013,foot[2]],d=unit(sub(B,A)),up=[0,-d[2],d[1]].map(v=>-v)
    board(w,'ladder',[add(A,[.10,0,0]),add(B,[.10,0,0])],[add(A,[-.10,0,0]),add(B,[-.10,0,0])],.022,174,weathered,{wear:.45})
    const L=Math.hypot(...sub(B,A))
    for (let i=0;i<6;i++) {const p=add(add(A,mul(d,(i+.7)*L/6.4)),mul(up,.020));rail(w,'cleat.'+i,add(p,[-.092,0,0]),add(p,[.092,0,0]),[.024,.018],i+176,oak,{side:d,rough:0,wear:.5})}
  },
  beeSkeps(w,b,m) {
    const B=m.bench,X0=.94
    for (const s of signs) {
      rail(w,'post.rear.'+s,[s*X0,0,-.30],[s*X0,1.30,-.30],[.070,.070],s+3,oak,{...side,rough:0,cut:.008})
      rail(w,'post.front.'+s,[s*X0,0,.34],[s*X0,1.475,.34],[.070,.070],s+6,oak,{...side,rough:0,cut:.008})
      rail(w,'bearer.'+s,[s*(X0-.005),B-.058,-.335],[s*(X0-.005),B-.058,.375],[.045,.055],s+9,oak,side)
      rail(w,'rafter.'+s,[s*X0,1.275,-.40],[s*X0,1.503,.46],[.060,.065],s+12,oak,{...side,rough:0})
    }
    rail(w,'plate.rear',[-X0-.09,1.275,-.352],[X0+.09,1.275,-.352],[.035,.060],15,oak)
    rail(w,'plate.front',[-X0-.09,1.440,.392],[X0+.09,1.440,.392],[.035,.060],16,oak)
    for (let i=0;i<3;i++) {const z=-.248+i*.187;board(w,'bench.'+i,[[-X0-.045,B-.015,z+.185],[X0+.045,B-.015,z+.185]],[[-X0-.045,B-.015,z],[X0+.045,B-.015,z]],.030,i+20,weathered,{wear:.35})}
    for (let i=0;i<5;i++) {const y=B-.03+i*.152;board(w,'back.'+i,[[-X0-.03,y,-.345],[X0+.03,y,-.345]],[[-X0-.03,y+.1512,-.345],[X0+.03,y+.1512,-.345]],.018,i+26,weathered)}
    // Boards run down the slope, battens cover their joints.
    const u=unit([0,.228,.86]),v=[0,u[2],-u[1]],at=(x,t,h)=>add(add([x,1.275,-.40],mul(u,mix(-.045,.955,t))),mul(v,h)),n=9,q=2.14/n
    for (let i=0;i<n;i++) {
      const x=(i-(n-1)/2)*q,e=.010*rnd(w.seed,i+30)
      board(w,'roof.'+i,[at(x+q/2-.003,0,.043),at(x+q/2-.003,1-e,.043)],[at(x-q/2+.003,0,.043),at(x-q/2+.003,1-e,.043)],.020,i+34,weathered,{wear:.35})
      if (i) rail(w,'roof.batten.'+i,at(x-q/2,.004,.061),at(x-q/2,.985,.061),[.045,.016],i+46,weathered,{...side,rough:0})
    }
    for (let i=0;i<m.skeps;i++) {
      const cx=(i-(m.skeps-1)/2)*m.pitch,cz=.03,R=m.radius*(.96+.04*rnd(w.seed,i+60)),H=m.height*(.95+.05*rnd(w.seed,i+63)),coils=13,c=tone(w,i+66,[0xb8965a,0xa98850,0xc3a468])
      const shape=t=>{const a=t*PI/2;return [R*(1-.04*(1-t)**3)*cos(a)**.62,H*sin(a)**.88]}
      // One straw rope wound to the crown and stitched with split bramble.
      const N=w.detail(44,28,18),V=coils*w.detail(5,4,2)
      w.skin('skep.'+i,'cloth',c,N,V,(u,t)=>{
        const s=limit(t+(u-.5)/coils*limit((1-t)*coils)*limit(t*coils)),[r,y]=shape(s),k=abs(sin(PI*s*coils))**.6,a=u*TAU+i*2.1
        const d=.011*(k-.6),st=w.lod==='near'?.5+.5*cos(u*TAU*24+Math.floor(s*coils)*2.6):.5
        return [cx+(r+d*cos(s*PI/2))*sin(a),B+Math.max(0,y+d*sin(s*PI/2)),cz+(r+d*cos(s*PI/2))*cos(a),u*TAU*R/.28,s*coils*.12,.50+.42*k+.16*st*k+.05*wobble(w.seed,i+70,u,3)]
      },{seam:true,poles:false,wear:0,dirt:.08})
      turned(w,'skep.knob.'+i,'cloth',c,[[.020,-.012],[.024,.004],[.016,.022],[0,.030]],{at:[cx,B+H,cz],n:w.detail(14,9,6),crisp:false})
      // Flight hole with a landing chip.
      const hole=path(w.detail(12,8,6),t=>{const a=PI*t;return [cx+.026*cos(a),B+.012+.026*sin(a)]})
      w.skin('flight.'+i,'cloth',0x14100c,hole.length-1,1,(_,t,k)=>{const [x,y]=t?hole[k]:[mix(cx+.026,cx-.026,k/(hole.length-1)),B+.001];return [x,y,cz+R*.985+.006,x,y,1]},{wear:0,dirt:0,reverse:true})
      w.sweep('flight.edge.'+i,'cloth',c,hole.map(([x,y])=>[x,y,cz+R*.985+.004]),.006,{n:w.detail(7,5,3)})
      board(w,'landing.'+i,[[cx-.05,B+.005,cz+R+.055],[cx+.05,B+.005,cz+R+.055]],[[cx-.06,B+.005,cz+R-.012],[cx+.06,B+.005,cz+R-.012]],.010,i+74,oak,{cut:.002,rough:0})
    }
  },
  // Cut corn set up to dry: tied sheaves lean together in pairs, ears upwards.
  scarecrow(w,b,m) { dummy(w,b,m) },
  archerScarecrow(w,b,m) { dummy(w,b,m) },
  ragLine(w,b,m) {
    const S=m.span/2,top=m.height-.05,y=x=>{const u=abs(x)/S;return top-m.sag*4*u*(1-u)}
    for (const s of [-1,0,1]) stave(w,'stake.'+(s+1),[s*S,0,0],[s*S+.012*s,m.height+.05*rnd(w.seed,s+4),.01*s],[.017,.013],s+3,ash,{bow:.012})
    cord(w,'cord',path(w.detail(48,24,12),t=>{const x=mix(-S,S,t);return [x,y(x),.016]}),.0035)
    for (const s of [-1,0,1]) cord(w,'knot.'+(s+1),path(w.detail(14,9,6),t=>[s*(S+.012)+.019*cos(t*TAU),top+.006*sin(t*TAU*2),.019*sin(t*TAU)]),.0035,{closed:true})
    for (const s of [-1,0,1]) {
      const x=s*(S+.012)
      cord(w,'lash.'+s,path(w.detail(30,18,10),t=>[x+.017*cos(3*t*TAU),top-.024+t*.03,.01*s+.017*sin(3*t*TAU)]),
        .004,{n:w.detail(6,5,3),color:0x825c35})
    }
    for (let i=0;i<m.rags;i++) {
      const e=q=>rnd(w.seed,700+i*13+q),x=mix(-S,S,(i+.5+.4*(e(0)-.5))/m.rags),W=.071+.064*e(1),H=.18+.19*e(2),turn=1.1*(e(3)-.5)
      const color=[0xb9ab8c,0x8c6a4c,0x536982,0x9a4a38,0xa89a77][Math.floor(5*e(4))]
      cord(w,'knot.rag.'+i,path(w.detail(12,8,5),t=>[x+.024*cos(t*TAU),y(x)-.019,.016+.01*sin(t*TAU)]),
        .004,{closed:true,n:4,color:0x694930})
      // Short return of the rag tucked under the cinched loop.
      w.sweep('tail.'+i,'cloth',color,[[x,y(x)+.005,.014],[x-.006,y(x)-.038,.002],
        [x-.03,y(x)-H*.49,-.014]],t=>[.012+.022*t,.003],{normal:X,n:w.detail(8,6,4)})
      w.sweep('tie.'+i,'cloth',color,path(w.detail(12,8,5),t=>[x,y(x)+.009*cos(t*TAU),.016+.009*sin(t*TAU)]),
        [.017,.006],{normal:X,closed:true,n:w.detail(8,6,4)})
      // Cloth is double sided. One sheet stays visible even at a tight fold.
      sheet(w,'rag.'+i,color,w.detail(6,4,2),w.detail(8,5,3),(u,v)=>{
        const q=(u-.5)*W*(.21+.85*Math.sqrt(v)),z=.016+.02*v*sin(u*5+i)+.03*v*(e(5)-.5)
        return [x+q*cos(turn)+.065*v*v*sin(i+1),y(x)+.004-H*v*(1+.16*wobble(w.seed,i*7,u,2)*v+.085*v**5*sin(u*17+i)),z+.6*q*sin(turn)]
      },{size:[W,H],reverse:true,light:(u,v)=>.82+.14*sin(9*u+i)+.17*v})
    }
  },
  sheafStook(w,b,m) {
    const n=m.sheaves/2,N=w.detail(72,30,12),V=w.detail(12,8,5),L=Math.hypot(m.foot,m.ridge)
    for (const s of signs) for (let i=0;i<n;i++) {
      const k=i*2+(s>0?1:0),r=q=>rnd(w.seed,900+k*37+q),foot=[(i-(n-1)/2)*m.pitch+.03*(r(0)-.5),0,s*m.foot]
      const d=unit([.10*(r(1)-.5)-foot[0]*.10,m.ridge,-s*(m.foot-.035)]),x=unit(cross(d,[0,0,1])),z=cross(x,d),id='sheaf.'+i+'.'+s,c=tone(w,k+600,[0xb89c56,0xa98d4b,0xc4a964])
      const T=m.band/m.ridge,R=t=>t<T?mix(m.butt,m.tie,Math.sin(t/T*PI/2)**1.6):mix(m.tie,m.ears,limit((t-T)/(1-T))**1.2)
      const at=(a,t,q)=>{const p=add(foot,mul(d,L*t));return [p[0]+q*(cos(a)*x[0]+sin(a)*z[0]),Math.max(0,p[1]+q*(cos(a)*x[1]+sin(a)*z[1])),p[2]+q*(cos(a)*x[2]+sin(a)*z[2])]}
      // The butt stands flat on the stubble. Streaks follow the straws.
      w.skin(id,'paper',c,N,V,(u,v,h)=>{
        const a=u*TAU,q=rnd(w.seed,k*97+h%N),g=q-.5+.5*noise(u,v*.12+k*.1,12,3,61+k),t=v*.98
        return [...at(a,t,R(t)*(1+.13*g)),u,v,.62+.75*q+.30*noise(u,v,24,5,17+k)-.22*(1-limit(abs(t-T)*14))]
      },{seam:true,reverse:true,wear:0,dirt:.05})
      w.skin(id+'.top','paper',0x7d6636,N,1,(u,q)=>{const p=at(u*TAU,.98,R(.98)*q);return [p[0],p[1]+.03*(1-q),p[2],q,u,.62]},{seam:true,centre:true,wear:0,dirt:0})
      cord(w,id+'.band',path(w.detail(28,16,10),t=>at(t*TAU,T,m.tie+.008)),.011,{color:0x9c7f42,closed:true,n:w.detail(6,5,3)})
      // Ears nod outwards on short stalks above the bundle.
      for (let j=0;j<w.detail(104,42,16);j++) {
        const e=o=>rnd(w.seed,2600+k*1301+j*7+o),rim=j<12,a=rim?TAU*j/12:TAU*e(0),q=m.ears*(rim?1:Math.sqrt(.06+.9*e(1))),up=rim?.08:.02+.08*e(2),out=rim?.12:.03+.07*e(3)
        // The outer dozen is the same in every level, so the outline holds.
        const p0=at(a,.95,q*.93),p1=add(at(a,1,q+out*.3),mul(d,up)),p2=add(at(a,1,q+out),mul(d,up+.05)),p3=add(at(a,1,q+out*1.5),mul(d,up+.03-(rim?0:.03*e(4))))
        w.sweep(id+'.ear.'+j,'paper',straw[j%4],w.lod==='near'?curve([p0,p1,p2,p3],6):[p0,p1,p2,p3],t=>(t<.5?.0017:.0017+.0058*sin(PI*limit((t-.5)/.5)**.7))*w.detail(1,1.4,2.2),{n:w.detail(4,3,3),cap:false,wear:0,dirt:0})
      }
      if (w.lod==='near') for (let j=0;j<128;j++) {
        const e=o=>rnd(w.seed,9100+k*911+j*5+o),a=TAU*e(0),t=.005+.62*e(1),l=.1+.24*e(5),loose=e(4)**5
        w.sweep(id+'.straw.'+j,'paper',straw[(j+1)%4],[0,.35,.7,1].map(f=>at(a+.16*(e(2)-.5)*f,t+l*f,R(t+l*f)*(1.02+.03*e(3))+.06*loose*f)),.0021,{n:3,cap:false,wear:0,dirt:0})
      }
    }
  },
  strawSheaf(w,b,m) {
    const gold=[0xd0b87c,0xc0a468,0xdcc78e,0xb79c62],L=m.length,r=m.radius
    // butt end at 0, frayed heads at 1, laid out as [foot, head, height] in XZ
    for (const [i,[a,e,y]] of [[[-.70,-.150],[.62,-.165],r*.90],[[-.68,.160],[.64,.150],r*.90],[[.66,-.055],[-.62,.05],.408]].entries()) {
      const o=[a[0],y,a[1]],d=unit([e[0]-a[0],0,e[1]-a[1]]),s=[-d[2],0,d[0]],id='sheaf.'+i
      const R=t=>t<.42?mix(r,m.tie,sin(t/.42*PI/2)**1.8):mix(m.tie,r*1.08,limit((t-.42)/.58)**1.3)
      const at=(u,t,q=1)=>{const c=R(t)*q,n=add(mul(s,c*cos(u)),[0,c*sin(u)*.94,0]),p=add(add(o,mul(d,t*L)),n);return [p[0],Math.max(0,p[1]),p[2]]}
      const N=w.detail(28,14,9)
      w.skin(id,'hay',tone(w,i+610,gold),N,w.detail(12,7,4),(u,v,h)=>[...at(u*TAU,v*.94,1+.07*(rnd(w.seed,i*50+h%N)-.5)),u*3,v*3,.98+.26*rnd(w.seed,i*90+h%N)-.30*limit(1-abs(v*.94-.42)*16)],{seam:true,reverse:true,wear:0,dirt:.1})
      w.skin(id+'.butt','hay',0x8f7741,N,1,(u,v)=>[...at(u*TAU,0,v),v*cos(u*TAU)*.9,v*sin(u*TAU)*9,.55+.25*v],{seam:true,centre:true,reverse:true,wear:0,dirt:0})
      w.skin(id+'.heads','hay',0x8f7741,N,1,(u,v)=>[...at(u*TAU,mix(1.0,.94,v),v),v*cos(u*TAU)*.9,v*sin(u*TAU)*9,.60],{seam:true,centre:true,wear:0,dirt:0})
      for (let j=0,n=w.detail(230,115,34);j<n;j++) {
        const q=k=>rnd(w.seed,41000+i*4000+j*6+k),head=j%5>1,u=j*2.39996,t=head?mix(.47,.94,q(0)):mix(.04,.37,q(0)),l=mix(.34,.58,q(1))*w.detail(1,1,1.2),out=add(mul(s,cos(u)),[0,sin(u),0])
        wisp(w,id+'.wisp.'+j,at(u,t),out,{along:head?d:mul(d,-1),color:gold[(i+j)%4],length:l,width:l*mix(.20,.32,q(2)),angle:(q(3)-.5)*.16,lift:.010+.022*q(4),root:.012,shade:mix(.84,1.14,q(5)),key:j,sag:.03,
          bound:([x,h,z])=>{
            // A corner clips a whole strip to a line. Keep that line
            // collapsed and round only the approach to a single plane.
            const edges=(abs(x)>=.80)+(h<=0||h>=.562)+(abs(z)>=.330)
            const limit=edges>1?0:.04*l
            return [softClamp(x,-.80,.80,limit),softClamp(h,0,.562,limit),softClamp(z,-.330,.330,limit)]
          }})
      }
      // Tied with a twisted rope of the same straw, its ends tucked under.
      cord(w,id+'.band',path(w.detail(30,18,10),t=>at(t*TAU,.42+.006*sin(t*TAU),1.05)),.013,{color:0xa8894a,closed:true,n:w.detail(7,5,3)})
      cord(w,id+'.knot',[.9,1.15,1.5,1.8].map((u,k)=>add(at(u,.42+.05*(k-1)*(k>1?1:.4),1.10),[0,.006,0])),t=>mix(.015,.008,t),{color:0xb39452,n:w.detail(6,5,3)})
    }
  },
  dryingRack(w,b,m) {
    const A=m.apex,foot=[0,1,2].map(i=>PI/2+i*TAU/3),R=m.foot
    const at=(i,y,out=0)=>{const a=foot[i],r=R*(1-y/A)+out;return [r*cos(a)+.030*sin(a)*(y/A),y,r*sin(a)-.030*cos(a)*(y/A)]}
    for (let i=0;i<3;i++) stave(w,'pole.'+i,at(i,0),at(i,A+.30),[.036,.024],i+2,pine,{bow:.003,n:w.detail(11,8,6)})
    cord(w,'lashing',path(w.detail(110,64,32),t=>[.062*cos(t*TAU*6),A-.045+.085*t,.062*sin(t*TAU*6)]),.008,{n:w.detail(7,5,4)})
    // Rungs rest on pegs in the poles, one ring above the other.
    for (const [j,y] of [m.rung,1.02,1.50].entries()) for (let i=0;i<3;i++) {
      const k=(i+1)%3,p=at(i,y+i*.012,.050),q=at(k,y+i*.012,.050),d=unit(sub(q,p))
      stave(w,'rung.'+j+'.'+i,add(p,mul(d,-.10)),add(q,mul(d,.10)),[.021,.017],j*3+i+8,ash,{bow:.004})
      if (w.lod!=='far') stave(w,'peg.'+j+'.'+i,at(i,y-.030,-.045),at(i,y-.022,.100),.010,j*3+i+20,oak,{bow:0,steps:1})
    }
    const y0=m.rung-.04,Yt=m.top,E=h=>m.radius*.90*(1-limit(h)**1.7)**.8
    w.rig='hay'
    heap(w,'hay',(u,v)=>{
      const a=u*TAU,h=limit((v-.2)/.8),r=v<.2?E(0)*(v/.2)**.8:E(h),sag=(.07*sin(a*3+1)+.014*sin(a*11)+.010*sin(a*19+2))*(1-h)
      return [r*cos(a),y0+(v<.2?.10*(1-v/.2):0)+sag+(Yt-y0)*h,-r*sin(a)]
    },[w.detail(72,40,20),w.detail(50,25,15)],w.detail(1100,320,0),{name:'hay',fibre:[13,5],fringe:w.detail([260,.205],[150,.205],[50,.205]),color:meadow,tones:grass,rough:.095,wisps:w.detail(2600,1300,420),wisp:w.lod==='far'?[.46,.7]:[.26,.48],length:[.10,.32],calm:(u,v)=>limit(abs(v-.2)*40),
      bound:([x,y,z])=>{const k=Math.min(1,(E(0)+.010)/Math.max(1e-6,Math.hypot(x,z)));return [x*k,Math.max(.16,y),z*k]}})
    reshape(b,'hay','load',([x,y,z],t)=>{
      // A small load is a low dome on the bottom rungs.
      const q=y0+(y-y0)*t,h=limit((y-y0)/(Yt-y0)),e=E(h),k=mix(E(0)*(1-h**3)**.6,e,t**.7)/Math.max(.05,e)
      return [x*k,q,z*k]
    })
    w.rig='fixed'
  },
}
/** Spoked wheel at rest on its journal, with a linch pin outside. */
function wheelOn(w,id,at,R,o,s) {
  wheel(w,id,at,R,o)
  journal(w,id,at,o.hub,s)
}
function journal(w,id,at,hub,s) {
  const e=(v)=>s*v
  turned(w,id+'.journal','steel',iron,s>0?[[.022,-hub-.03],[.022,hub+.030],[0,hub+.032]]:[[0,-hub-.032],[.022,-hub-.030],[.022,hub+.03]],{at,axis:'x',n:w.detail(16,10,7)})
  pole(w,id+'.linch',add(at,[e(hub+.014),-.042,0]),add(at,[e(hub+.014),.046,0]),.006,{name:'steel',color:iron,bow:0,steps:1})
}
/** Coopered pail with two hoops and an iron bail. */
function pail(w,b,id,r,h,bail) {
  const n=w.detail(48,30,16),staves=12,light=u=>abs((u*staves)%1-.5)>.46?.6:.92+.10*rnd(w.seed,Math.floor(u*staves)+400),c=tone(w,402,oak),t=.014
  turned(w,id,'wood',c,[[0,.014],[r*.86-t,.014],[r*.86-t,0],[r*.86,0],[r,h],[r-t,h],[r*.875-t,.028],[0,.028]],{n,light,wear:.4,dirt:.15})
  for (const y of [.045,h-.055]) {const q=mix(r*.86,r,y/h);turned(w,id+'.hoop.'+y.toFixed(2),'steel',forged,[[q-.002,y],[q+.0025,y],[q+.0045,y+.024],[q,y+.024]],{n})}
  w.skin(id+'.water','water',0x51625a,w.detail(28,18,10),1,(u,v)=>{const a=u*TAU,q=(r*.965-t)*v;return [q*sin(a),h*.72,q*cos(a),q*sin(a),q*cos(a),1]},{seam:true,centre:true,reverse:true,wear:0,dirt:0})
  const ears=h-.012
  bar(w,id+'.bail',path(w.detail(22,14,8),k=>{const a=PI*k;return [(r+.004)*cos(a),ears+(bail-ears)*sin(a)**.8,0]}),.0055)
  for (const s of signs) b.box(id+'.ear.'+s,'steel',[s*(r+.001),h-.020,0],[.006,.060,.030],{rig:w.rig,color:forged,radius:.001})
}
export function emit(b,plan) {
  // Stuffed clothes and rags are not timber. Everything else stands in the yard all year.
  emitters[plan.kind]((/crow$|^ragLine$/i.test(plan.kind)?crafted:outdoor)(b),b,plan.measures)
}
