import { Color } from 'three'
import { signs, circle, slot } from '../geometry.js'
import { TAU, mix, path, limit, smooth, rnd, curve } from '../skin.js'
import { tone, sheet, cord } from '../craft.js'
import { arc, flow, dressed, spun, loft, slab, pad, band, quads, lettering, setText, script, rod, wire, ring, placed } from '../still.js'

const {sin,cos,abs,PI,hypot,exp,sqrt}=Math,brass=0xb8934e,silver=0xc9c8c0,ink=0x24252a
const quiet={wear:0,dirt:0},polished={wear:.10,dirt:.08},glaze={wear:.02,dirt:.03}
/** Side casting between a base line and a crown y(z), from x0 to x1. */
function casting(w,id,name,color,crown,[x0,x1],base,n,o) {
  const e=.0022,k=[[x0,0],[x0,1],[x0+e,2],[x1-e,2],[x1,1],[x1,0]]
  w.skin(id,name,color,n,5,(u,_,i,j)=>{const [z,y]=crown(u),[x,q]=k[j];return [x,q===0?base(z):q===1?y-e:y,z,z/.28,y/.28,1]},{reverse:true,...o})
  for (const s of [0,1]) w.skin(id+'.end.'+s,name,color,1,1,(u,v)=>{const [z,y]=crown(s);return [mix(x0,x1,u),mix(base(z),y-e,v),z,u*.1,v*.3,1]},{reverse:s===1,...o})
}

const ribbonBlack=0x171724,ribbonRed=0x802534

// Both halves leave the rolls at a tangent. The last 12 mm are flat
// against the paper. Keep the two inks on one continuous cloth strip.
function inkRibbon(w,s,z,y) {
  const black=new Color(ribbonBlack),red=new Color(ribbonRed)
  const section=[[-.0055,1,red],[-.0005,1,red],[-.0005,1,black],[.0055,1,black],
    [.0055,1,black],[.0055,-1,black],[.0055,-1,black],[-.0005,-1,black],
    [-.0005,-1,red],[-.0055,-1,red],[-.0055,-1,red],[-.0055,1,red]]
  const point=(x,d,f)=>{
    const u=smooth(.012,.0846,x)
    return [s*x,mix(y,.1435,u)+d,mix(z,-.006,u)+f*.0003]
  }
  w.skin('ribbon.'+s,'cloth',black,w.detail(20,10,5),section.length-1,(u,v,i,j)=>{
    const [d,f,c]=section[j]
    return [...point(.0846*u,d,f),.302*u,d/.28,1,0,c]
  },{reverse:s<0,...quiet})
  if (s>0) quads(w,'ribbon.1.end','cloth',black,[[0,3,5,9].map(j=>point(0,...section[j]))])
}

const emitters={
  typewriter(w,b,m) {
    const black=0x1a1b1e,lacq={wear:.05,dirt:.05},steel=0xa5a7a6,n=w.detail(28,16,9),[,py,pz]=m.platen
    for (const i of signs) for (const j of signs) spun(w,'foot.'+i+'.'+j,'rubber',0x1b1a1a,[[0,0],[.0125,0],[.0140,.003],[.0115,.013]],{at:[i*.135,0,j*.130],n:w.detail(18,12,7),...quiet})
    // Cast bed, two side castings and the rear bridge.
    slab(w,'bed','lacquer',black,[.156,.158],[.012,.026],{r:.018,ease:.003,...lacq})
    const crown=u=>{const q=curve([[.156,.040,0],[.125,.044,0],[.085,.062,0],[.050,.096,0],[.030,.126,0],[-.010,.134,0],[-.085,.134,0],[-.128,.122,0],[-.150,.060,0]],40),f=u*40,i=Math.min(39,Math.floor(f));return [mix(q[i][0],q[i+1][0],f-i),mix(q[i][1],q[i+1][1],f-i)]}
    const gilt=(id,s)=>{if (w.lod!=='far') w.sweep(id,'brass',0xc2a052,path(w.detail(26,12,5),t=>{const [z,y]=crown(mix(.06,.94,t));return [s*.1583,Math.max(.031,y-.0085),z*.985]}),.00055,{n:4,...quiet})}
    for (const s of signs) {casting(w,'side.'+s,'lacquer',black,crown,s>0?[.142,.158]:[-.158,-.142],()=>.020,w.detail(34,18,9),lacq);gilt('gilt.'+s,s)}
    loft(w,'front','lacquer',black,[[.024,.146,.004,.001,0,.152],[.040,.146,.004,.001,0,.152]],lacq)
    loft(w,'rear','lacquer',black,[[.024,.146,.006,.001,0,-.142],[.118,.146,.006,.001,0,-.128]],lacq)
    b.box('works','paint',[0,.042,-.050],[.270,.044,.150],{color:0x101113,radius:.002})
    // Keyboard: four rows of nickel-ringed glass keys on bare levers.
    const rows=['1234567890','QWERTYUIOP','ASDFGHJKL;','ZXCVBNM,./'],marks=[],pitch=.0206
    for (let j=0;j<rows.length;j++) for (let i=0;i<rows[j].length;i++) {
      const r=3-j,x=(i-4.5)*pitch+(j-1.5)*.0055-.0018,z=.1445-r*.0195,y=.0590+r*.0125,c=rows[j][i],hot=c==='H'
      if (hot) w.rig='key'
      spun(w,'key.'+c,'lacquer',0xf0ead8,[[.0070,y+.0014],[0,y+.0014]],{at:[x,0,z],n:w.detail(32,14,6),...quiet})
      spun(w,'key.rim.'+c,'steel',0xb9bab7,[[0,y-.0016],[.0076,y-.0014],[.0083,y+.0006],[.0081,y+.0019],[.0077,y+.0022],[.0070,y+.0022],[.0069,y+.0014]],{at:[x,0,z],n:w.detail(32,14,6),...quiet})
      // The key arms pass below the basket, clear of the type heads.
      if (w.lod!=='far') w.sweep('lever.'+c,'steel',0x55575a,[[x,y-.0012,z],[x,y-.012,z],[x,.0385,z-.002],[x*.80,.0385,.022]],[.0010,.0011],{n:4,normal:[1,0,0],...quiet})
      if (w.lod!=='far') {
        // The operator sits at +Z. The H slug and its printed key travel together.
        const glyph=lettering(c,.0076,{at:[x,y+.00146,z+.0038],weight:'.;,'.includes(c)?.21:.14})
        if (hot) quads(w,'letter.h','paint',ink,glyph)
        else marks.push(...glyph)
      }
      w.rig='fixed'
    }
    slab(w,'space','wood',0x2a211c,[.066,.0062],[.0475,.0545],{r:.006,ease:.002,at:[0,.1660-.006],...lacq})
    for (const s of signs) {
      rod(w,'space.arm.'+s,'steel',0x6a6c6e,[s*.052,.048,.160],[s*.052,.036,.120],.0017)
      rod(w,'space.post.'+s,'steel',steel,[s*.052,.026,.120],[s*.052,.036,.120],.0025)
      spun(w,'shift.'+s,'paint',0xf0ead8,[[0,.0565],[.0090,.0568],[.0094,.0585],[.0085,.0598],[0,.0600]],{at:[s*.126,0,.1445],n:w.detail(28,11,6),...quiet})
      if (w.lod!=='far') {
        ring(w,'shift.rim.'+s,'steel',silver,[s*.126,.0598,.1445],.0085,.0006,{n:w.detail(32,14,6),sides:6})
        const p=(u,v)=>[s*.126+u,.06004,.1445-v]
        quads(w,'shift.arrow.'+s,'paint',ink,[
          [p(-.0008,-.004),p(.0008,-.004),p(.0008,.0006),p(-.0008,.0006)],
          [p(-.004,.0006),p(.004,.0006),p(.0002,.0045),p(-.0002,.0045)]
        ])
      }
      rod(w,'shift.arm.'+s,'steel',0x55575a,[s*.126,.057,.1445],[s*.124,.042,.105],.0016)
      rod(w,'shift.post.'+s,'steel',steel,[s*.124,.026,.105],[s*.124,.042,.105],.0025)
    }
    // Type bars rest in an open fan; the middle one can strike.
    const [,by,bz]=m.pivot,cy=.117,bars=w.detail(37,19,9),head=.066
    const paperRadius=.02055,ribbon=pz+paperRadius+.0005
    for (let i=0;i<bars;i++) {
      const a=mix(-1.32,1.32,i/(bars-1)),mid=i===(bars-1)/2
      const p=[.032*sin(a),cy-.032*cos(a),bz],h=[head*sin(a),cy-head*cos(a),bz+.0721]
      if (mid) {
        w.rig='bar'
        // Build the slug in its struck position and undo the hinge rotation.
        // The printing face stops flush with the front of the ink ribbon.
        placed(w,[0,0,0],[m.strike,0,0],()=>{
          const Y=py-by,Z=ribbon+.0003-bz
          w.sweep('type.bar','steel',0xb4b6b5,[[0,0,0],[0,Y-.001,Z+.0024]],[.0009,.0015],{n:4,normal:[1,0,0],...quiet})
          slab(w,'type.head','steel',0xc3c5c3,[.00185,.0016],[Y-.003,Y+.003],
            {at:[0,Z+.0016],r:.0003,ease:.0002,...quiet})
        })
        w.rig='fixed'
        continue
      }
      w.sweep('type.bar.'+i,'steel',0x9fa1a0,[p,h],[.0009,.0020],{n:4,normal:[cos(a),sin(a),0],...quiet})
      if (w.lod!=='far') placed(w,h,[0,0,a],()=>b_block(w,'type.'+i,0xb5b7b5,[.0020,.0040,.0030]))
    }
    for (const s of signs) {
      const [a,b]=s<0?[-1.42,-.082]:[.082,1.42]
      band(w,'segment.'+s,'steel',0x6f7173,arc(0,cy,.033,-PI/2+a,-PI/2+b,w.detail(16,9,5)),.011,[bz-.007,bz+.001],{wear:.1,dirt:.1})
    }
    rod(w,'segment.pin','steel',steel,[-.004,by,bz],[.004,by,bz],.0014)
    band(w,'basket','lacquer',black,arc(0,cy,.0745,-PI/2-1.30,-PI/2+1.30,w.detail(34,18,10)),.004,[bz+.052,bz+.086],lacq)
    for (const s of signs) {
      rod(w,'segment.post.'+s,'steel',steel,[s*.015,.064,bz-.004],[s*.015,.087,bz-.004],.0035)
      rod(w,'basket.arm.'+s,'steel',steel,[s*.053,.061,.021],[s*.053,.064,.050],.0025)
    }
    // Perforated steel reel caps. The inked cloth is visible through the slots.
    for (const s of signs) {
      const at=[s*.108,0,-.004]
      rod(w,'spindle.'+s,'steel',steel,[at[0],.063,at[2]],[at[0],.140,at[2]],.005)
      spun(w,'spindle.seat.'+s,'brass',brass,[[.012,.064],[.012,.067],[.007,.071],[.005,.071]],{at,n:w.detail(24,12,8),...polished})
      spun(w,'spool.'+s,'steel',0x8d8f8f,[[0,.1360],[.0275,.1360],[.0280,.1365],[.0280,.1378],[.012,.1378],[.012,.1490],[0,.1490]],{at,n:w.detail(56,20,11),...polished})
      const slots=w.lod==='far'?[]:Array.from({length:3},(_,i)=>{
        const a=i*TAU/3+.28*s
        return slot(.017,.0048,0,.017,w.detail(8,4,2)).map(([x,y])=>[x*cos(a)-y*sin(a),x*sin(a)+y*cos(a)])
      })
      b.plate('spool.cap.'+s,'steel',circle(.0278,w.detail(56,26,12)),.002,
        {at:[at[0],.150,at[2]],rot:[-PI/2,0,0],holes:slots,color:0x848786,bevel:.00018})
      spun(w,'spool.nut.'+s,'steel',silver,[[.007,.151],[.006,.152],[.0057,.155],[.0051,.1555],[0,.1555]],{at,n:w.detail(32,16,8),...polished})
      if (w.lod!=='far') b.box('spool.slot.'+s,'steel',[at[0],.15554,at[2]],[.0098,.00008,.00135],{rot:[0,s*.53,0],color:0x272824,radius:0})
      const roll={at,n:w.detail(60,24,12),...quiet}
      spun(w,'ribbon.roll.lower.'+s,'cloth',ribbonRed,[[.012,.1379],[.0235,.1379],[.0235,.143]],roll)
      spun(w,'ribbon.roll.'+s,'cloth',ribbonBlack,[[.0235,.143],[.0235,.14895],[.012,.14895]],roll)
      inkRibbon(w,s,ribbon,py)
    }
    for (const s of signs) rod(w,'guide.'+s,'steel',steel,[s*.0085,.063,-.036],[s*.0085,.1655,-.0385],.0013,{n:w.detail(14,8,4)})
    // Leave a throat through the bridge for the rising type bar.
    for (const s of signs) {
      slab(w,'name.plate.'+s,'lacquer',black,[.069,.006],[.118,.134],{r:.002,ease:.001,at:[s*.075,.026],...lacq})
      if (w.lod==='near') {
        const x=s*.073,f=(v,y)=>[x+v,.1205+y,.0321]
        quads(w,'name.line.'+s,'brass',0xc2a052,[0,.010].map(y=>[f(-.060,y),f(.060,y),f(.060,y+.0007),f(-.060,y+.0007)]))
      }
    }
    quads(w,'letters','paint',ink,marks)
    // Carriage on its rail.
    rod(w,'rail','steel',steel,[-.150,.1375,-.094],[.150,.1375,-.094],.0045,{n:w.detail(12,8,5)})
    w.rig='carriage'
    const W=.128
    spun(w,'platen','rubber',0x222123,[[0,-W],[.0185,-W],[.0200,-W+.0015],[.0200,W-.0015],[.0185,W],[0,W]],{axis:'x',at:[0,py,pz],n:w.detail(36,20,11),wear:.05,dirt:.1})
    for (const s of signs) {
      const o={axis:'x',at:[0,py,pz],n:w.detail(28,16,9),light:u=>.80+.20*cos(u*TAU*24)}
      spun(w,'knob.'+s,'wood',0x1d1917,[[0,.148],[.0135,.1482],[.0150,.150],[.0150,.163],[.0135,.165],[0,.1652]].map(([r,x])=>[r,s*x]).sort((a,c)=>a[1]-c[1]).map((p,i,l)=>p),{...o,...lacq})
      rod(w,'platen.axle.'+s,'steel',steel,[s*W,py,pz],[s*.150,py,pz],.0035,{n:w.detail(10,7,4)})
      loft(w,'carriage.end.'+s,'lacquer',black,[[.142,.0030,.036,.006,s*(W+.0075),pz-.010],[.150,.0030,.038,.006,s*(W+.0075),pz-.010],[.181,.0030,.024,.006,s*(W+.0075),pz-.006]],lacq)
      rod(w,'bail.arm.'+s,'steel',steel,[s*(W+.0075),py+.018,pz+.010],[s*(W+.0035),py+.0245,pz+.0135],.0018)
    }
    loft(w,'carriage.bar','steel',0x8a8c8c,[[.142,W+.006,.0040,.001,0,-.094],[.1485,W+.006,.0040,.001,0,-.094]],polished)
    // Sloping paper table, bail with rollers and the line lever.
    placed(w,[0,.168,pz-.030],[-.42,0,0],()=>loft(w,'paper.table','lacquer',black,[[0,.112,.0012,.0005],[.050,.112,.0012,.0005],[.056,.106,.0010,.0005]],lacq))
    for (const s of signs) rod(w,'paper.stay.'+s,'steel',steel,[s*.102,.1485,-.094],[s*.102,.170,pz-.031],.0023)
    rod(w,'bail','steel',steel,[-W-.004,py+.0245,pz+.0135],[W+.004,py+.0245,pz+.0135],.0016,{n:w.detail(8,6,4)})
    for (const s of signs) rod(w,'bail.roll.'+s,'rubber',0x2a2829,[s*.050-.007,py+.0245,pz+.0135],[s*.050+.007,py+.0245,pz+.0135],.0042,{n:w.detail(14,9,6)})
    wire(w,'return','steel',0xb9bab8,[[-W-.010,.181,pz-.004],[-W-.016,.196,pz+.004],[-W-.026,.200,pz+.030],[-W-.034,.196,pz+.050]],t=>[.0016,mix(.0032,.0060,smooth(.6,1,t))],{normal:[0,1,0],steps:w.detail(16,9,5),n:w.detail(9,6,4),...polished})
    // Sheet of letter paper with the lines typed so far.
    // Wrap the stock outside the rubber, leaving along the tangent under the bail.
    const exit=.61,line=[...arc(pz,py,paperRadius,-2.36,0,w.detail(20,12,8)),
      ...arc(pz,py,paperRadius,0,exit,w.detail(6,4,3)).slice(1),
      [pz+(paperRadius-(.286-py)*sin(exit))/cos(exit),.286]]
    band(w,'paper','paper',0xefe7d2,line,.0004,[-.098,.098],{warp:([z,y,x])=>[x,y,z],nz:1,...quiet})
    if (w.lod!=='far') {
      const run=[0];for (let i=1;i<line.length;i++) run.push(run[i-1]+hypot(line[i][0]-line[i-1][0],line[i][1]-line[i-1][1]))
      const total=run.at(-1),put=(x,y)=>{const d=limit((total-.012+y)/total)*total;let i=1;while(i<line.length-1&&run[i]<d)i++;const f=(d-run[i-1])/(run[i]-run[i-1]),z=mix(line[i-1][0],line[i][0],f),h=mix(line[i-1][1],line[i][1],f),t=[line[i][0]-line[i-1][0],line[i][1]-line[i-1][1]],L=hypot(...t);return [x-.080,h-t[0]/L*.00031,z+t[1]/L*.00031]}
      quads(w,'typing','paper',0x33333c,setText(w,12,[.160,.100],w.lod==='near'?.0068:.0136,put,{ink:.34,indent:6}))
    }
    w.rig='fixed'
  },
  telegraphKey(w,b,m) {
    const wood=tone(w,1,[0x6a3f22,0x4d2d1b]),[px,py]=m.pivot,n=w.detail(52,15,8)
    slab(w,'base','wood',wood,[.078,.045],[.002,.016],{r:.006,ease:.0035,wear:.12,dirt:.08})
    slab(w,'felt','cloth',0x2f4a3a,[.072,.039],[0,.0025],{r:.005,ease:0,...quiet})
    slab(w,'plate','brass',brass,[.046,.0165],[.016,.0190],{r:.004,ease:.0006,at:[.004,0],...polished})
    for (const s of signs) loft(w,'post.'+s,'brass',brass,[[.019,.0070,.0028,.001,px,s*.0140],[.036,.0060,.0028,.001,px,s*.0140],[.041,.0040,.0028,.001,px,s*.0140]],polished)
    for (const s of signs) {
      spun(w,'trunnion.'+s,'brass',0x9a7a3e,[[0,-.0050],[.0042,-.0050],[.0050,-.0042],[.0050,.0010],[.0020,.0015],[.0008,.0085]].map(([r,z])=>[r,-s*z]).sort((a,c)=>a[1]-c[1]),{axis:'z',at:[px,py,s*.0200],n:w.detail(42,14,7),...polished})
      if (w.lod==='near') b.box('trunnion.slot.'+s,'steel',[px,py,s*.02503],[.0078,.00091,.00008],
        {color:0x443423,radius:0,rot:[0,0,s*.72]})
    }
    // Both stops meet the actual contact tips at the limits of lever travel.
    const down=py-.042*sin(m.dip)-.0036*cos(m.dip)
    spun(w,'anvil','brass',brass,[[.0062,.019],[.0062,.0245],[.0030,.0260],[.0028,down],[0,down]],{at:[.030,0,0],n:w.detail(32,12,7),...polished})
    spun(w,'stop','brass',brass,[[.0055,.019],[.0055,.0264],[.0051,py-.0072],[0,py-.0072]],{at:[-.044,0,0],n:w.detail(32,12,7),...polished})
    // Closing spring under the lever.
    if (w.lod!=='far') w.sweep('spring','steel',0x9a9c9b,path(w.detail(70,34,8),t=>[.008+.0034*cos(t*TAU*6),mix(.0190,.0300,t),.0034*sin(t*TAU*6)]),.0006,{n:4,...quiet})
    // Four milled terminals with cloth-covered wire.
    for (const i of signs) for (const s of signs) {
      const x=i*.064,z=s*.028,r=[[.0060,.016],[.0060,.0185],[.0030,.0190],[.0030,.0225],[.0062,.0230],[.0066,.0245],[.0066,.0285],[.0055,.0298],[0,.0300]]
      spun(w,'terminal.'+i+'.'+s,'brass',brass,r,{at:[x,0,z],n:w.detail(64,16,8),light:(u,q,y)=>y>.0235&&y<.0290?.89+.11*cos(u*TAU*24):1,...polished})
    }
    for (const s of signs) wire(w,'lead.'+s,'cloth',s>0?0x7a3028:0x3c4a38,[[-.0605,.0207,s*.0265],[-.074,.0200,s*.030],[-.083,.0100,s*.034],[-.087,.0022,s*.040],[-.080,.0022,s*.050]],.0018,{steps:w.detail(20,11,6),n:w.detail(7,5,4),...quiet})
    w.rig='lever'
    const K=m.knob[0]-px
    // The short follower slides inside the hollow coil as the key dips.
    if (w.lod!=='far') spun(w,'follower','steel',silver,[[0,-.006],[.0021,-.006],[.0021,0]],{at:[.020,0,0],n:w.detail(18,10,6)})
    // A flat bar milled from one blank. A separate collar lifts the knob.
    b.box('lever','brass',[(K+.004-.040)/2,.0008,0],[K+.044,.0048,.0104],
      {rig:'lever',color:brass,radius:.00032,...polished})
    spun(w,'knob.seat','brass',brass,[[.0046,.0032],[.0046,.004],[.003,.0046],[.003,.0084],[0,.0084]],{at:[K,0,0],n:w.detail(28,14,8),...polished})
    rod(w,'arbor','steel',0x8d8f90,[0,0,-.012],[0,0,.012],.0034,{n:w.detail(18,8,5)})
    spun(w,'contact','brass',silver,[[0,-.0036],[.0024,-.0034],[.0024,.0015]],{at:[.042,0,0],n:w.detail(32,10,5)})
    spun(w,'back.stop','brass',0x9a7a3e,[[0,-.0072],[.0021,-.0070],[.0021,.0045],[.0056,.0050],[.0056,.0085],[.0045,.0095],[0,.0095]],{at:[-.032,0,0],n:w.detail(64,16,8),light:(u,r,y)=>y>.0049&&y<.009?.89+.11*cos(u*TAU*24):1,...polished})
    if (w.lod==='near') b.box('adjuster.slot','steel',[-.032,.00954,0],[.0086,.0001,.0011],
      {rig:'lever',color:0x372b21,radius:0,rot:[0,-.52,0]})
    spun(w,'knob.skirt','rubber',0x1a1817,flow([[.0028,.0075],[.0150,.0088],[.0158,.0102],[.0100,.0118],[.0080,.0140],[.0100,.0178],[.0098,.0208],[.0060,.0228],[0,.0232]],w.detail(26,14,8)),{at:[K,0,0],n,...glaze})
    w.rig='fixed'
  },
  headphones(w,b,m) {
    const hide=0x2a201b,gx=m.gap,zc=.075,n=w.detail(34,20,11),r=m.cup
    // The set lies with its ear pads turned up towards each other.
    for (const s of signs) placed(w,[s*gx,.0262,zc],[0,0,s*.62],()=>{
      spun(w,'shell.'+s,'rubber',0x1b191a,[[0,-.0135],[.016,-.0132],[r-.004,-.0115],[r,-.0080],[r,.0010],[r-.0015,.0030]],{n,...glaze})
      spun(w,'ring.'+s,'brass',0xb5b5af,[[r-.001,-.0016],[r+.0008,-.0012],[r+.0008,.0010],[r-.001,.0014]],{n,...polished})
      spun(w,'cap.'+s,'rubber',0x1b191a,[[r-.0015,.0030],[r-.002,.0072],[r-.006,.0090],[.013,.0072],[.0065,.0052],[.0060,.0010],[0,.0008]],{n,...glaze})
      spun(w,'boss.'+s,'brass',0xb5b5af,[[0,-.0205],[.0045,-.0200],[.0050,-.0165],[.0038,-.0130]],{n:w.detail(16,10,6),...polished})
    })
    // Two leather-covered spring bands reach over the head.
    const over=(k,lift)=>curve([[-gx-.012,.0118,zc-.004],[-gx-.018,.013,zc-.050],[-gx+.004,.0115+lift,-.035-k*.4],[-.045,.0090+lift,-.074-k],[0,.0085+lift,-.088-k],[.045,.0090+lift,-.074-k],[gx-.004,.0115+lift,-.035-k*.4],[gx+.018,.013,zc-.050],[gx+.012,.0118,zc-.004]],w.detail(54,28,15))
    for (const [i,k] of [0,.011].entries()) w.sweep('band.'+i,'paint',hide,over(k,i*.0005),[.0019,.0085-.002*i],{normal:[0,.12,1],n:w.detail(9,6,4),wear:.25,dirt:.1})
    for (const s of signs) {
      w.sweep('slider.'+s,'brass',0xb5b5af,[[s*(gx+.0165),.0126,zc-.040],[s*(gx+.0160),.0125,zc-.026]],[.0036,.0098],{normal:[1,0,0],n:w.detail(9,6,4),...polished})
      wire(w,'fork.'+s,'steel',0xa9aaa6,[[s*(gx+.0155),.0125,zc-.030],[s*(gx+.017),.0122,zc-.012],[s*(gx+.0125),.0118,zc-.001]],.0020,{steps:w.detail(12,7,4),n:w.detail(8,6,4)})
      cord(w,'lead.'+s,curve([[s*(gx+.012),.0085,zc+.014],[s*(gx+.018),.0024,zc+.034],[s*(gx-.012),.0020,zc+.058],[s*.030,.0020,zc+.050],[s*.0025,.0024,zc+.030]],w.detail(28,15,8)),.0017,{color:0x4b3a2e,lay:.007,n:w.detail(6,5,4),...quiet})
    }
    pad(w,'split','wood',0x231c19,[0,.0042,zc+.026],[.0060,.0042,.0085],{edge:.7,n:w.detail(14,9,6),...quiet})
    cord(w,'cord',curve([[0,.0036,zc+.017],[-.012,.0022,.060],[-.048,.0022,.030],[-.020,.0022,-.018],[.030,.0022,.002],[.040,.0022,.045],[.010,.0066,.106],[-.010,.0022,.125],[.004,.0050,.1350]],w.detail(74,38,19)),.0020,{color:0x4b3a2e,lay:.008,n:w.detail(6,5,4),...quiet})
    spun(w,'plug','wood',0x231c19,[[0,0],[.0040,.0005],[.0056,.004],[.0056,.020],[.0046,.023]],{axis:'x',at:[.002,.0058,.1352],n:w.detail(16,10,6),...glaze})
    spun(w,'plug.pin','brass',brass,[[.0030,.023],[.0030,.046],[.0022,.047],[.0030,.050],[.0012,.054],[0,.0542]],{axis:'x',at:[.002,.0058,.1352],n:w.detail(12,8,5)})
  },
  messagePad(w,b,m) {
    const [X,Z]=m.half,T=m.top,form=0xeae2c8
    slab(w,'card','paper',0x8a7a5e,[X,Z],[0,.0016],{r:.001,ease:0,...quiet})
    const rows=w.detail(9,4,1),o={r:.0006,ease:0,...quiet}
    for (let i=0;i<rows;i++) slab(w,'sheets.'+i,'paper',[0xe4dbc0,0xd9d0b4][i%2],[X-.0008+.0006*rnd(w.seed,i),Z-.0008+.0006*rnd(w.seed,i+9)],[mix(.0016,T,i/rows),mix(.0016,T,(i+1)/rows)],o)
    slab(w,'binding','cloth',tone(w,1,[0x7a2c2a,0x2c4660,0x35513f]),[X+.0006,.0075],[.0002,T+.0005],{r:.001,ease:.0004,at:[0,-Z+.0070],...quiet})
    // Uppermost form, its corner lifted by use.
    const lift=(x,z)=>T+.011*smooth(.122,.159,z+(x+.02)*.55)**1.6
    w.skin('form','paper',form,w.detail(22,12,8),w.detail(30,18,12),(u,v)=>{const x=mix(-X+.001,X-.001,u),z=mix(-Z+.0145,Z-.0012,v);return [x,lift(x,z),z,u*.5,v*.7,1]},{reverse:true,...quiet})
    const P=(x,z)=>[x,lift(x,z)+.00009,z],h=w.lod==='near'?.00025:.0006
    const out=[],A=-.062,B=.062
    const rule=(x,X,z)=>out.push([P(x,z+h),P(X,z+h),P(X,z-h),P(x,z-h)])
    for (const z of [-.064,-.050,-.036]) rule(A,B,z)
    for (const x of [A,-.020,.022,B]) out.push([P(x-h,-.036),P(x+h,-.036),P(x+h,-.064),P(x-h,-.064)])
    for (let i=0;i<w.detail(9,6,4);i++) rule(A,i===8?.022:B,-.018+i*.0125*9/w.detail(9,6,4))
    if (w.lod!=='far') out.push(...lettering('MESSAGE FORM',.0085,{map:(x,y)=>P(x,-.0715-y),weight:.15,gap:1.9}))
    if (w.lod==='near') for (const [x,z,t] of [[-.060,-.0605,'OFFICE'],[-.018,-.0605,'WORDS'],[.024,-.0605,'TIME'],[-.060,-.0465,'NO.'],[-.018,-.0465,'CHARGE'],[.024,-.0465,'DATE']]) out.push(...lettering(t,.0024,{map:(px,py)=>P(x+px,z-py),align:0,weight:.16}))
    quads(w,'print','paper',0x4a4f45,out)
    if (w.lod!=='far') {
      const ink=[]
      for (const [i,text] of ['SEND TO STAGE', '2 BRASS LAMPS', '1 VIOLIN CASE', '1 SMALL CLOCK'].entries()) {
        const x=-.047+.004*rnd(w.seed,i+150)
        ink.push(...lettering(text,.0067,{align:0,slope:.24,weight:.126,
          map:(a,b)=>P(x+a,-.020+a*.012+i*.0125-b+.00038*sin(a*248+i))}))
      }
      if (w.lod==='near') {
        for (const [x,z,t] of [[-.055,-.052,'STORE'],[-.007,-.052,'12'],[.032,-.052,'7.45'],[-.051,-.038,'218'],[.032,-.038,'6 JUL']])
          ink.push(...lettering(t,.0048,{align:0,slope:.22,map:(a,b)=>P(x+a,z-b)}))
        ink.push(...script(w,5,[.073,.022],.0125,(x,y)=>P(-.054+x,.043-y),{pen:.00054,short:.6}))
      }
      quads(w,'writing','paper',0x203458,ink)
    }
    // The hexagon and the ferrule both touch the flat part of the sheet.
    const c=tone(w,6,[0x7c2f2c,0x2f4a3c,0x2f3f6a]),y=T+.0040
    placed(w,[.050,0,.008],[0,-.17,0],()=>{
      w.sweep('pencil','paint',c,[[0,y,-.070],[0,y,.068]],.0040,{n:6,...quiet})
      w.sweep('pencil.wood','wood',0xd2ad78,[[0,y,-.070],[0,y,-.083]],t=>mix(.004,.0010,t),{n:6,...quiet})
      w.sweep('pencil.lead','paint',0x2b2b2e,[[0,y,-.083],[0,y,-.087]],t=>mix(.0010,.0002,t),{n:6,...quiet})
      spun(w,'pencil.cap','brass',brass,[[.0040,.068],[.0040,.0745],[.0036,.075],[0,.075]],{axis:'z',at:[0,y,0],n:w.detail(20,12,8)})
    })
  },
  deskBell(w,b,m) {
    const metal=tone(w,1,[brass,silver]),n=w.detail(56,30,16),wood=0x3a231a
    spun(w,'base','wood',wood,flow([[0,0],[.0440,0],[.0475,.003],[.0470,.008],[.0420,.0110],[.0400,.0125],[.0100,.0128],[0,.0128]],w.detail(24,13,8)),{n,wear:.1,dirt:.08})
    spun(w,'stem','brass',metal,[[.006,.0125],[.006,.030],[.0038,.032],[.0038,.051],[.0056,.052],[.0056,.0542],[.00272,.0543],[.00272,.026]],{n:w.detail(24,12,8),...polished})
    const dome=flow([[.0405,.0170],[.0415,.0185],[.0385,.0300],[.0300,.0450],[.0170,.0535],[.0060,.0555]],w.detail(26,14,8))
    spun(w,'dome','brass',metal,dome,{n,...polished})
    spun(w,'dome.in','brass',metal,[dome.at(-1),...dome.map(([r,y])=>[Math.max(.004,r-.0016),y-.0014]).reverse(),dome[0]],{n,...polished,light:()=>.45})
    if (w.lod!=='far') for (const y of [.0215]) ring(w,'dome.line','brass',metal,[0,y,0],.0411,.0007,{n,sides:4,...polished})
    spun(w,'nut','brass',metal,[[.0085,.0550],[.0085,.0572],[.0052,.0585],[.0045,.0592]],{n:w.detail(20,12,8),...polished})
    w.rig='button'
    spun(w,'button','brass',metal,[[.0026,.032],[.0026,.0610],[.0062,.0620],[.0068,.0635],[.0050,.0655],[0,m.top]],{n:w.detail(24,14,8),...polished})
    w.rig='fixed'
  },
  roomKey(w,b,m) {
    const steel=tone(w,1,[0x8d8f8e,0xa88a52]),y=.0042,x=m.bow,n=w.detail(16,10,6),o={wear:.15,dirt:.15},plate=tone(w,3,[brass,0xe6dcc4]),number=String(1+Math.floor(98*rnd(w.seed,7)))
    // Pierced bow, turned shank and a cut bit lying flat.
    w.sweep('bow','steel',steel,path(w.detail(34,20,11),t=>{const a=t*TAU,k=.0125*(1+.14*cos(3*a+PI));return [x+.002+k*1.05*cos(a),y,k*1.05*sin(a)]}),[.0024,.0030],{closed:true,normal:[0,1,0],n:w.detail(10,7,5),...o})
    spun(w,'collar','steel',steel,[[.0030,-.0190],[.0050,-.0180],[.0052,-.0165],[.0034,-.0150],[.0034,-.0140],[.0046,-.0130],[.0030,-.0115]],{axis:'x',at:[x-.001,y+.0008,0],n:w.detail(18,11,7),...o})
    rod(w,'shank','steel',steel,[x-.014,y,0],[-.082,y-.0004,0],.0029,{n,...o})
    pad(w,'tip','steel',steel,[-.082,y-.0004,0],[.0022,.0029,.0029],{edge:1,n,...o})
    for (const [i,[a,c,d]] of [[-.0795,-.0760,.0150],[-.0762,-.0715,.0105],[-.0717,-.0680,.0150],[-.0682,-.0650,.0085]].entries()) loft(w,'bit.'+i,'steel',steel,[[y-.0018,(c-a)/2,d/2,.0003,(a+c)/2,.0015+d/2],[y+.0012,(c-a)/2,d/2,.0003,(a+c)/2,.0015+d/2]],{...o})
    ring(w,'link','steel',0x8a8c8b,[-.004,.0052,.0],.0145,.0011,{n:w.detail(30,18,10),sides:w.detail(6,5,4),...o})
    // Oval tag with the number stamped on it.
    const [tx,,tz]=m.tag,T=.0050
    placed(w,[tx,0,tz],[0,.12,0],()=>{
      spun(w,'tag',plate===brass?'brass':'china',plate,[[0,.0004],[.0200,.0004],[.0212,.0012],[.0212,T-.0010],[.0200,T],[0,T]].map(([r,h])=>[r,h]),{n:w.detail(48,26,14),squash:1.0,...o})
      for (const s of [1]) slab(w,'tag.ear','brass',brass,[.0075,.0055],[.0008,T-.0006],{at:[-.0265,0],r:.005,ease:.0005,...o})
      ring(w,'tag.line','brass',0x5d4a28,[0,T,0],.0180,.0004,{n:w.detail(44,24,13),sides:4,...quiet})
      quads(w,'number','paint',0x1f1a15,lettering(number,.0155,{at:[0,T+.0001,.0077],weight:.17}))
      // Stamped on the reverse too. The tag must read when turned over.
      if (w.lod!=='far') {
        ring(w,'tag.line.back','brass',0x5d4a28,[0,.0004,0],.018,.0004,{n:w.detail(44,24,13),sides:4,...quiet})
        quads(w,'number.back','paint',0x1f1a15,lettering(number,.0155,{at:[0,.0003,-.0077],up:[0,0,1],weight:.17}))
      }
    })
    ring(w,'tag.ring','brass',brass,[tx-.0305,.0052,tz+.0035],.0050,.0009,{axis:'z',n:w.detail(20,12,8),sides:w.detail(6,5,4),...o})
  },
  clocheTray(w,b,m) {
    const n=w.detail(84,44,22),o=polished,ex=1.38,[ry,rr]=m.rim
    // Oval dish: spun as a circle, then drawn out along X.
    const oval=(id,name,color,rows,q={})=>w.skin(id,name,color,n,rows.length-1,(u,v,i,j)=>{const [r,y]=rows[j],a=u*TAU;return [(r+.055)*1.0*sin(a)*(r?1:0)+(r?0:0),y,r*cos(a),sin(a)*r/.28,cos(a)*r/.28,q.light?.(u,r,y)??1]},{seam:true,...o,...q})
    const R=.158
    oval('tray','brass',silver,[[.001,.0030],[.108,.0030],[.114,0],[.119,.0004],[.128,.0070],[.150,.0120],[R,.0140],[R+.0015,.0165],[R,.0180],[.150,.0140],[.128,.0095],[.118,.0040],[.106,.0050],[.001,.0050]])
    w.sweep('gadroon','brass',silver,path(n,t=>{const a=t*TAU;return [(R+.0555)*sin(a),.0166,(R+.0005)*cos(a)]}),t=>.0026*(w.lod==='near'?1+.22*cos(t*TAU*42):1),{closed:true,normal:[0,1,0],n:w.detail(7,5,4),...o})
    if (w.lod==='near') for (const r of [.098,.101]) w.sweep('engraved.'+r,'brass',0x8d8c86,path(n,t=>[(r+.055)*sin(t*TAU),.0051,r*cos(t*TAU)]),.0004,{closed:true,n:4,...quiet})
    for (const s of signs) wire(w,'handle.'+s,'brass',silver,[[s*.203,.0160,-.050],[s*.222,.0240,-.050],[s*.2355,.0290,-.030],[s*.2385,.0300,0],[s*.2355,.0290,.030],[s*.222,.0240,.050],[s*.203,.0160,.050]],t=>.0042+.0012*sin(PI*t),{steps:w.detail(34,18,10),n:w.detail(10,7,5),...o})
    // China plate under the dome.
    const rim=tone(w,1,[0x7c2f34,0x2f4670,0x3c5c48])
    spun(w,'plate','china',0xf0ebdd,[[0,.0065],[.058,.0065],[.060,.0052],[.064,.0055],[.072,.0085],[.104,.0165],[.1055,.0175],[.1040,.0185],[.074,.0115],[.066,.0095],[0,.0095]],{n:w.detail(64,34,18),...glaze})
    for (const [r,y,t] of [[.099,.0176,.0009],[.0775,.0126,.0005]]) ring(w,'plate.line.'+r,'paint',rim,[0,y,0],r,t,{n:w.detail(64,34,18),sides:4,...quiet})
    w.rig='dome'
    const H=m.height-ry,dome=flow([[rr-.002,.0080],[rr-.008,.040],[rr-.030,.085],[rr-.070,.115],[.018,.1265],[.008,.128]],w.detail(28,15,9))
    spun(w,'dome','brass',silver,[[rr-.002,-.0006],[rr,0],[rr+.0012,.0030],[rr-.0005,.0060],...dome],{n,...o})
    spun(w,'dome.in','brass',silver,[...dome.map(([r,y])=>[Math.max(.001,r-.0018),y-.0016]).reverse(),[rr-.0035,.002],[rr-.002,-.0006]],{n,...o,light:()=>.70})
    for (const [y,r] of [[.040,rr-.0077],[.045,rr-.0092]]) ring(w,'bead.'+y,'brass',silver,[0,y,0],r,.0010,{n,sides:4,...o})
    spun(w,'knob','brass',silver,flow([[.013,.1265],[.0115,.1300],[.0050,.1350],[.0050,.1390],[.0105,.1450],[.0118,.1510],[.0085,.1575],[0,H]],w.detail(26,14,8)),{n:w.detail(28,16,9),...o})
    w.rig='fixed'
  },
  sodaSiphon(w,b,m) {
    const glass=tone(w,1,[0xa9c6c2,0xb9cdd6,0xa8c2a4]),n=w.detail(48,26,14),[px,py]=m.pivot
    const body=[[0,.006],[.032,.0045],[.036,.0006],[.041,.002],[.0445,.010],[.0450,.030],[.0450,.150],[.0425,.176],[.0310,.206],[.0205,.224],[.0180,.236]]
    spun(w,'bottle','window',glass,body,{n,...quiet})
    const inner=[[.0165,.234],[.0190,.222],[.0290,.204],[.0400,.174],[.0418,.150],[.0418,.014],[.036,.010],[0,.010]]
    spun(w,'bottle.in','window',glass,inner,{n,...quiet})
    spun(w,'soda','water',0xcfe0de,[[0,.0115],[.0405,.0150],[.0412,.158],[.0385,.176],[0,.1762]],{n,...quiet})
    rod(w,'tube','window',0xe4ecea,[0,.018,0],[0,.236,0],.0028,{n:w.detail(10,7,5),...quiet})
    // Wire netting over the glass.
    if (w.lod!=='far') {
      const turns=w.detail(9,6,0),k=w.detail(26,14,6),R=y=>.0456-.0025*smooth(.150,.176,y)-.0115*smooth(.176,.206,y)
      for (const s of signs) for (let i=0;i<turns;i++) w.sweep('net.'+s+'.'+i,'steel',0x9b9c98,path(k,t=>{const y=mix(.026,.200,t),a=s*(i/turns*TAU+t*2.4);return [R(y)*sin(a),y,R(y)*cos(a)]}),.0006,{n:3,...quiet})
      for (const y of [.026,.200]) ring(w,'net.hoop.'+y,'steel',0x9b9c98,[0,y,0],R(y),.0010,{n,sides:4,...quiet})
    }
    // Nickel head with collar, spout and valve.
    spun(w,'head','brass',silver,[[.0195,.222],[.0225,.224],[.0225,.244],[.0200,.247],[.0145,.250],[.0135,.262],[.0155,.268],[.0155,.284],[.0125,.290],[.0070,.294],[.0060,.299],[0,.2995]],{n:w.detail(36,20,11),light:(u,r,y)=>y>.225&&y<.243?.86+.14*cos(u*TAU*20):1,...polished})
    wire(w,'spout','brass',silver,[[.010,.276,0],[.030,.279,0],[.052,.283,0],[.0635,.279,0],[.0665,.267,0],[.0660,.2615,0]],t=>mix(.0068,.0048,t),{steps:w.detail(24,13,7),n:w.detail(14,9,6),...polished})
    spun(w,'spout.lip','brass',silver,[[.0036,.2595],[.0056,.2595],[.0060,.2615],[.0052,.2640]],{at:[.0660,0,0],n:w.detail(18,11,7),...polished})
    for (const s of signs) loft(w,'yoke.'+s,'brass',silver,[[.286,.0045,.0014,.0005,px,s*.0088],[py+.004,.0038,.0014,.0005,px,s*.0088]],polished)
    rod(w,'yoke.pin','brass',0xa5a49c,[px,py,-.0115],[px,py,.0115],.0018,{n:w.detail(10,7,5)})
    w.rig='lever'
    w.sweep('lever','brass',silver,curve([[.016,-.0010,0],[0,.0010,0],[-.018,.0030,0],[-.036,-.0040,0],[-.048,-.0180,0],[-.0525,-.0350,0]],w.detail(24,13,7)),t=>[.0022,mix(.0062,.0085,t)],{normal:[0,1,0],n:w.detail(10,7,5),...polished})
    w.rig='fixed'
  },
  decanter(w,b,m) {
    const n=w.detail(48,24,12),cut=12,glass=0xe6ecea,N=m.neck
    // Flat-cut panels on the shoulder, a star of facets below.
    const facet=(u,k)=>{const a=((u*cut)%1-.5)*TAU/cut;return mix(1,cos(PI/cut)/cos(a),k)}
    const rows=[[0,.0060],[.036,.0055],[.042,.0010],[.047,0],[.0520,.004],[.0545,.014],[.0575,.034],[.0575,.060],[.0540,.086],[.0420,.112],[.0270,.132],[.0205,.150],[.0185,.170],[.0180,.200],[.0205,.214],[.0265,N-.003],[.0268,N],[.0245,N+.0015],[.0145,N-.008],[.0135,N-.030]]
    const side=(id,list,o)=>w.skin(id,'window',glass,n,list.length-1,(u,v,i,j)=>{const [r,y]=list[j],a=u*TAU,k=limit((y-.090)/.02)*limit((N-.018-y)/.01),q=r*facet(u,k*.95)*(y<.060&&y>.012&&w.lod!=='far'?1+.016*cos(u*TAU*cut*2)*Math.sign(sin((y-.012)/.048*PI)):1);return [q*sin(a),y,q*cos(a),u,v,k?(1+.10*cos(u*cut*TAU)):1]},{seam:true,...quiet,...o})
    side('glass',rows)
    side('glass.in',[[.0135,N-.030],[.0150,.170],[.0165,.150],[.0225,.132],[.0370,.112],[.0495,.086],[.0530,.060],[.0530,.034],[.0490,.016],[.036,.0115],[0,.011]])
    const wine=tone(w,2,[0x5a0f1c,0x8a4a18,0x6b1520])
    spun(w,'wine','lacquer',wine,[[0,.0118],[.0355,.0122],[.0470,.0170],[.0512,.0345],[.0512,.0605],[.0476,.0850],[.0382,m.wine],[0,m.wine]],{n,...quiet})
    for (const y of [.140,.147]) ring(w,'neck.ring.'+y,'window',glass,[0,y,0],y<.145?.0238:.0218,.0022,{n,sides:w.detail(6,5,4),...quiet})
    w.rig='stopper'
    // Ground plug and a faceted spire. Its frame starts at the lip.
    spun(w,'plug','window',glass,[[0,-.0270],[.0118,-.0265],[.0132,-.004],[.0140,.0015],[.0105,.0045]],{n:w.detail(28,16,10),...quiet})
    const top=[[.0105,.0045],[.0095,.0075],[.0165,.0140],[.0230,.0250],[.0205,.0400],[.0120,.0545],[0,.0600]],k=w.detail(8,8,6)
    w.skin('spire','window',glass,k*2-1,top.length-1,(_,v,i,j)=>{const a=((i>>1)+(i&1))/k*TAU,[r,y]=top[j];return [r*sin(a),y,r*cos(a),i*.05,v,i&1?.92:1.06]},{...quiet})
    w.rig='fixed'
  },
  flowerVase(w,b,m) {
    const n=w.detail(52,28,15),china=tone(w,1,[0xdfe5e2,0x35506a,0xefe6d2]),dark=china>>16<0x60,band0=dark?0xd9c07a:tone(w,2,[0x46668a,0x8c4a44]),H=m.mouth
    const shape=flow([[.0340,0],[.0385,.003],[.0350,.012],[.0420,.030],[.0530,.062],[.0500,.096],[.0320,.130],[.0235,.150],[.0270,.170],[.0350,H]],w.detail(38,20,11))
    spun(w,'vase','china',china,[[0,.0035],[.030,.0035],[.032,0],...shape],{n,...glaze})
    spun(w,'vase.in','china',china,[...flow([[.0215,.140],[.0250,.168],[.0350,H]],8).reverse()].map(([r,y],i)=>[r-.0022*(i>0),y]),{n,...glaze,light:(u,r,y)=>mix(.4,.95,smooth(.14,H,y))})
    for (const y of [.1475,.1530,.0125]) ring(w,'line.'+y,'paint',band0,[0,y,0],y<.02?.0352:.0240,.0011,{n,sides:4,...quiet})
    if (w.lod!=='far') for (let i=0;i<w.detail(6,6,0);i++) { // Painted sprigs round the belly.
      const P=(a,y)=>{const q=shape.findIndex(p=>p[1]>=y),r=shape[q][0]+.0007,g=(i+a)/6*TAU;return [r*sin(g),y,r*cos(g)]}
      wire(w,'sprig.'+i,'paint',band0,[P(-.18,.040),P(.05,.062),P(-.05,.084)],.0009,{steps:w.detail(12,7,4),n:4,...quiet})
      for (const [k,[a,y]] of [[.22,.058],[-.20,.066],[.13,.078],[-.04,.088]].entries()) pad(w,'sprig.leaf.'+i+'.'+k,'paint',band0,P(a,y),[.0042,.0030,.0042],{edge:1,n:w.detail(8,6,4),...quiet})
    }
    // Roses, daisies and leaves on bent stems.
    const kinds=w.detail(13,12,10),rose=tone(w,4,[0xb84a52,0xe3b6a4,0xd9a03e,0xefe6d6]),leaf=[0x3f5f36,0x4c6d3c,0x375231]
    for (let j=0;j<kinds;j++) { // Outer blooms first, so every level keeps the outline.
      const i=j?13-j:0,g=i*2.399+.3,t=i===0?0:.35+.65*sqrt(i/12),R=.102*t,top=[R*sin(g),mix(.372,.262,t**1.7)+.010*(rnd(w.seed,i+9)-.5),R*cos(g)],tilt=t*1.0
      wire(w,'stem.'+i,'cloth',leaf[i%3],[[.012*sin(g+2.5),.120,.012*cos(g+2.5)],[.018*t*sin(g),H,.018*t*cos(g)],[R*.72*sin(g),mix(H,top[1],.62),R*.72*cos(g)],[top[0]-.006*sin(g)*t,top[1]-.006,top[2]-.006*cos(g)*t]],.0017,{steps:w.detail(16,9,5),n:w.detail(6,5,3),...quiet})
      const daisy=i%3===2
      placed(w,top,[0,g,0],()=>placed(w,[0,0,0],[tilt,0,0],()=>{
        if (daisy) {
          const k=w.detail(17,11,1),r=.024
          if (w.lod==='far') w.skin('daisy.'+i,'cloth',0xeee7d6,10,1,(u,v)=>[r*v*sin(u*TAU),.003*v,r*v*cos(u*TAU),u,v,1],{seam:true,centre:true,...quiet})
          else for (let p=0;p<k;p++) {const a=p/k*TAU;sheet(w,'petal.'+i+'.'+p,0xeee7d6,2,3,(u,v)=>{const q=mix(.005,r,v),s=(u-.5)*.0085*sin(PI*(.22+.70*v));return [q*sin(a)+s*cos(a),.0015+.004*v*(1-v)*4-.0025*v+.0005*(p%2),q*cos(a)-s*sin(a)]},{size:[.02,.05],...quiet})}
          pad(w,'eye.'+i,'cloth',0xd6a02f,[0,.0030,0],[.0062,.0040,.0062],{edge:1,n:w.detail(12,8,5),...quiet})
        } else {
          const s=.9+.35*rnd(w.seed,i+30),c=i%2?tone(w,20+i,[rose,0xe6cbb8]):rose
          if (w.lod==='far') pad(w,'rose.'+i,'cloth',c,[0,.006,0],[.021*s,.015*s,.021*s],{edge:1,n:9,...quiet})
          else for (let k=0;k<6;k++) { // Whorls of petals open wider outwards.
            const r0=(.0045+.0029*k)*s,h=(.0225-.0014*k)*s,lob=3+k%3
            w.skin('rose.'+i+'.'+k,'cloth',c,w.detail(24,14,8),w.detail(4,3,2),(u,v)=>{const a=u*TAU+k*1.1,wave=.5+.5*cos(lob*a),r=r0*(.35+.75*sin(PI/2*Math.min(1,v*1.3))+.22*v**4*(k/4))*(1+.10*(wave-.5)*v);return [r*sin(a),-.004+h*v*(1-.26*wave*v)-.0030*(k/4)*v**5,r*cos(a),u,v,(.62+.075*k)*(.55+.50*v)+.05*wave]},{seam:true,...quiet})
          }
          if (w.lod==='near') for (let k=0;k<5;k++) {const a=k/5*TAU;sheet(w,'sepal.'+i+'.'+k,leaf[1],2,3,(u,v)=>{const q=.003+.015*v,f=(u-.5)*.006*(1-v);return [q*sin(a)+f*cos(a),-.006-.004*v*v,q*cos(a)-f*sin(a)]},{size:[.02,.03],...quiet})}
        }
      }))
    }
    for (let i=0;i<w.detail(16,11,7);i++) {
      const g=i<4?i*PI/2+.6:i*2.05+1,e=i<4?1.0:.35+.65*rnd(w.seed,i+60),L=i<4?.074:.048+.016*rnd(w.seed,i+80),base=[.024*sin(g),H+.012+.050*rnd(w.seed,i+100),.024*cos(g)]
      sheet(w,'leaf.'+i,leaf[i%3],w.detail(4,2,2),w.detail(8,5,3),(u,v)=>{const q=2*u-1,W=.0165*sin(PI*v**.8)*q,r=L*v*1.15,y=L*(v*cos(e)*1.2-.75*v*v*e);return [base[0]+r*sin(g)*sin(e+.3)+W*cos(g),base[1]+y+.005*abs(q)*sin(PI*v),base[2]+r*cos(g)*sin(e+.3)-W*sin(g)]},{size:[.04,.07],light:u=>.82+.25*abs(2*u-1),...quiet})
    }
  },
  teaService(w,b,m) {
    const china=0xf1ecde,line=tone(w,1,[0x2f4670,0x8a3a3a,0x3c5c48]),gold=0xc7a24e,n=w.detail(48,26,14),fine=k=>w.detail(k,Math.ceil(k*.55),Math.ceil(k*.3))
    if (m.tray) {
      loft(w,'tray','wood',tone(w,12,[0x704327,0x563925]),[[0,.208,.193,.033],[.005,.217,.199,.04],[.028,.217,.199,.04],[.029,.212,.194,.039],[.008,.208,.19,.035]])
      for (const s of signs) wire(w,'ear.'+s,'brass',gold,[[s*.213,.017,-.064],[s*.246,.036,-.055],[s*.253,.04,0],[s*.246,.036,.055],[s*.213,.017,.064]],.005,polished)
    }
    const at=([x,y,z],draw)=>placed(w,[x,y+(m.tray?.008:0),z],[0,0,0],draw)
    const bands=(id,list)=>{for (const [i,[r,y,t,g]] of list.entries()) ring(w,id+'.line.'+i,g?'brass':'paint',g?gold:line,[0,y,0],r,t,{n,sides:4,...quiet})}
    const wreath=(id,r,y,count)=>{if (w.lod==='far') return;for (let i=0;i<count;i++) for (const q of w.lod==='near'?[-1,1]:[1]) {const a=(i+.25*q)/count*TAU;placed(w,[(r)*sin(a),y+.0022*q,r*cos(a)],[0,a,q*.7],()=>pad(w,id+'.leaf.'+i+'.'+q,'paint',line,[0,0,0],[.0040,.0016,.0007],{edge:1,n:w.detail(7,5,4),...quiet}))}}
    at(m.pot,()=>{
      const T=m.top,body=flow([[.0330,.0012],[.0350,.005],[.0330,.010],[.0480,.024],[.0600,.050],[.0560,.078],[.0400,.098],[.0345,.104],[.0355,T-.002]],fine(38))
      spun(w,'pot','china',china,[[0,.003],[.030,.003],[.032,0],...body,[.0340,T],[.0322,T-.004]],{n,...glaze})
      spun(w,'pot.in','china',china,[[.0322,T-.004],[.0330,.098],[.050,.075],[.050,.050],[0,.050]],{n,...glaze,light:(u,r,y)=>mix(.35,.9,smooth(.05,T,y))})
      bands('pot',[[.0348,.0050,.0008,1],[.0352,.1040,.0008,0],[.0362,T-.0022,.0009,1]]);wreath('pot',.0606,.056,fine(18))
      w.sweep('pot.spout','china',china,curve([[.046,.036,0],[.064,.042,0],[.077,.062,0],[.086,.086,0],[.0985,.1005,0]],fine(24)),t=>[mix(.0135,.0050,t**.8),mix(.0100,.0046,t**.8)],{normal:[0,1,0],n:w.detail(18,11,7),...glaze})
      wire(w,'pot.handle','china',china,[[-.048,.084,0],[-.066,.096,0],[-.086,.090,0],[-.090,.066,0],[-.078,.042,0],[-.058,.034,0]],t=>[.0042,.0058],{normal:[0,0,1],steps:fine(26),n:w.detail(11,8,5),...glaze})
    })
    w.rig='lid'
    spun(w,'lid','china',china,[[.0290,-.0080],[.0305,-.0020],[.0345,-.0010],[.0350,.0008],[.0300,.0060],[.0180,.0125],[.0070,.0150],[.0050,.0170],[.0075,.0210],[.0072,.0255],[.0035,.0285],[0,.0290]],{n,...glaze})
    spun(w,'lid.in','china',china,[[0,.0100],[.018,.0080],[.0275,.0010],[.0290,-.0080]],{n,...glaze,light:()=>.7})
    for (const [r,y,g] of [[.0302,.0061,0],[.0075,.0232,1]]) ring(w,'lid.line.'+r,g?'brass':'paint',g?gold:line,[0,y,0],r,.0007,{n,sides:4,...quiet})
    w.rig='fixed'
    at(m.jug,()=>{
      // The lip of the jug is drawn out towards -X.
      const rows=[[0,.002],[.017,.002],[.0185,0],[.0205,.004],[.0190,.008],[.0290,.024],[.0290,.038],[.0215,.056],[.0240,.070],[.0232,.0705],[.0205,.056],[.0270,.036],[.0250,.022],[0,.014]]
      w.skin('jug','china',china,n,rows.length-1,(u,v,i,j)=>{const [r,y]=rows[j],a=u*TAU,k=smooth(.050,.070,y)*exp(-(((abs(a-PI*1.5))/.42)**2));return [(r+.012*k)*sin(a),y+.006*k,(r-.004*k)*cos(a),u,v,1]},{seam:true,...glaze})
      wire(w,'jug.handle','china',china,[[.0205,.060,0],[.034,.066,0],[.042,.052,0],[.037,.034,0],[.0275,.027,0]],[.0030,.0042],{normal:[0,0,1],steps:fine(20),n:w.detail(9,6,5),...glaze})
      spun(w,'milk','enamel',0xf6f1e4,[[.0218,.050],[0,.050]],{n:w.detail(26,15,9),...quiet})
      bands('jug',[[.0207,.0040,.0006,1]]);wreath('jug',.0292,.031,fine(11))
    })
    at(m.sugar,()=>{
      spun(w,'sugar','china',china,[[0,.002],[.022,.002],[.0235,0],[.0255,.004],[.0235,.008],[.0330,.022],[.0355,.040],[.0310,.052],[.0318,.055],[.0300,.0555],[.0285,.052],[.0325,.040],[.0300,.024],[0,.018]],{n,...glaze})
      bands('sugar',[[.0257,.0040,.0006,1],[.0318,.0548,.0007,1]]);wreath('sugar',.0352,.033,fine(12))
      for (let i=0;i<w.detail(14,10,5);i++) {const a=i*2.4,r=.021*sqrt(i/14),s=.0050;placed(w,[r*sin(a),.047+.006*(1-r/.021)+.003*rnd(w.seed,i),r*cos(a)],[rnd(w.seed,i+5)*.7,i,.4*rnd(w.seed,i+8)],()=>b_block(w,'lump.'+i,0xf7f4ea,[s,s*.8,s*.9],'clay'))}
    })
    ;[m.left,m.right].forEach((c,q)=>at(c,()=>{
      const k='.'+q,y0=.0052
      spun(w,'saucer'+k,'china',china,[[0,.0030],[.034,.0030],[.0355,0],[.038,.0006],[.046,.0060],[.0690,.0135],[.0702,.0145],[.0690,.0155],[.046,.0085],[.030,.0062],[.024,.0050],[0,y0]],{n,...glaze})
      bands('saucer'+k,[[.0692,.0157,.0007,1],[.0560,.0118,.0005,0]])
      spun(w,'cup'+k,'china',china,[[0,y0+.002],[.018,y0+.002],[.0190,y0],[.0205,y0+.003],[.0195,y0+.006],[.0290,y0+.016],[.0360,y0+.034],[.0405,y0+.050],[.0402,y0+.0512],[.0390,y0+.050],[.0345,y0+.034],[.0275,y0+.0175],[0,y0+.010]],{n,...glaze})
      spun(w,'tea'+k,'china',0x6a3414,[[.0355,y0+.038],[0,y0+.038]],{n,...quiet})
      bands('cup'+k,[[.0404,y0+.0500,.0007,1],[.0383,y0+.0425,.0005,0]]);wreath('cup'+k,.0374,y0+.036,fine(15))
      wire(w,'cup.handle'+k,'china',china,[[.0375,y0+.042,0],[.050,y0+.0455,0],[.0565,y0+.035,0],[.050,y0+.022,0],[.0325,y0+.022,0]],[.0022,.0034],{normal:[0,0,1],steps:fine(20),n:w.detail(9,6,5),...glaze})
      placed(w,[.012,.0,.052],[0,1.35+q*.5,0],()=>{ // Teaspoon on the saucer.
        pad(w,'spoon.bowl'+k,'brass',silver,[-.028,.0150,0],[.0125,.0022,.0085],{edge:1,n:w.detail(16,10,6),...polished})
        wire(w,'spoon'+k,'brass',silver,[[-.017,.0156,0],[-.004,.0185,0],[.030,.0195,0],[.058,.0185,0]],t=>[.0009,mix(.0014,.0036,t**2)],{normal:[0,1,0],steps:w.detail(14,8,5),n:w.detail(7,5,4),...polished})
      })
    }))
  },
}
/** Small sharp-edged block centred on the frame. */
function b_block(w,id,color,[x,y,z],name='steel') {
  loft(w,id,name,color,[[-y,x,z,0],[y,x,z,0]],{k:1,...quiet})
}
export function emit(b,plan) {
  emitters[plan.kind](dressed(b),b,plan.measures)
}
