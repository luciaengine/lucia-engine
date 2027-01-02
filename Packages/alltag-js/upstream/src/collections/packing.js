import { bend, circle, paintOf, signs } from '../geometry.js'
import { sample, sub } from '../math.js'
import { tripod, emptyCell } from './packing-plans.js'
import { tau, lerp, spline, splineAt, squircle, skin, loft, sheet, lump, pit, loop, cord, hull, reachOf } from './packing-parts.js'

// Packed goods and remnants of work. Soft goods are lofted from key sections
// that every level of detail reproduces, so bases stay flat on y=0 and the
// envelope does not move between levels.

function potatoSack(b,plan) {
  // Two rows a span even far off, so the lumped belly keeps its width at every level.
  const m=plan.measures,seed=plan.seed,n=b.detail(40,24,12),k=b.detail(4,2,2)
  const [bx,bz]=m.base,[gx,gz]=m.belly,[mx,mz]=m.mouth,top=m.rimY-m.cuff
  const ph=[0,1,2,3].map(i=>sample(seed,'jute',i)*tau),back=Math.PI*1.5
  // A full sack settles. The belly hangs low over a base that has spread flat.
  const keys=[[0,bx,bz],[.02,gx*.92,gz*.92],[.11,gx,gz],[.27,gx*.97,gz*.96],
    [m.fillY-.03,(gx+mx)*.51,(gz+mz)*.51],[top-.02,mx*1.02,mz*1.02],[top,mx,mz]]
  // The load slumps to one side, tubers press lumps into the weave, the cloth
  // gathers under the collar and puckers along the sewn back seam.
  const wall=([y,rx,rz],a,pad=0)=>{
    const t=y/top,w=Math.sin(Math.PI*t),slump=1+.045*w*Math.cos(a-ph[1]),off=Math.atan2(Math.sin(a-back),Math.cos(a-back))
    const d=pad+w*(.006*Math.sin(3*a+ph[0]+7*t)+.004*Math.sin(5*a-1.7*ph[0]+11*t)+.003*Math.sin(8*a+ph[2]+17*t))+
      .02*Math.max(0,t-.8)*Math.sin(10*a+ph[3])+.004*w*Math.exp(-((off/.1)**2))
    return [(rx*slump+d)*Math.cos(a),y,(rz*slump+d)*Math.sin(a)]
  }
  // Field soil has dried into the cloth in patches, heaviest where it stood.
  const soil=(x,y,z)=>.12+.42*Math.max(0,1-y/.2)+.14*Math.sin(x*23+ph[2])*Math.sin(z*19+y*31)
  loft(b,'sack.shell','cloth',spline(keys,k),n,(ring,a)=>wall(ring,a),{capStart:true,color:0xa08a62,wear:.45,offset:false,
    dirt:soil,shade:(x,y,z)=>.9+.06*Math.sin(y*310)+.04*Math.sin((x+z)*260)})
  // The mouth is rolled down twice by hand into a collar, thin where the cloth
  // ran short and low where it was pulled. One quarter stays at full height.
  const cr=mx+m.cuff*.4,squash=(mz+m.cuff*.4)/cr,a0=Math.PI/2*Math.floor(4*sample(seed,'cuff'))
  const collar=(id,drop,grow,thick,lobes,sides,o)=>loft(b,id,'cloth',Array.from({length:n+1},(_,i)=>tau*(i%n)/n),sides,(a,v)=>{
    const t=thick*(1-.22*(.5-.5*Math.cos(lobes*(a-a0)))),r=cr+grow+t*Math.cos(v)
    return [r*Math.cos(a),top-drop-.005*(.5-.5*Math.cos(2*(a-a0)))+t*Math.sin(v),r*squash*Math.sin(a)]
  },{flip:false,...o})
  collar('sack.cuff',0,0,m.cuff,3,b.detail(12,8,4),{color:0xab956c,wear:.55,dirt:.1})
  if (!b.far) collar('sack.cuff.roll',m.cuff*.7,m.cuff*.75,m.cuff*.55,5,6,{color:0x97825c,wear:.5,dirt:.12})
  // Sewn back seam with overcast stitches on its ridge.
  const seam=spline(keys,2).slice(1).map(ring=>wall(ring,back,.0025))
  b.tube('sack.seam','cloth',seam,.0022,{color:0x6d5a3c,sides:5,wear:.6})
  if (b.near) for (const [i,p] of seam.entries()) b.rod('sack.stitch.'+i,'cloth',[p[0]-.007,p[1]-.002,p[2]-.0012],
    [p[0]+.007,p[1]+.003,p[2]-.0012],.0009,{color:0x4f4230,n:4})
  // The sewn-off base corners droop to the ground like ears, never quite alike.
  for (const s of signs) b.rod('sack.ear.'+s,'cloth',[s*(bx+.03),.03,0],[s*(gx*.93+.026+.016*sample(seed,'ear',s)),.0056,0],.02,
    {end:.005,n:8,color:0x94805a,wear:.6,dirt:.5})
  // Woven trade stripes run round the belly and follow every lump in it.
  if (!b.far) for (const [i,u] of [2.3,2.5,2.62].entries()) {
    const ring=splineAt(keys,u)
    loop(b,'sack.stripe.'+i,'cloth',a=>wall(ring,a,.001),n,i===1?.0032:.0018,{color:i===1?0x3f5a78:0x8f3d33,sides:5,wear:.55})
  }
  if (b.near) {
    // A darned patch cut from an older sack covers a worn place above the stripes.
    const i0=6+Math.floor(3*sample(seed,'patch')),us=[2.75,3,3.25],thread={color:0x4f4230,n:3,open:true}
    const on=(u,c,pad)=>wall(splineAt(keys,u),tau*(i0+c)/n,pad)
    sheet(b,'sack.patch','cloth',us.map(u=>[0,1,2,3].map(c=>on(u,c,.0016))),{flip:true,color:0x8a7650,wear:.6,dirt:.3})
    for (const [r,u] of us.entries()) for (let c=0;c<4;c++) {
      const du=(r-1)*.05,dc=c===0?-.18:c===3?.18:0
      if (du||dc) b.rod('sack.patch.stitch.'+r+'.'+c,'cloth',on(u+du,c+dc,.0014),on(u-du*.8,c-dc*.8,.0026),.0008,thread)
    }
    // Threads have worked loose from under the collar and hang down the cloth.
    for (let i=0;i<9;i++) {
      const s=q=>sample(seed,'fray',i,q),a=tau*s(0)
      b.rod('sack.fray.'+i,'cloth',wall(splineAt(keys,5.3),a,.004),wall(splineAt(keys,4.95-.35*s(1)),a+(s(2)-.5)*.06,.0022),.0006,
        {color:0xb9a67c,n:3,open:true})
    }
  }
  const bed=keys[4],sides=b.detail(32,20,12)
  b.plate('sack.fill','earth',Array.from({length:sides},(_,i)=>[(bed[1]-.018)*Math.cos(tau*i/sides),(bed[2]-.018)*Math.sin(tau*i/sides)]),.014,
    {at:[0,m.fillY-.025,0],rot:[Math.PI/2,0,0],color:0x4a3a2a,bevel:0})
  // The heap: [across, front, upper layer, size]. Big and small lie as they
  // fell, the edge ones rocked against the cloth. The first tubers crown the
  // heap and survive at every level of detail.
  const spots=[[0,.05,1,1.15],[.42,-.3,1,.82],[-.42,.32,1,1],[.78,.02,0,.6],[-.78,.06,0,.9],[.36,.72,0,.7],[-.38,-.74,0,.95],
    [.4,-.7,0,.55],[-.36,.7,0,.8],[0,-.1,0,.7]]
  const tones=[0xb99a62,0xa98a58,0xc2a56e,0x9c8050]
  for (let i=0;i<b.detail(10,8,5);i++) {
    const [fx,fz,layer,size]=spots[i],s=q=>sample(seed,'potato',i,q),id='potato.'+i
    const r0=.042*size*(.92+.16*s(0)),r=[r0,r0*(.56+.14*s(1)),r0*(.66+.16*s(2))],tilt=i?(s(5)-.5)*.8:0
    // Half the standing height of the rocked tuber seats it on the layer below.
    const rise=Math.hypot(r0*Math.sin(tilt),r[1]*Math.cos(tilt)),grime=.3+.3*s(4)
    const c=[fx*(mx-.05),m.fillY-.018+rise+(layer?.026:0)+(i?0:.012),fz*(mz-.045)]
    const eyes=lump(b,id,'clay',c,r,{n:b.detail(14,10,6),m:b.detail(8,6,4),rough:.1,bend:.22,knob:.1+.1*s(6),tilt,
      pits:b.near&&i<6?2+i%2:0,color:tones[Math.floor(s(3)*tones.length)],wear:.2,
      dirt:(x,y,z)=>grime+.2*Math.sin(x*150+i)*Math.sin(z*130+y*90)})
    // Each eye is a dimple with soil still in it.
    for (const [e,eye] of eyes.entries()) pit(b,'eye.'+i+'.'+e,'clay',eye,sub(eye.at,c),{color:0x5b4630,dirt:.6})
  }
}

function coalSack(b,plan) {
  const m=plan.measures,seed=plan.seed,n=b.detail(40,24,16),k=b.detail(3,2,1)
  const hx=m.body[0]*.5,hz=m.body[1]*.5,H=m.height,ph=[0,1,2].map(i=>sample(seed,'kraft',i)*tau)
  // [height, girth, buckle]. The load spreads the foot. One fold is left from
  // setting the sack down, a deeper one where the empty top flopped onto the coal.
  const keys=[[0,.93,0],[.035,1.01,0],[.16,1.05,0],[.22,1.03,.7],[.3,1.045,0],[.5,1.035,0],[.7,1,0],[.77,.98,1],[.85,.985,0],[1,.96,0]]
  const front=a=>Math.atan2(Math.sin(a-Math.PI/2),Math.cos(a-Math.PI/2))
  // One back corner still stands to full height. The rest of the mouth has
  // sagged, and the rip runs down the front face with its lips curled outward.
  const a0=Math.PI*(sample(seed,'corner')<.5?1.25:1.75)
  const edge=a=>H-m.tearDepth*Math.exp(-((front(a)/.3)**2))-.024*(.5-.5*Math.cos(a-a0))-.01*(.5-.5*Math.cos(6*(a-a0)))
  const wall=([t,s,fold],a,inset=0,drop=0)=>{
    const [u,v]=squircle(a,4),d=front(a),lip=Math.exp(-(((Math.abs(d)-.34)/.13)**2))*t**3
    // Paper buckles inward along a fold, and the wide faces cave where nothing fills them.
    const give=.008*Math.sin(Math.PI*t)*Math.sin(2*a+ph[0])-fold*.011*(.55+.45*Math.sin(2*a+ph[1]+3*t))-inset
    const slack=.016*Math.max(0,(t-.72)/.28)**2*v*v*(.6+.4*Math.sin(a+ph[2]))
    return [(hx*s+give)*u-.012*lip*Math.sign(d),t*(edge(a)-drop),(hz*s+give-slack)*v+.03*lip]
  }
  const dust=(x,y,z)=>.2+.45*Math.max(0,1-y/.12)+(z>0?.4*Math.exp(-((x/.1)**2)):0)+.12*Math.sin(x*37+ph[1])*Math.sin(y*29+z*17)
  const rings=spline(keys,k)
  loft(b,'bag.shell','paper',rings,n,(ring,a)=>wall(ring,a),{capStart:true,color:0x8b6b47,wear:.4,dirt:dust,offset:false})
  // The paler inner ply shows wherever the heavy wall is torn. Below the load it is never seen.
  if (!b.far) loft(b,'bag.liner','paper',rings.filter(ring=>ring[0]>=.5),n,(ring,a)=>wall(ring,a,.004,.014),
    {flip:false,color:0xa98a63,wear:.2,dirt:.5,offset:false})
  if (!b.far) {
    if (b.near) for (let i=0;i<20;i++) {
      const u=.4+i*.38
      b.rod('repair.'+i,'cloth',wall(splineAt(keys,u),1.5*Math.PI+tau/n-.024,-.002),
        wall(splineAt(keys,u+.053),1.5*Math.PI+tau/n+.024,-.002),.0011,{color:0xb09364,n:5})
    }
    // The pasted length seam laps down the back, a ply proud of the wall.
    const lap=[1,2].map(i=>Math.PI*1.5+tau*i/n)
    sheet(b,'bag.seam','paper',rings.slice(1).map(ring=>lap.map(a=>wall(ring,a,-.0012))),{flip:true,color:0x7d5f3e,wear:.45,dirt:.3})
    // What is left of the sewn crepe closure still hangs on the back edge.
    const span=Array.from({length:13},(_,i)=>Math.PI*(1.12+.76*i/12))
    const tape=[9,8.8,8.6].map((u,j)=>span.map(a=>{
      const p=wall(splineAt(keys,u),a,-.0016)
      return [p[0],p[1]-(j?0:.002),p[2]]
    }))
    sheet(b,'bag.tape','paper',tape,{color:0x6f5334,wear:.5,dirt:.3})
    const end=tape[2][0]
    b.tube('bag.thread','cloth',[end,[end[0]-.006,end[1]-.03,end[2]-.004],[end[0]-.002,end[1]-.06,end[2]-.007],
      [end[0]-.009,end[1]-.085,end[2]-.005]],.0011,{color:0xd8cfb8,sides:4})
  }
  // The load is solid from below the rip up to the fill line, so the tear never shows a void.
  const floor=H-m.tearDepth-.03
  b.plate('coal.bed','earth',Array.from({length:n},(_,i)=>{
    const [u,v]=squircle(tau*i/n,4)
    return [hx*.86*u,hz*.8*v]
  }),m.fillY-floor,{at:[0,(m.fillY+floor)*.5-.002,0],rot:[Math.PI/2,0,0],color:0x151413,bevel:0})
  const black=[0x1c1b1a,0x242321,0x151515]
  const coal=(id,c,r,rough,yaw)=>lump(b,id,'earth',c,r,{facet:true,rough,yaw,n:b.detail(8,6,5),m:b.detail(5,4,3),
    color:black[Math.floor(sample(seed,id,'tone')*3)],dirt:.1})
  const heap=[[0,.1,.036],[-.45,-.3,.018],[.5,.2,.02],[.1,-.55,.012],[-.62,.4,.006],[.72,-.45,.004],[-.15,.62,.01],
    [.3,.6,0],[-.75,-.2,0],[.78,.5,0],[-.35,-.62,0],[.45,-.1,0],[0,-.2,0],[-.1,.25,0]]
  for (let i=0;i<b.detail(14,9,5);i++) {
    const [fx,fz,up]=heap[i],s=q=>sample(seed,'coal',i,q),r=[.03+.014*s(0),.022+.01*s(1),.026+.012*s(2)]
    coal('coal.'+i,[fx*(hx-.06),m.fillY-.004+r[1]+up,fz*(hz-.045)],r,.34)
  }
  // Lumps wedged in the rip itself, and those that fell through to the ground.
  if (!b.far) for (const [i,[x,y]] of [[-.03,.03],[.035,.065],[0,.1]].entries()) coal('coal.rip.'+i,[x,H-m.tearDepth+y,hz*.92],[.034,.026,.03],.3)
  const spilled=[[.02,m.spillZ,.034],[-.07,hz+.055,.03],[.085,hz+.07,.026],[-.02,hz+.035,.016]]
  for (const [i,[x,z,s]] of spilled.entries()) coal('coal.spilled.'+i,[x,s*.8,z],[s*1.1,s*.8,s],.2,i?undefined:0)
}

function refuseSack(b,plan) {
  const m=plan.measures,seed=plan.seed,n=b.detail(48,24,12),k=b.detail(4,2,1),R=m.radius
  const ph=[0,1,2].map(i=>sample(seed,'refuse',i)*tau),tie=m.tieY,top=m.topY,pleats=9
  // [height, radius, pleat depth]. The last rows turn inward to close the tuft.
  const keys=[[0,R*.66,0],[.03,R*.95,0],[.12,R,0],[.25,R*.96,.012],[m.shoulderY,R*.74,.07],[tie-.04,R*.33,.2],
    [tie,.024,.3],[tie+.025,.05,.34],[top-.018,.085,.3],[top,.09,.25],[top-.013,.06,.2],[top-.048,.012,0]]
  const crest=y=>(-ph[0]-6*y)/pleats
  const wall=([y,r,pleat],a,pad=0)=>{
    const body=Math.sin(Math.PI*Math.min(1,y/m.shoulderY))
    const bulge=body*(.03*Math.sin(2*a+ph[1])+.02*Math.sin(3*a+ph[2]))
    const swag=.005*body*Math.sin(38*y+2*Math.sin(2*a+ph[0]))
    const rr=r*(1+bulge+pleat*Math.cos(pleats*(a-crest(y))))+swag+pad
    return [rr*Math.cos(a),y,rr*.93*Math.sin(a)]
  }
  const film=0x1f2123
  loft(b,'sack.film','enamel',spline(keys,k),n,(ring,a)=>wall(ring,a),{capStart:true,capEnd:true,color:film,wear:.12,offset:false,
    dirt:(x,y)=>.1+.3*Math.max(0,1-y/.1),shade:(x,y,z,ny)=>.82+.3*Math.max(0,ny)})
  // Raised pleats gather from the shoulder and stop just under the tie.
  if (!b.far) for (let i=0;i<pleats;i++) {
    const path=[4.2,4.7,5.2,5.5,5.72].map(u=>{
      const ring=splineAt(keys,u)
      return wall(ring,crest(ring[0])+tau*i/pleats,.0012)
    })
    b.tube('sack.pleat.'+i,'enamel',path,.0028,{color:0x30343a,sides:5,wear:.2})
  }
  // Slack film drapes in diagonal creases over whatever is inside.
  for (let i=0;i<b.detail(6,3,0);i++) {
    const a0=tau*(i+sample(seed,'swag',i))/6
    const path=[0,1,2,3,4].map(j=>wall(splineAt(keys,2.1+.28*j+.2*(i%2)),a0+.2*j-.012*j*j,.001))
    b.tube('sack.crease.'+i,'enamel',path,.003,{color:0x2a2d31,sides:5,wear:.2})
  }
  // Three turns of sisal choke the neck. The knot sits in front and its ends lie on the shoulder.
  const twine=0xb59a62,kn=b.detail(24,14,8),ks=b.detail(6,5,4)
  for (let i=0;i<3;i++) b.ring('sack.tie.'+i,'cloth',[0,tie+(i-1)*.0045,0],.034,.0028,
    {rot:[.06*(i-1),0,.05*i],scale:[1,1,.93],n:kn,sides:ks,color:twine,wear:.5,dirt:.2})
  b.ball('sack.tie.knot','cloth',[0,tie,.0345],[.008,.006,.005],{color:0xa58a55,n:8,wear:.5})
  // A granny knot pulled tight by hand: a second lobe rides on it, one end was left long and one cut short.
  const long=sample(seed,'tie')<.5?-1:1
  if (!b.far) b.ball('sack.tie.lobe','cloth',[long*.005,tie+.0045,.0362],[.0055,.0045,.004],{color:0x9a7f4c,n:6,wear:.5})
  for (const s of signs) b.tube('sack.tie.end.'+s,'cloth',[[0,tie,.036],[s*.02,tie-.012,.058],[s*.03,tie-.035,.09],
    [s*.034,tie-.05,.108]].slice(0,s===long?4:3),.0022,{color:twine,sides:ks,wear:.5,dirt:.2})
}

function flourSack(b,plan) {
  const m=plan.measures,n=b.detail(48,24,16),k=b.detail(3,2,1),hx=m.body[0]*.5,hz=m.body[1]*.5,sh=m.shoulderY
  // Block bottom, flour-swollen faces, and a top pinched flat under the roll.
  // The pasted flaps lift the block bottom by their own thickness. Without them it stands on the ground.
  const keys=[[b.far?0:.0008,hx*.97,hz*.95],[.007,hx,hz],[.08,hx*1.02,hz*1.06],[sh-.02,hx,hz*1.02],[sh,hx*.99,hz*.9],
    [sh+.016,hx*.985,hz*.42],[sh+.022,hx*.98,hz*.2]]
  const wall=([y,rx,rz],a,pad=0)=>{
    const [u,v]=squircle(a,7)
    return [(rx+pad)*u,y,(rz+pad)*v]
  }
  const print=paintOf(plan)
  loft(b,'pack.body','paper',spline(keys,k),n,(ring,a)=>wall(ring,a),{capStart:true,capEnd:true,color:0xe8dfc8,wear:.3,offset:false,
    dirt:(x,y)=>.08+.3*Math.max(0,1-y/.03)})
  // The mouth is folded flat and rolled down twice onto the shoulders.
  const cy=m.topY-.0068
  b.rod('pack.roll','paper',[-hx*.99,cy,0],[hx*.99,cy,0],.011,{scale:[.62,1,1.6],n:b.detail(16,12,8),color:0xdcd2b8,wear:.4})
  for (const s of signs) {
    // Glued ears hold the roll against each narrow side.
    b.plate('pack.ear.'+s,'paper',[[-.03,0],[.03,0],[0,-.036]],.0012,{at:[s*(hx+.0012),sh+.004,0],rot:[0,Math.PI/2,0],
      color:0xd9cfb4,bevel:.0003,wear:.4})
    if (b.far) continue
    for (const f of signs) b.rod('pack.crease.'+s+'.'+f,'paper',[s*hx*.99,sh-.002,f*hz*.9],[s*hx*.985,sh+.02,f*hz*.2],.0009,
      {color:0xb9ae93,n:4})
    if (b.near) b.tube('pack.roll.end.'+s,'paper',Array.from({length:12},(_,i)=>{
      const t=i/11,a=tau*1.6*t,shrink=1-.55*t
      return [s*(hx*.99+.0006),cy+.0062*shrink*Math.sin(a),.016*shrink*Math.cos(a)]
    }),.0005,{color:0xa2977d,sides:4})
    b.plate('pack.base.flap.'+s,'paper',[[-hx*.9,s*hz*.84],[hx*.9,s*hz*.84],[hx*.5,s*.004],[-hx*.5,s*.004]],.0008,
      {at:[0,.0004,0],rot:[Math.PI/2,0,0],color:0xd6ccb2,bevel:.0002})
  }
  // Pasted length seam down the back.
  const back=spline(keys,2).slice(1,-3)
  sheet(b,'pack.seam','paper',back.map(([y,,rz])=>[[-.004,y,-rz-.0007],[.014,y,-rz-.0007]]),{out:[0,0,-1],color:0xd3c8ab,wear:.35})
  // One printed band in the house colour and a plain oval with an ear of wheat.
  loft(b,'pack.band','paint',[1.55,1.75,1.95].map(u=>splineAt(keys,u)),n,(ring,a)=>wall(ring,a,.0006),{color:print,wear:.6,offset:false})
  if (b.far) return
  const z=hz*1.035+.0012,y=.128
  b.plate('pack.emblem','paper',circle(.024,b.detail(28,16,8)),.0008,{at:[0,y,z],scale:[1.25,1,1],color:0xf6efdc,bevel:.0002})
  b.ring('pack.emblem.rim','paint',[0,y,z+.0004],.0225,.0007,{axis:[0,0,1],scale:[1.25,1,1],color:print,n:b.detail(32,16,8),sides:4,wear:.5})
  if (!b.near) return
  b.rod('pack.wheat.stem','paint',[0,y-.016,z+.0007],[0,y+.004,z+.0007],.0006,{color:0x9a7426,n:4})
  for (let g=0;g<7;g++) {
    const side=g===6?0:g%2?1:-1
    b.ball('pack.wheat.grain.'+g,'paint',[side*.0034,y+.002+g*.0026,z+.0008],[.0021,.0034,.0008],
      {rot:[0,0,-side*.5],color:0xb88a2e,n:8})
  }
}

function splitLogs(b,plan) {
  const m=plan.measures,seed=plan.seed,count=6,arc=b.detail(8,4,2),rows=b.detail(4,2,1),tb=.0045
  // Quarter, sixth and eighth splits of different logs stand on end. Each keeps
  // to its own wedge of the bundle, so the cleft faces gape but never cross.
  const shares=[1.35,.8,1.1,.7,1.2,.85],first=Math.floor(sample(seed,'bundle')*count)
  let edge=sample(seed,'bundle','turn')*tau
  const billets=Array.from({length:count},(_,i)=>{
    const s=q=>sample(seed,'billet',i,q),share=shares[(i+first)%count],c=Math.PI*share/count
    const twist=(s(0)-.5)*.1,theta=edge+c,d=m.radius*(.02+.06*s(1)),R=m.radius*(.9+.1*s(2))-d-tb
    edge+=2*c
    // The wide splits lost a slab to a second blow. The thinnest has shed the bark of its upper end.
    const wide=share>1
    return {i,psi:theta+twist,h:c-Math.abs(twist)-.03,R,R0:R*(wide?.8+.1*s(3):1),strip:wide?.24+.12*s(8):0,
      peel:share<.75?.28+.2*s(9):0,A:[d*Math.cos(theta),d*Math.sin(theta)],L:m.length*(.87+.13*s(4)),
      tip:[(s(5)-.5)*.12,(s(6)-.5)*.12],tone:s(7)}
  })
  const ray=([x,z],a,r)=>[x+r*Math.cos(a),z+r*Math.sin(a)],outline=[]
  for (const {i,psi,h,R,R0,strip,peel,A,L,tip,tone} of billets) {
    const id='billet.'+i,[ax,az]=A,a1=psi-h+strip*2*h,a2=psi+h
    // Saw cuts are never square. The base stands flat, the top end slopes.
    const topAt=(x,z)=>L+tip[0]*(x-ax)+tip[1]*(z-az)
    const stand=([x,z],t=1,lift=0)=>[x,t*topAt(x,z)+lift,z]
    const wood=(f,t)=>stand(ray(A,lerp(a1,a2,f),R),t)
    // Bark stands its own thickness proud of the wood and breaks off square at
    // each split edge. Furrows roughen it between.
    const fs=b.far?[0,.5,1]:[0,.03,...Array.from({length:arc-1},(_,j)=>(j+1)/arc),.97,1]
    const rind=(f,t)=>stand(ray(A,lerp(a1,a2,f),R+(f>0&&f<1?tb*(1+.3*Math.sin(40*f+11*t+i)):0)),t)
    const cover=1-peel,bark=Array.from({length:rows+1},(_,r)=>fs.map(f=>rind(f,cover*r/rows)))
    if (peel) bark.push(fs.map(f=>wood(f,cover+.012)))
    sheet(b,id+'.bark','wood',bark,{flip:true,color:tone<.3?0x66513a:tone<.7?0x5a4532:0x4f4034,wear:.3,dirt:.3,
      shade:(x,y,z)=>.85+.25*Math.sin(x*911+z*733+y*173)})
    // Weathered sapwood shows where the bark has gone.
    if (peel) sheet(b,id+'.sapwood','wood',[cover+.012,1].map(t=>fs.map(f=>wood(f,t))),{flip:true,color:0xb39466,wear:.4,dirt:.25})
    // Outline of the wood itself: the corner left by the second blow, then the round under the bark.
    const corner=ray(A,psi-h,R0),rim=[...(strip?[corner]:[]),...Array.from({length:arc+1},(_,j)=>ray(A,lerp(a1,a2,j/arc),R))]
    const foot=[ax,0,az],head=stand(A),cleft=tone<.34?0xcfa870:tone<.67?0xc49a61:0xb7a07c
    const grime=(x,y)=>.1+.4*Math.max(0,1-y/.05)
    for (const [side,p] of [[-1,rim[0]],[1,rim.at(-1)]]) {
      const a=psi+side*(h+Math.PI/2)
      sheet(b,id+'.cleft.'+side,'wood',[[foot,stand(p,0)],[head,stand(p)]],{out:[Math.cos(a),0,Math.sin(a)],color:cleft,wear:.35,dirt:grime})
    }
    if (strip) {
      const a=(psi-h+a1)*.5
      sheet(b,id+'.flat','wood',[[stand(rim[0],0),stand(rim[1],0)],[stand(rim[0]),stand(rim[1])]],
        {out:[Math.cos(a),0,Math.sin(a)],color:0xc7a06a,wear:.4,dirt:grime})
    }
    sheet(b,id+'.end.top','wood',[rim.map(()=>head),rim.map(p=>stand(p))],{out:[0,1,0],color:0xd9b680,wear:.3,dirt:.12})
    sheet(b,id+'.end.base','wood',[rim.map(()=>foot),rim.map(p=>stand(p,0))],{out:[0,-1,0],color:0xb8945f,wear:.3,dirt:.6})
    // The saw went through wood and bark alike, so the bark shows as a dark edge on the end.
    if (!peel&&!b.far) sheet(b,id+'.end.rind','wood',[fs.map(f=>wood(f,1)),bark.at(-1)],{color:0x4d3b2a,wear:.3,dirt:.15})
    // Growth rings curve round the pith at the split corner and stop at the second cut.
    const chord=strip&&[rim[1][0]-corner[0],rim[1][1]-corner[1]]
    const side=chord&&Math.sign(chord[0]*(az-corner[1])-chord[1]*(ax-corner[0]))
    const clear=([x,z])=>!chord||side*(chord[0]*(z-corner[1])-chord[1]*(x-corner[0]))>.003*Math.hypot(...chord)
    const rings=b.detail(5,2,0)
    for (let g=1;g<=rings;g++) {
      const rho=R*.94*g/(rings+.6)
      let path=Array.from({length:9},(_,j)=>ray(A,psi+h*.9*(j/4-1),rho)).filter(clear)
      if (path.length<3) path=[.3,.6,.9].map(f=>ray(A,psi+h*f,rho))
      b.tube(id+'.ring.'+g,'wood',path.map(p=>stand(p,1,.0006)),.0007,{color:g%2?0x9c7a4b:0xa98756,sides:3,steps:b.detail(8,5,5)})
    }
    if (b.near) {
      b.rod(id+'.check','wood',stand(ray(A,psi+h*.3,.008),1,.0005),stand(ray(A,psi+h*.3,R*.5),1,.0005),.0006,{color:0x4a3826,n:4})
      // A torn fibre stands off each cleft face where the split ran out.
      for (const f of signs) {
        const s=q=>sample(seed,id,'sliver',f,q),a=psi+f*h,na=a+f*Math.PI/2,p=ray(A,a,(f<0?R0:R)*(.7+.2*s(0))),y=L*(.2+.4*s(1))
        b.rod(id+'.sliver.'+f,'wood',[p[0]-.001*Math.cos(na),y,p[1]-.001*Math.sin(na)],
          [p[0]+.004*Math.cos(na),y+.035+.03*s(2),p[1]+.004*Math.sin(na)],.002,{end:.0003,n:3,color:cleft,wear:.3})
      }
    }
    outline.push(...(strip?[corner]:[]),...Array.from({length:7},(_,j)=>ray(A,lerp(a1,a2,j/6),R+tb*1.3)))
  }
  // Two annealed wire hoops draw tight over whatever stands furthest out, each closed with a twist.
  const wire=.0016,gap=b.detail(.004,.012,.03)
  const band=hull(outline).reduce((kept,p)=>kept.length&&Math.hypot(p[0]-kept.at(-1)[0],p[1]-kept.at(-1)[1])<gap?kept:[...kept,p],[])
    .map(([x,z])=>{
      const r=Math.hypot(x,z),f=(r+wire+.001)/r
      return [x*f,z*f]
    })
  const [px,pz]=band.reduce((low,p)=>p[0]+p[1]<low[0]+low[1]?p:low),pr=Math.hypot(px,pz)
  const tail=[px+(px*.008-pz*.016)/pr,pz+(pz*.008+px*.016)/pr]
  for (const [g,y] of m.ringY.entries()) {
    cord(b,'hoop.'+g,'steel',band.map(([x,z])=>[x,y,z]),wire,{closed:true,color:0x6c6a62,wear:.5,dirt:.3})
    b.rod('hoop.'+g+'.twist','steel',[px,y,pz],[tail[0],y-.004,tail[1]],.0024,{end:.0016,color:0x6c6a62,n:6})
    if (!b.far) b.ball('hoop.'+g+'.twist.end','steel',[tail[0],y-.0042,tail[1]],.0022,{color:0x55534d,n:6})
  }
  // A twine carrying loop is knotted to the upper hoop where it crosses front and back.
  const hy=m.ringY[1],over=m.length+.012,t=.003,zf=reachOf(band,[0,1])+wire+t,zr=reachOf(band,[0,-1])+wire+t
  b.tube('handle','cloth',[[0,hy,zf],[0,over,zf+.003],[0,over+.023,zf*.7],[0,m.handleY-t,0],
    [0,over+.023,-zr*.7],[0,over,-zr-.003],[0,hy,-zr]],t,
    {color:0xb59a62,steps:b.detail(40,20,10),sides:b.detail(6,5,4),wear:.6,dirt:.2})
  for (const [s,z] of [[1,zf],[-1,-zr]]) b.ball('handle.knot.'+s,'cloth',[0,hy,z+s*.001],[.006,.007,.005],{color:0xa58a55,n:8})
}

function boxStrap(b,plan) {
  const m=plan.measures,turns=b.detail(14,8,0),seg=b.detail(32,20,16),y0=.0008,t=.0007,w=m.width
  const blue=0x2b323c,rise=s=>m.rise*(1-s)**2,mid=(m.inner+m.outer)*.5,span=m.outer-m.inner
  // Blued band on edge: a rectangular section swept along [angle, radius, base].
  const corners=b.near?[[-1,0],[1,0],[1,0],[1,1],[1,1],[-1,1],[-1,1],[-1,0]]:[[-1,0],[1,0],[1,1],[-1,1]]
  const band=(id,path,o)=>loft(b,id,'steel',path,corners.length,([a,r,y],_,i)=>{
    const rr=r+corners[i][0]*t*.5
    return [rr*Math.cos(a),y+corners[i][1]*w,rr*Math.sin(a)]
  },{flip:false,color:blue,wear:.55,dirt:.25,offset:false,...o})
  if (turns) {
    // The loosened eye has telescoped upward, as a coil does once it is handled.
    band('strap.coil',Array.from({length:turns*seg+1},(_,q)=>{
      const u=q/seg,s=Math.min(1,u/(turns-1))
      return [tau*u,lerp(m.inner,m.outer,s),y0+rise(s)]
    }),{capStart:true})
  } else {
    const top=[1,.66,.33,0].map(s=>[lerp(m.inner,m.outer,s),y0+w+rise(s)])
    b.lathe('strap.coil','steel',[[m.inner,y0],[m.outer,y0],...top,[m.inner,y0]],{n:seg,color:blue,wear:.55,dirt:.25})
  }
  // The cut end has sprung off the last wrap and lies in a widening arc.
  const tn=b.detail(12,8,5)
  band('strap.tail',Array.from({length:tn+1},(_,q)=>{
    const f=q/tn
    return [m.sweep*f,m.outer+.001+m.tail*f*f,y0]
  }),{capEnd:true})
  // Two short offcuts bind the coil through its eye, each closed by a crimp seal.
  const slope=Math.hypot(span+.008,m.rise),tilt=Math.atan2(m.rise,span+.008),over=y0+w+m.rise*.5
  for (const s of signs) {
    const id='tie.'+s,tie={color:0x4a4f55,radius:.0003,wear:.5,dirt:.2}
    b.box(id+'.under','steel',[0,y0*.5,s*mid],[.014,y0,span+.012],tie)
    b.box(id+'.outer','steel',[0,(y0+w)*.5+.0006,s*(m.outer+.0038)],[.014,y0+w+.0012,.0008],tie)
    b.box(id+'.inner','steel',[0,(y0+w+m.rise)*.5+.0006,s*(m.inner-.0038)],[.014,y0+w+m.rise+.0012,.0008],tie)
    b.box(id+'.over','steel',[0,over+.0012,s*mid],[.014,.0008,slope],{...tie,rot:[s*tilt,0,0]})
    b.box(id+'.seal','zinc',[0,over+.0026,s*mid],[.019,.003,.026],{rot:[s*tilt,0,0],color:0x8d9088,radius:.0008,wear:.5})
    if (b.near) for (const f of signs) b.box(id+'.crimp.'+f,'steel',[f*.0095,over+.0026,s*mid],[.002,.0034,.008],
      {rot:[s*tilt,0,0],color:0x3a3d40,radius:0})
  }
}

function strawBale(b,plan) {
  const m=plan.measures,seed=plan.seed,hx=m.length*.5,hz=m.width*.5,H=m.height,flakes=m.flakes,zs=m.strings
  const k=b.detail(4,2,2),pitch=m.length/flakes,r=.003,gw=.013,round=.022,turns=b.detail(3,2,1)
  // Strings bite deeper into the four end edges than along the faces.
  const run=.03,crush=b.far?0:.012,under=2*r+.0006
  // The press packs one flake per stroke. Each swells between its seams.
  const swell=x=>Math.abs(Math.sin(Math.PI*(x+hx)/pitch))
  const topOf=x=>H*(.975+.025*swell(x)),halfOf=x=>hz-.01+.01*swell(x)
  const bitten=x=>crush*Math.min(1,Math.max(0,(Math.abs(x)-hx+run)/run))
  // Section from the bottom front edge up the cut side, across the top and
  // down the folded side. Each string lies in a groove it has pressed itself:
  // level along the top, and lifting the straw off the ground underneath.
  const section=x=>{
    const T=topOf(x),W=halfOf(x),e=bitten(x)
    const edge=(cz,cy,from)=>Array.from({length:turns+1},(_,i)=>{
      const a=from+Math.PI/2*i/turns
      return [cz+round*Math.cos(a),cy+round*Math.sin(a)]
    })
    const side=s=>b.far?[]:b.near?[.25,.5,.75].map(f=>[s*W,lerp(round,T-round,s>0?f:1-f)]):[[s*W,T*.5]]
    const groove=(z,way,lip,floor)=>[[z+way*gw,lip],[z,floor],[z-way*gw,lip]]
    return [...edge(W-round,round,-Math.PI/2),...side(1),...edge(W-round,T-round,0),
      ...groove(zs,1,T,H-m.bite-e),[0,T],...groove(-zs,1,T,H-m.bite-e),
      ...edge(round-W,T-round,Math.PI/2),...side(-1),...edge(round-W,round,Math.PI),
      ...groove(-zs,-1,0,under+e),...groove(zs,-1,0,under+e)].map(([z,y])=>[x,y,z])
  }
  const xs=Array.from({length:flakes*k+1},(_,j)=>-hx+m.length*j/(flakes*k))
  if (crush) xs.push(run-hx,hx-run)
  skin(b,'bale.body','wood',xs.sort((p,q)=>p-q).map(section),{capStart:true,capEnd:true,hard:true,color:0xcdb268,wear:.3,offset:false,
    dirt:(x,y)=>.06+.5*Math.max(0,1-y/.05),shade:(x,y,z)=>.8+.14*Math.sqrt(swell(x))+.09*Math.sin(x*1731+y*977+z*1313)})
  // Two sisal strings run the long way round, taut in their grooves and on the ground between the end edges.
  const yt=H-m.bite+r,ex=hx+r,twine=0x7d6238,sides=b.detail(6,5,4)
  const loopOf=crush?[[0,yt],[hx-run,yt],[ex,yt-crush],[ex,r+crush],[hx-run,r],[run-hx,r],[-ex,r+crush],[-ex,yt-crush],[run-hx,yt],[0,yt]]:
    [[0,yt],[ex,yt],[ex,r],[-ex,r],[-ex,yt],[0,yt]]
  for (const s of signs) {
    const z=s*zs,id='string.'+s,q=i=>sample(seed,'knot',s,i)
    cord(b,id,'cloth',bend(loopOf.map(([x,y])=>[x,y,z]),.005,turns).slice(0,-1),r,{closed:true,sides,color:twine,wear:.5,dirt:.2})
    // The knotter left a hard knot on top with two tails of whatever length it cut.
    const knot=[-.14+(q(0)-.5)*.05,yt+.003,z]
    b.ball(id+'.knot','cloth',knot,[.008,.005,.006],{color:0x6e5530,n:b.detail(8,8,6)})
    if (!b.far) for (const f of signs) cord(b,id+'.tail.'+f,'cloth',[knot,[knot[0]+f*.014,yt+.008,z+f*.004*q(f+2)],
      [knot[0]+f*(.026+.022*q(f+4)),H+.001+.004*q(f+6),z+f*(.006+.01*q(f+8))]],.0015,{sides:4,color:twine,wear:.5})
  }
  // Loose straw. Sheared stubs bristle on the cut side, bent stalks lie flat on
  // the folded side and across the top, and the end flakes show theirs.
  const tones=[0xe6d28f,0xd8bf74,0xb9994f]
  for (let i=0;i<b.detail(120,36,0);i++) {
    const s=q=>sample(seed,'straw',i,q),x=(s(0)-.5)*m.length*.94,T=topOf(x),W=halfOf(x),face=i%8
    const stalk={color:tones[Math.floor(s(5)*3)],n:3,open:true,wear:.2}
    let from,to
    if (face<3) {
      const y=.03+s(1)*(T-.06)
      from=[x,y,W-.003]
      to=[x+(s(2)-.5)*.012,y+(s(3)-.5)*.014,W+.003+.005*s(4)]
    } else if (face<5) {
      // Lanes between the grooves and the rounded edges.
      const len=.03+.03*s(2),dx=(s(6)-.5)*.012,lane=s(1)<.5?0:s(1)<.75?1:-1
      const z=lane?lane*lerp(zs+gw+.003+len*.5,hz-.01-round-len*.5,s(3)):(s(3)-.5)*2*(zs-gw-.004-len*.5)
      const y=Math.max(topOf(x-dx),topOf(x+dx))+.001
      from=[x-dx,y,z-len*.5]
      to=[x+dx,y+.003*s(4),z+len*.5]
    } else if (face<7) {
      const y=.04+s(1)*(T-.11)
      from=[x,y,-W-.0005]
      to=[x+(s(3)-.5)*.012,y+.03+.03*s(2),-W-.001-.003*s(4)]
    } else {
      const e=i%16<8?1:-1,y=.05+s(1)*(H*.975-.12),z=(s(2)-.5)*2*(hz-.09),a=Math.PI*s(3),len=.03+.03*s(4)
      from=[e*(hx+.0008),y,z]
      to=[e*(hx+.0015+.002*s(6)),y+len*Math.sin(a),z+len*Math.cos(a)]
    }
    b.rod('straw.'+i,'wood',from,to,.0012,stalk)
  }
}

function seedPacket(b,plan) {
  const m=plan.measures,seed=plan.seed,hx=m.packet[0]*.5,hz=m.packet[1]*.5,cz=m.offsetZ,z0=cz-hz
  const n=b.detail(24,16,8),rows=b.detail(12,8,4)
  // Flat glued ends, with the seeds bulging the middle of the sleeve.
  const th=t=>.0006+(m.bulge-.0006)*Math.max(0,1-t*t)**.7
  const topAt=(x,z)=>th((z-cz)/hz)*Math.max(0,1-(x/hx)**2)**.35
  loft(b,'packet.sleeve','paper',Array.from({length:rows+1},(_,j)=>-1+2*j/rows),n,(t,a)=>{
    const s=Math.sin(a)
    return [hx*Math.cos(a),s>1e-9?th(t)*s**.7:0,cz+t*hz]
  },{flip:false,capStart:true,capEnd:true,color:0xe9dfc6,wear:.35,dirt:.2,offset:false})
  // Print follows the bulge: a colour field and a carrot, no lettering.
  const patch=(id,points,lift,o)=>sheet(b,id,'paint',points.map(row=>row.map(([x,z])=>[x,topAt(x,cz+z)+lift,cz+z])),{out:[0,1,0],...o})
  const q=b.detail(6,4,2)
  patch('packet.print',Array.from({length:q+1},(_,j)=>Array.from({length:q+1},(_,i)=>[lerp(-hx*.8,hx*.8,i/q),lerp(-hz*.62,hz*.72,j/q)])),
    .0003,{color:paintOf(plan),wear:.5,dirt:.15})
  if (!b.far) {
    patch('packet.motif.root',[[[-.001,.028],[.001,.028]],[[-.005,.012],[.005,.012]],[[-.0075,-.004],[.0075,-.004]],[[-.006,-.01],[.006,-.01]]],
      .0006,{color:0xd9762b,wear:.4})
    const on=(x,z)=>[x,topAt(x,cz+z)+.0009,cz+z]
    for (const [i,dx] of [-.012,-.004,.005,.013].entries()) b.rod('packet.motif.leaf.'+i,'paint',on(dx*.2,-.01),on(dx,-.03-.004*(i%2)),.0008,
      {color:0x4f7a3a,n:4})
  }
  // The top was torn across and its strip stands up where a thumb bent it.
  const cols=b.detail(8,4,2),curl=[[.006,.0014],[-.003,.006],[-.009,.0125],[-.012,m.flap]]
  sheet(b,'packet.flap','paper',curl.map(([dz,y],j)=>Array.from({length:cols+1},(_,i)=>{
    const x=lerp(-hx,hx,i/cols),f=(x/hx)**2
    return [x,y*(1-.25*f)-(j===3&&i%2?.0015:0),z0+dz+.002*f*j]
  })),{out:[0,1,.6],color:0xe2d7bb,wear:.4,dirt:.2})
  // Runner beans shaken out beside the open end.
  const beans=[[-.004,-.052],[.03,-.02],[-.031,-.022],[.012,-.03],[-.016,-.038],[.024,-.044],[.001,-.022]]
  for (let i=0;i<b.detail(7,5,3);i++) lump(b,'seed.'+i,'clay',[beans[i][0],.004,z0+beans[i][1]],[.0068,.004,.0046],
    {rough:.05,bend:.3,n:b.detail(10,8,6),m:b.detail(6,4,4),color:sample(seed,'bean',i)<.45?0x7a3b33:0xe6dcc3,wear:.1,dirt:.15})
}

function sackScale(b,plan) {
  const m=plan.measures,ay=m.apex[1],headY=ay-.02,iron=0x4d4f4a,link=0x5d5e57,rope=0xb59a62
  // Forged head plate. The eye bolt through its centre carries the balance.
  b.lathe('head.plate','steel',[[0,-.006],[.05,-.006],[.053,0],[.05,.006],[0,.006]],
    {at:[0,ay,0],n:b.detail(32,20,12),color:iron,wear:.5,dirt:.2})
  b.rod('head.bolt','steel',[0,ay-.034,0],[0,ay+.012,0],.005,{color:0x66675f,n:8})
  b.ball('head.nut','steel',[0,ay+.012,0],[.009,.006,.009],{color:0x5a5b54,n:6})
  const loopN=b.detail(20,12,8),loopSides=b.detail(8,5,4)
  b.ring('head.eye','steel',[0,ay-.044,0],.011,.0035,{axis:[0,0,1],color:0x66675f,n:loopN,sides:loopSides,wear:.5})
  const ringY=m.bodyTop+.03
  for (let i=0;i<3;i++) {
    const flat=i%2===1
    b.ring('chain.link.'+i,'steel',[0,lerp(ay-.062,ringY+.024,i/2),0],.009,.0028,
      {axis:flat?[0,0,1]:[1,0,0],scale:flat?[1,1,1.5]:[1.5,1,1],color:link,n:b.detail(16,10,6),sides:b.detail(6,5,4),wear:.5})
  }
  // Three ash poles pinned into the head straps and shod with iron.
  const along=([dx,dz],f)=>{
    const r=lerp(m.footRadius,m.headRadius,f)
    return [dx*r,lerp(.012,headY,f),dz*r]
  }
  tripod.forEach((d,i)=>{
    const [dx,dz]=d,foot=along(d,0),top=along(d,1),id='leg.'+i,hr=m.headRadius
    const axis=[top[0]-foot[0],top[1]-foot[1],top[2]-foot[2]]
    b.rod(id+'.pole','wood',foot,top,.021,{end:.018,n:b.detail(16,12,8),color:0x9a7446,wear:.45,
      dirt:(x,y)=>.1+.5*Math.max(0,1-y/.25)})
    b.ball(id+'.shoe','steel',[foot[0],.012,foot[2]],[.03,.012,.03],{color:iron,n:b.detail(16,12,8),wear:.6,dirt:.5})
    b.rod(id+'.strap','steel',[dx*.044,ay-.004,dz*.044],[dx*(hr+.004),headY-.05,dz*(hr+.004)],.0045,{color:iron,n:6})
    b.rod(id+'.pin','steel',[dx*hr-dz*.026,headY-.03,dz*hr+dx*.026],[dx*hr+dz*.026,headY-.03,dz*hr-dx*.026],.004,{color:0x77786f,n:6})
    if (!b.far) {
      b.ring(id+'.ferrule','steel',along(d,.04),.0212,.003,{axis,color:iron,n:16,sides:5,wear:.6})
      b.ring(id+'.collar','steel',along(d,.975),.0186,.003,{axis,color:iron,n:16,sides:5,wear:.5})
      b.ring('spreader.hitch.'+i,'cloth',along(d,.14),.0222,.0032,{axis,color:0xa58a55,n:16,sides:5,wear:.5})
    }
    // A cord from pole to pole stops the feet spreading under a full sack.
    const p=along(d,.14),q=along(tripod[(i+1)%3],.14),sag=f=>[lerp(p[0],q[0],f),p[1]-.02,lerp(p[2],q[2],f)]
    b.tube('spreader.'+i,'cloth',[p,sag(1/3),sag(2/3),q],.003,{color:rope,sides:b.detail(6,5,4),wear:.5,dirt:.3})
  })
  // Tubular spring balance: japanned case, brass face with a real pointer slot.
  const top=m.bodyTop,bot=m.bodyBottom,mid=(top+bot)*.5,tall=top-bot,py=m.pointerY-mid
  b.ring('balance.ring','steel',[0,ringY,0],.013,.004,{axis:[0,0,1],color:link,n:loopN,sides:loopSides,wear:.5})
  b.rod('balance.neck','steel',[0,top-.002,0],[0,ringY-.012,0],.006,{color:link,n:8})
  b.box('balance.case','paint',[0,mid,0],[.056,tall,.03],{color:0x2a2c2b,radius:.008,wear:.6,dirt:.2})
  const fw=.022,fh=tall*.5-.015
  b.plate('balance.face','brass',[[-fw,-fh],[fw,-fh],[fw,fh],[-fw,fh]],.002,{at:[0,mid,.0155],color:0xc59a4e,bevel:.0004,wear:.45,dirt:.15,
    holes:[[[-.003,py-m.travel-.012],[.003,py-m.travel-.012],[.003,py+.012],[-.003,py+.012]]]})
  const every=b.detail(1,2,5)
  for (let i=0;i<=10;i+=every) {
    const len=i%5?.007:.013
    b.box('balance.tick.'+i,'steel',[.006+len*.5,m.pointerY-i*m.travel/10,.0167],[len,.0009,.0005],{color:0x2c2a25,radius:0})
  }
  if (b.near) for (const s of signs) for (const f of signs) b.ball('balance.rivet.'+s+'.'+f,'brass',
    [s*(fw-.004),mid+f*(fh-.005),.0166],[.0022,.0022,.001],{color:0x9c7a3e,n:6})
  b.rod('balance.bush','brass',[0,bot+.002,0],[0,bot-.012,0],.009,{end:.007,color:0xa8843f,n:12,wear:.5})
  // Draw rod, pointer and sack hook travel together against the spring.
  b.rig='draw'
  const y0=m.hook[1]-.0045+.082
  b.rod('draw.rod','steel',[0,bot+.09,0],[0,y0+.004,0],.004,{color:0x8a8b83,n:8,wear:.5})
  b.rod('draw.pointer.stud','steel',[0,m.pointerY,.006],[0,m.pointerY,.0172],.002,{color:0x55564f,n:6})
  b.box('draw.pointer','paint',[0,m.pointerY,.0178],[.022,.004,.0018],{color:0x9a3d2e,radius:.0006,wear:.4})
  b.ball('draw.swivel','steel',[0,y0+.004,0],.009,{color:0x6b6c65,n:b.detail(12,8,6)})
  b.tube('draw.hook','steel',[[0,y0,0],[0,y0-.03,-.004],[0,y0-.055,-.022],[0,y0-.082,0],[0,y0-.062,.024],[0,y0-.035,.026]],.0045,
    {color:0x5a5b54,steps:b.detail(28,14,8),sides:b.detail(8,6,4),wear:.6})
  b.ball('draw.hook.tip','steel',[0,y0-.035,.026],.0048,{color:0x5a5b54,n:8})
  b.rig='fixed'
}

function burlapRoll(b,plan) {
  const m=plan.measures,seed=plan.seed,hw=m.width*.5,R=m.radius,rc=m.core,az=m.axisZ,cy=R-.004,end=az+m.tail
  const n=b.detail(40,24,12),k=b.detail(8,4,2),ph=sample(seed,'burlap')*tau,jute=0x9a8156,stripe=0x7a3f33
  // A soft roll is slightly out of round and lies flat where it bears.
  const round=([x,r,soft],a,pad=0)=>{
    const rr=r*(1+soft*.012*Math.sin(3*a+ph+x*5))+pad
    return [x,Math.max(0,cy+rr*Math.sin(a)),az+rr*Math.cos(a)]
  }
  const weave=(x,y,z)=>.9+.07*Math.sin(x*400)+.04*Math.sin(y*330+z*290)
  const rings=[[-hw,rc+.002,0],[-hw,R*.985,1],...Array.from({length:k+1},(_,j)=>[lerp(-hw+.004,hw-.004,j/k),R,1]),
    [hw,R*.985,1],[hw,rc+.002,0]]
  loft(b,'roll.cloth','cloth',rings,n,(ring,a)=>round(ring,a),{color:jute,wear:.4,offset:false,shade:weave,
    dirt:(x,y)=>.1+.35*Math.max(0,1-y/.05)})
  // Open card core, proud of the cloth at both ends for carrying.
  b.lathe('roll.core','paper',[[rc-.004,-hw-.02],[rc,-hw-.02],[rc,hw+.02],[rc-.004,hw+.02],[rc-.004,-hw-.02]],
    {at:[0,cy,az],axis:[1,0,0],n:b.detail(24,16,8),color:0x8d7350,wear:.4,dirt:.2})
  const wraps=b.detail(7,4,0)
  for (const s of signs) {
    const xs=s*(hw-.035)
    if (wraps) b.tube('roll.layers.'+s,'cloth',Array.from({length:wraps*12+1},(_,i)=>{
      const a=tau*i/12,r=lerp(rc+.006,R-.008,i/(wraps*12))
      return [s*(hw+.0008),cy+r*Math.sin(a),az+r*Math.cos(a)]
    }),.0009,{color:0x6f5b3b,sides:4,steps:wraps*b.detail(24,12,12)})
    // Red selvedge threads mark both edges of the web.
    loft(b,'roll.selvedge.'+s,'cloth',[[xs-.006,R,1],[xs+.006,R,1]],n,(ring,a)=>round(ring,a,.0007),{color:stripe,wear:.5,offset:false})
  }
  // The free end is drawn out across the ground and rucked where it was pushed.
  const cols=b.detail(14,8,4),lengths=b.detail(18,9,5)
  const wave=(x,z)=>{
    const f=Math.min(1,Math.max(0,(z-az)/.1)),fold=Math.exp(-(((z-az-m.tail*.55-.03*Math.sin(4*x+ph))/.022)**2))
    return .003+f*(.003*(1+Math.sin(x*9+ph)*Math.sin(z*17+1))+.012*fold)
  }
  skin(b,'tail.cloth','cloth',Array.from({length:lengths+1},(_,j)=>{
    const z=lerp(az,end,j/lengths)
    return [[-hw,0,z],[hw,0,z],...Array.from({length:cols+1},(_,i)=>[lerp(hw,-hw,i/cols),wave(lerp(hw,-hw,i/cols),z),z])]
  }),{flip:false,capStart:true,capEnd:true,color:jute,wear:.4,offset:false,shade:weave,dirt:.3})
  if (b.far) return
  for (const s of signs) {
    const xs=s*(hw-.035)
    b.tube('tail.selvedge.'+s,'cloth',Array.from({length:9},(_,j)=>{
      const z=lerp(az+.1,end-.004,j/8)
      return [xs,wave(xs,z)+.0006,z]
    }),.0012,{color:stripe,sides:4})
  }
  // Weft threads fray out of the cut edge.
  for (let i=0;i<b.detail(28,12,0);i++) {
    const x=(sample(seed,'fringe',i)-.5)*m.width*.98
    b.rod('tail.fringe.'+i,'cloth',[x,.002,end-.001],[x+(sample(seed,'lean',i)-.5)*.004,.0016,end+.004+.004*sample(seed,'fray',i)],.0006,
      {color:0xb09868,n:4})
  }
}

function paperBag(b,plan) {
  const m=plan.measures,seed=plan.seed,hx=m.body[0]*.5,hz=m.body[1]*.5,H=m.height,q=b.detail(6,3,2),k=b.detail(4,2,1)
  const ph=sample(seed,'bag')*tau,kraft=0xb08d5c
  // [height, gusset tuck, face swell]. The dip marks where the flat bag was folded.
  const keys=[[0,0,0],[.004,0,0],[.1,.32,1],[.108,.36,.35],[.2,.72,1],[H,1,.4]]
  // A bag carried home by its mouth: the paper above the rolls is handled soft,
  // leans a little, and the two faces have sagged between the gussets.
  const lean=(sample(seed,'bag','lean')-.5)*.014
  const section=([y,g,swell],pinked)=>{
    const tuck=m.gusset*g,pts=[],soft=(y/H)**2
    const corners=[[hx-tuck,0],[hx,hz],[-hx,hz],[-hx+tuck,0],[-hx,-hz],[hx,-hz]]
    corners.forEach((c,ci)=>{
      const d=corners[(ci+1)%6],face=ci===1||ci===4,steps=face?q*2:q
      for (let j=0;j<steps;j++) {
        const f=j/steps,crumple=(.002+.003*soft)*Math.sin(Math.PI*f)*Math.sin(y*70+ci*2.1+ph+f*5)*Math.min(1,y/.02)
        const out=face?(.007*swell*Math.sin(Math.PI*f)+crumple)*(ci===1?1:-1):0
        const droop=pinked&&face?(ci===1?.007:.003)*Math.sin(Math.PI*f)**2:0
        const p=[lerp(c[0],d[0],f)+(face?0:crumple),y+(pinked&&j%2?.003:0)-droop,lerp(c[1],d[1],f)+out+lean*soft]
        // A doubled point keeps every fold a crisp crease close up.
        if (b.near&&!j) pts.push(p.slice())
        pts.push(p)
      }
    })
    return pts
  }
  const rings=spline(keys,k)
  skin(b,'bag.paper','paper',rings.map((ring,j)=>section(ring,j===rings.length-1)),{capStart:true,hard:true,color:kraft,wear:.4,offset:false,
    dirt:(x,y)=>.1+.3*Math.max(0,1-y/.04)})
  // The baker's rolls inside. The top ones stay at every level of detail.
  const rolls=[[.005,.146,0],[.05,.09,.006],[-.03,.088,-.004],[.047,.032,-.006],[-.045,.032,.004]]
  for (let i=0;i<b.detail(5,5,3);i++) {
    const [x,y,z]=rolls[i],id='roll.'+i
    lump(b,id,'clay',[x,y,z],[.044,.029,.034],{yaw:.3*(i%3-1),rough:.06,n:b.detail(14,10,6),m:b.detail(8,6,4),
      color:i%2?0xc8924c:0xbd8440,wear:.1,dirt:.05})
    if (b.near) b.tube(id+'.score','clay',[-.026,0,.026].map(d=>[x+d,y+.0285-.006*(d/.026)**2,z]),.0018,{color:0xe2c489,sides:4})
  }
  if (b.far) return
  // Pasted block bottom, seen through the open mouth.
  for (const s of signs) {
    b.plate('bag.floor.flap.'+s,'paper',[[-hx*.92,s*hz*.9],[hx*.92,s*hz*.9],[hx*.55,s*.006],[-hx*.55,s*.006]],.0008,
      {at:[0,.0012,0],rot:[Math.PI/2,0,0],color:0xa5834f,bevel:.0002})
    if (b.near) b.rod('bag.crease.'+s,'paper',[-hx*.96,.108,s*(hz+.0022)],[hx*.96,.108,s*(hz+.0022)],.0006,{color:0x8f7045,n:4})
  }
}

function twineSpool(b,plan) {
  const m=plan.measures,R=m.baseRadius,rs=m.spoolRadius,[y0,y1]=m.spool,ym=(y0+y1)*.5,[ex,ey,ez]=m.eye
  const wire=0x6c6d66,armX=-R+.014
  // Turned base with a fixed spindle, a guide eye and a cutting blade.
  b.lathe('stand.base','wood',[[0,0],[R-.006,0],[R,.004],[R,.016],[R-.004,.022],[.02,.022],[.018,.024],[0,.024]],
    {n:b.detail(48,24,12),color:0x8a6238,wear:.45,dirt:(x,y)=>y<.006?.5:.15})
  b.lathe('stand.washer','brass',[[.005,.024],[.016,.024],[.016,.028],[.005,.028],[.005,.024]],{n:b.detail(24,16,8),color:0xb38a4c,wear:.5})
  b.rod('stand.spindle','steel',[0,.02,0],[0,y1+.034,0],.004,{color:0x8a8b83,n:8,wear:.5})
  b.ball('stand.knob','brass',[0,y1+.034,0],.007,{color:0xb38a4c,n:b.detail(12,8,6)})
  b.tube('guide.arm','steel',bend([[armX,.018,0],[armX,ey-.045,0],[ex,ey-.022,0],[ex,ey-.009,0]],.012,3),.003,
    {color:wire,sides:b.detail(8,6,4),wear:.5})
  b.ball('guide.foot','steel',[armX,.023,0],[.007,.003,.007],{color:0x55564f,n:8})
  b.ring('guide.eye','steel',m.eye,.008,.002,{axis:[.5,0,1],color:wire,n:b.detail(20,12,8),sides:b.detail(6,5,4),wear:.6})
  b.plate('guide.cutter','steel',[[0,0],[.012,.003],[0,.016]],.0008,{at:[ex,ey+.008,0],rot:[0,Math.PI/2,0],color:0xa3a49c,bevel:.0002,wear:.6})
  // The cross-wound package turns on the spindle as twine is drawn off.
  b.rig='spool'
  b.lathe('spool.flange','wood',[[.005,.0285],[.045,.0285],[.046,.032],[.045,y0],[.005,y0],[.005,.0285]],
    {n:b.detail(32,20,12),color:0x9a7446,wear:.5,dirt:.15})
  b.lathe('spool.core','paper',[[.016,y0],[.02,y0],[.02,y1+.006],[.016,y1+.006],[.016,y0]],{n:b.detail(24,16,8),color:0x8d7350,wear:.4})
  const outer=[[y0,rs*.86],[y0+.012,rs*.97],[ym,rs],[y1-.012,rs*.97],[y1,rs*.86]]
  b.lathe('spool.twine','cloth',[[.02,y0],...outer.map(([y,r])=>[r,y]),[.02,y1]],{n:b.detail(48,24,12),color:0xc2a568,wear:.3,dirt:.1,
    shade:(x,y,z)=>.88+.1*Math.sin(y*600+Math.atan2(z,x)*9)})
  const radiusAt=y=>{
    let i=0
    while (i<outer.length-2&&y>outer[i+1][0]) i++
    return lerp(outer[i][1],outer[i+1][1],(y-outer[i][0])/(outer[i+1][0]-outer[i][0]))
  }
  const strands=b.detail(9,5,0)
  for (let h=0;h<strands*2;h++) {
    const way=h%2?1:-1,phase=tau*Math.floor(h/2)/strands
    b.tube('spool.wind.'+h,'cloth',Array.from({length:13},(_,j)=>{
      const y=lerp(y0+.005,y1-.005,j/12),a=phase+way*tau*1.15*j/12,r=radiusAt(y)+.0007
      return [r*Math.cos(a),y,r*Math.sin(a)]
    }),.0017,{color:h%2?0xb3965a:0xcdb277,sides:4,steps:b.detail(36,18,12),wear:.4})
  }
  // The inner end is tucked across the top and marks every turn.
  b.tube('spool.end','cloth',[[.021,y1+.0012,0],[.034,y1+.002,.01],[.046,y1+.0016,.004]],.0017,{color:0xb3965a,sides:4,wear:.4})
  // The running end leaves the package at a tangent, passes the eye and trails off.
  b.rig='fixed'
  const turnOff=Math.atan2(ez,ex)+Math.acos(rs/Math.hypot(ex,ez)),rt=rs+.0012
  b.tube('twine.run','cloth',[[rt*Math.cos(turnOff),ym+.012,rt*Math.sin(turnOff)],m.eye,[ex-.004,ey-.012,.05],[ex+.004,.05,.1],
    [ex+.008,.016,.12],[armX-.002,.007,.13],[-.03,.0055,.148],m.tail],.0018,{color:0xcdb277,sides:b.detail(6,5,4),wear:.4,dirt:.15})
  if (b.near) for (const f of [-1,0,1]) b.rod('twine.fray.'+f,'cloth',m.tail,[m.tail[0]+.008,m.tail[1]-.001+.0012*Math.abs(f),m.tail[2]+.003+f*.003],.0006,
    {color:0xd8c084,n:4})
}

function butterPaperRoll(b,plan) {
  const m=plan.measures,[bw,bd]=m.base,ya=m.axle[1],R=m.radius,hw=m.width*.5,[,hy,hz]=m.hinge,[,by,bz]=m.blade
  const paint=paintOf(plan),steel=0x7b7c74,deck=.024,cx=bw*.5-.02,arm=cx-.009
  // Board on four pads carrying two flat-bar cheeks. The axle drops into open notches.
  for (const s of signs) for (const f of signs) b.ball('base.foot.'+s+'.'+f,'rubber',[s*cx,.003,f*(bd*.5-.02)],[.012,.003,.012],
    {color:0x302e29,n:b.detail(12,8,6)})
  b.box('base.board','wood',[0,.015,0],[bw,.018,bd],{color:0xa97948,radius:.004,wear:.45,dirt:.15})
  const v=ya-deck,notch=v-.005
  const cheek=[[-.07,0],[.07,0],[.07,.012],[.022,v+.011],[.006,v+.011],[.006,notch],[-.006,notch],[-.006,v+.011],[-.022,v+.011],[-.07,.012]]
  for (const s of signs) {
    b.plate('cheek.'+s,'paint',cheek,.004,{at:[s*cx,deck,0],rot:[0,Math.PI/2,0],color:paint,bevel:.0008,wear:.5,dirt:.15})
    b.box('cheek.'+s+'.foot','steel',[s*(cx-.014),deck+.002,0],[.026,.004,.13],{color:steel,radius:.001,wear:.5})
    for (const f of signs) b.ball('cheek.'+s+'.screw.'+f,'steel',[s*(cx-.016),deck+.0045,f*.045],[.004,.0018,.004],{color:0x55564f,n:8})
    b.rod('blade.pivot.'+s,'steel',[s*(cx-.012),hy,hz],[s*(cx+.005),hy,hz],.003,{color:0x55564f,n:8})
  }
  // Web from the roll to the tear edge, with a torn stub left hanging.
  const reach=Math.hypot(by-ya,bz),off=Math.atan2(by-ya,bz)+Math.acos(R/reach)
  const leave=[ya+R*Math.sin(off),R*Math.cos(off)]
  const web=[leave,[lerp(leave[0],by,.5),lerp(leave[1],bz,.5)],[by-.0012,bz],[by-.006,bz+.014],[.03,bz+.033],[.014,bz+.042]]
  const cols=b.detail(12,6,2)
  sheet(b,'web','paper',web.map(([y,z],j)=>Array.from({length:cols+1},(_,i)=>
    [lerp(-hw,hw,i/cols),y-(j===web.length-1&&i%2?.003:0),z])),{out:[0,1,1],color:0xf3ecd9,wear:.1,dirt:.05})
  // Roll, axle and wooden plugs turn as one.
  b.rig='roll'
  b.rod('roll.axle','steel',[-cx-.016,ya,0],[cx+.016,ya,0],.005,{color:steel,n:12,wear:.5})
  b.lathe('roll.paper','paper',[[.014,-hw],[R,-hw],[R,hw],[.014,hw],[.014,-hw]],
    {at:m.axle,axis:[1,0,0],n:b.detail(48,24,12),color:0xefe6cf,wear:.15,dirt:.08})
  const wraps=b.detail(6,3,0)
  for (const s of signs) {
    b.ball('roll.knob.'+s,'wood',[s*(cx+.02),ya,0],[.008,.012,.012],{color:0x8a6238,n:b.detail(12,8,6)})
    b.rod('roll.plug.'+s,'wood',[s*(hw-.004),ya,0],[s*(hw+.022),ya,0],.02,{end:.009,n:b.detail(16,12,8),color:0x9a7446,wear:.4})
    b.box('roll.plug.'+s+'.key','steel',[s*(hw+.0225),ya,0],[.0012,.004,.016],{color:0x3a3b37,radius:0})
    if (wraps) b.tube('roll.layers.'+s,'paper',Array.from({length:wraps*12+1},(_,i)=>{
      const a=tau*i/12,r=lerp(.026,R-.003,i/(wraps*12))
      return [s*(hw+.0006),ya+r*Math.sin(a),r*Math.cos(a)]
    }),.0006,{color:0xb9ad90,sides:4,steps:wraps*b.detail(24,12,12)})
  }
  // Hinged tear bar. It rests on the web by its own weight and lifts to thread a new roll.
  b.rig='blade'
  // The serrated plate lies along the outgoing web, its heel over the kink.
  const bar=[by+.002,bz+.004]
  for (const s of signs) b.rod('blade.arm.'+s,'steel',[s*arm,hy,hz],[s*arm,bar[0],bar[1]],.003,{color:steel,n:8,wear:.5})
  b.rod('blade.bar','steel',[-arm,bar[0],bar[1]],[arm,bar[0],bar[1]],.003,{color:steel,n:8,wear:.5})
  const teeth=b.detail(36,12,0),half=hw+.012
  const edge=[[-half,-.012],[half,-.012],[half,0],...Array.from({length:Math.max(0,teeth*2-1)},(_,i)=>
    [lerp(half,-half,(i+1)/(teeth*2)),i%2?0:.004]),[-half,0]]
  b.plate('blade.edge','steel',edge,.0015,{at:[0,by-.004,bz+.012],rot:[Math.PI/2+.3,0,0],color:0x9a9b93,bevel:.0003,wear:.6})
  b.rod('blade.tab.stem','steel',[.172,bar[0],bar[1]],[.172,by+.011,bz+.008],.002,{color:steel,n:6})
  b.ball('blade.tab','wood',[.172,by+.013,bz+.009],.006,{color:0x8a6238,n:b.detail(12,8,6),wear:.6})
  b.rig='fixed'
}

function eggCarton(b,plan) {
  const m=plan.measures,seed=plan.seed,[nx,nz]=m.grid,p=m.pitch,hy=m.hingeY,hx=m.length*.5,hz=m.depth*.5,H=m.lidHeight
  const pulp=0xa9a595,cupN=b.detail(20,12,8),cupR=p*.49,edgeN=b.detail(40,24,16)
  const mottle=(x,y,z)=>.9+.08*Math.sin(x*310+z*170)*Math.sin(y*260+x*90)
  const felt={color:pulp,wear:.3,dirt:.18,shade:mottle}
  const cells=Array.from({length:nx*nz},(_,k)=>[(k%nx-(nx-1)*.5)*p,(Math.floor(k/nx)-(nz-1)*.5)*p])
  // Moulded pulp tray: open cups under a deck that is pierced for each of them.
  for (const [k,[x,z]] of cells.entries()) b.lathe('tray.cup.'+k,'paper',[[0,0],[.011,0],[.0135,.002],[cupR*.96,hy*.86],[cupR,hy]],
    {...felt,at:[x,0,z],n:cupN})
  b.plate('tray.deck','paper',Array.from({length:edgeN},(_,i)=>{
    const [u,w]=squircle(tau*i/edgeN,8)
    return [hx*u,hz*w]
  }),.0016,{...felt,at:[0,hy,0],rot:[Math.PI/2,0,0],bevel:.0003,holes:cells.map(([x,z])=>circle(cupR,cupN,x,z))})
  // Cone posts between the cups carry the lid clear of the shells.
  for (let i=0;i<nx-1;i++) for (let j=0;j<nz-1;j++) b.lathe('tray.post.'+i+'.'+j,'paper',[[.012,hy-.002],[.0085,hy+.016],[.006,hy+.023],[0,hy+.024]],
    {...felt,at:[(i-(nx-2)*.5)*p,0,(j-(nz-2)*.5)*p],n:b.detail(12,8,4)})
  b.box('tray.lip','paper',[0,hy-.007,hz-.0008],[.13,.013,.0016],{...felt,radius:.0005})
  for (const s of signs) b.ball('tray.nub.'+s,'paper',[s*.05,hy-.007,hz+.0006],[.004,.004,.0024],{color:pulp,n:8})
  b.rod('tray.hinge','paper',[-hx*.9,hy,-hz],[hx*.9,hy,-hz],.0016,{color:0x99958a,n:6})
  // Eggs stand point down. One cup stays empty.
  const empty=emptyCell(plan),rows=b.detail(10,7,5)
  const shell=Array.from({length:rows+1},(_,j)=>[j%rows?.0215*Math.sin(Math.PI*(j/rows)**1.25):0,.002+.057*j/rows])
  for (const [k,[x,z]] of cells.entries()) if (k!==empty) b.lathe('egg.'+k,'clay',shell,
    {at:[x,0,z],n:cupN,color:sample(seed,'egg',k)<.6?0xc99b6d:0xece2cf,wear:.05,dirt:.06})
  // The lid swings on the pulp fold along the back edge.
  b.rig='lid'
  loft(b,'lid.shell','paper',spline([[hy+.0008,1,1],[hy+.012,1,1],[hy+H-.008,.955,.9],[hy+H,.9,.78]],b.detail(3,2,1)),edgeN,([y,sx,sz],a)=>{
    const [u,w]=squircle(a,5)
    return [hx*sx*u,y,hz*sz*w]
  },{...felt,capEnd:true,offset:false})
  if (!b.far) for (const s of signs) b.rod('lid.rib.'+s,'paper',[-hx*.7,hy+H,s*.014],[hx*.7,hy+H,s*.014],.004,{scale:[.4,1,1],n:8,color:pulp})
  // Front flap with two holes that button over the nubs on the tray.
  b.plate('lid.latch','paper',[[-.06,-.013],[.06,-.013],[.06,0],[-.06,0]],.0012,{...felt,at:[0,hy,hz+.0014],bevel:.0002,
    holes:signs.map(s=>circle(.0046,b.detail(12,8,6),s*.05,-.007))})
  b.rig='fixed'
}

const emitters={potatoSack,coalSack,refuseSack,flourSack,splitLogs,boxStrap,strawBale,sackScale,seedPacket,burlapRoll,paperBag,
  twineSpool,butterPaperRoll,eggCarton}

export function emit(b,plan) {
  const make=Object.hasOwn(emitters,plan.kind)&&emitters[plan.kind]
  if (!make) throw new RangeError('Unknown packing object '+plan.kind)
  b.rig='fixed'
  make(b,plan)
}
