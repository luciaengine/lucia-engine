import { Color } from 'three'
import { signs } from '../geometry.js'
import { TAU, mix, path, limit, smooth, rnd, noise, curve, sheetThickness } from '../skin.js'
import { tone, block, sheet } from '../craft.js'
import { arc, flow, dressed, spun, loft, slab, pad, band, quads, lettering, measure, setText, script, rod, wire, ring, placed } from '../still.js'
import { page, position, cards } from './pastime-plans.js'

const {sin,cos,abs,PI,hypot,exp,sqrt}=Math,brass=0xb8934e,gilt=0xc79c45,ink=0x24262a,paper=0xeadfc5
const bindings=[0x6e2a26,0x2f4a3c,0x26364f,0x5a3d26,0x7c6a3e,0x3c2a34,0x8a5530]
const quiet={wear:0,dirt:0},worn={wear:.3,dirt:.1}

/** One cloth-bound volume lying flat, spine at -X, bottom at y0. Returns its upper face. */
function volume(w,id,[X,H,Z],y0,key,{gild=false}={}) {
  const c=tone(w,key,bindings),t=.0028,r=.0035,x=X/2,z=Z/2,inset=.0032,p=tone(w,key+1,[0xe4d6b6,0xd9c9a4,0xede3ca])
  // Rounded back, french groove and two boards in one closed section.
  const back=arc(-x+H*.30,y0+H/2,H*.5,PI*1.5,PI*.5,w.detail(8,5,2)).map(([a,b])=>[-x+(a+x)*.62,b])
  const outer=[[x,y0],[-x+.012,y0],[-x+.009,y0+.0008],...back,[-x+.009,y0+H-.0008],[-x+.012,y0+H],[x,y0+H]]
  const inner=[[x,y0+t],[-x+.012,y0+t],...arc(-x+H*.32+.002,y0+H/2,H*.5-t,PI*1.5,PI*.5,w.detail(8,5,2)).map(([a,b])=>[-x+t+(a+x-.002)*.62,b]),[-x+.012,y0+H-t],[x,y0+H-t]]
  // The case and its text block are extruded along Z with closed ends.
  const n=outer.length-1
  w.skin(id+'.case','cloth',c,n,1,(_,v,i)=>[...outer[i],mix(-z,z,v),i*.05,v*Z/.28,1],{reverse:true,...worn})
  w.skin(id+'.case.in','cloth',c,inner.length-1,1,(_,v,i)=>[...inner[i],mix(-z,z,v),i*.05,v*Z/.28,.7],{reverse:false,...quiet})
  const m=Math.min(outer.length,inner.length)
  for (const s of signs) w.skin(id+'.case.edge.'+s,'cloth',c,m-1,1,(u,v,i)=>{
    const a=outer[Math.round(i*(outer.length-1)/(m-1))],b=inner[Math.round(i*(inner.length-1)/(m-1))]
    return [mix(a[0],b[0],v),mix(a[1],b[1],v),s*z,u,v,.8]
  },{reverse:s>0,...worn})
  for (const s of signs) b_edge(w,id+'.fore.'+s,c,x,[s>0?y0+H-t:y0,s>0?y0+H:y0+t],z)
  const px=x-inset,by=[y0+t,y0+H-t],pc=gild?gilt:p
  // Page edges with a hollow fore-edge. Leaves show as fine light and dark lines.
  const rows=w.detail(18,8,3),leaf=(j,k)=>.90+.16*(rnd(w.seed,key*37+j)-.5)-(k?.04:0)
  w.skin(id+'.leaves.fore',gild?'brass':'paper',pc,1,rows,(u,v,i,j)=>[px-.0035*sin(PI*v),mix(...by,v),mix(z-inset,-z+inset,u),u*Z/.28,v*.05,leaf(j)],{...quiet})
  for (const s of signs) w.skin(id+'.leaves.'+s,'paper',p,w.detail(8,4,1),rows,(u,v,i,j)=>{
    const a=-x+.004+.0045*(1-(2*v-1)**2)*-1+.004,b=px-.0035*sin(PI*v)
    return [mix(a,b,u),mix(...by,v),s*(z-inset),u*.4,v*.05,leaf(j,1)]
  },{reverse:s<0,...quiet})
  if (w.lod==='far') return
  // Blind and gilt lines on the spine, a title panel in letters.
  const sx=v=>{const q=arc(-x+H*.30,y0+H/2,H*.5,PI*1.5,PI*.5,12).map(([a,b])=>[-x+(a+x)*.62,b]),i=Math.min(11,Math.floor(v*12)),f=v*12-i;return [mix(q[i][0],q[i+1][0],f)-.0005,mix(q[i][1],q[i+1][1],f)]}
  const strip=(z0,z1)=>path(5,k=>k).slice(0,-1).map(k=>{const a=sx(.12+.76*k),b=sx(.12+.76*(k+.2));return [[...a,z0],[...a,z1],[...b,z1],[...b,z0]]})
  quads(w,id+'.gilt','brass',gilt,[.90,.86,.42,.38,-.80,-.86].flatMap(f=>strip(f*z,f*z+.0011)))
  if (w.lod==='near') {
    const words=['ESSAYS','POEMS','TRAVELS','LETTERS','VOYAGES','TALES','ATLAS'][Math.floor(rnd(w.seed,key+3)*7)]
    quads(w,id+'.title','brass',gilt,lettering(words,Math.min(.0085,H*.30,.36*z/measure(words,1)),{map:(a,b)=>[...sx(limit(.5-.15+b/H)),a+z*.62],split:3,weight:.15}))
    const f=.010,y=y0+H+.0002,g=.0008,q=(a,b,c,d)=>[[a,y,d],[c,y,d],[c,y,b],[a,y,b]]
    quads(w,id+'.frame','cloth',0x15100c,[q(-x+.018,-z+f,x-f,-z+f+g),q(-x+.018,z-f-g,x-f,z-f),q(-x+.018,-z+f,-x+.018+g,z-f),q(x-f-g,-z+f,x-f,z-f)],{light:()=>1})
  }
}
function b_edge(w,id,c,x,[a,b],z) {
  w.skin(id,'cloth',c,1,1,(u,v)=>[x,mix(a,b,v),mix(z,-z,u),u,v,.85],worn)
}

/** Newsprint for one page. map(x,y) with x to the right and y down from the head, both in metres. */
function newsprint(w,id,[W,H],map,key,front) {
  if (w.lod==='far') return
  const near=w.lod==='near',list=[],m=.014,cols=5,g=.006,cw=(W-2*m-(cols-1)*g)/cols
  const rule=(x,y,x1,y1)=>list.push([map(x,y1),map(x1,y1),map(x1,y),map(x,y)].map((p,i,l)=>p))
  let head=.012
  if (front) {
    quads(w,id+'.masthead','paper',ink,lettering('MORNING NEWS',Math.min(.026,W*.082),{map:(x,y)=>map(W/2+x,.043-y),weight:.17}))
    rule(m,.050,W-m,.0508);rule(m,.0565,W-m,.0573)
    if (near) quads(w,id+'.dateline','paper',ink,[...lettering('LATE EDITION',.0032,{map:(x,y)=>map(W/2+x,.0552-y)}),...lettering('PRICE ONE PENNY',.0028,{map:(x,y)=>map(W-m-.028+x,.0552-y)})])
    head=.066
  }
  const lead=near?.0033:.0066
  for (let c=0;c<cols;c++) {
    const x=m+c*(cw+g)
    if (c) rule(x-g/2-.0002,head,x-g/2+.0002,H-m)
    let y=head,k=0
    while (y<H-m-.02) {
      const f=rnd(w.seed,key*71+c*17+k),h=Math.min(H-m-y,.035+.075*f)
      if (f>.86&&k) { // a small framed notice
        const a=.0008
        rule(x,y,x+cw,y+a);rule(x,y+h-a-.004,x+cw,y+h-.004);rule(x,y,x+a,y+h-.004);rule(x+cw-a,y,x+cw,y+h-.004)
        if (near) list.push(...lettering(['TO LET','SOAP','TEA','WANTED','FURS'][Math.floor(rnd(w.seed,key+c*3+k)*5)],.007,{map:(p,q)=>map(x+cw/2+p,y+h*.42-q),weight:.2}))
        else rule(x+cw*.2,y+h*.3,x+cw*.8,y+h*.42)
      } else {
        rule(x+cw*.08,y,x+cw*(.8+.15*f),y+.0026);rule(x+cw*.16,y+.0044,x+cw*.75,y+.0062)
        list.push(...setText(w,key*19+c*7+k,[cw,h-.014],lead,(a,b)=>map(x+a,y+.0098-b),{ink:near?.36:.30,indent:6}))
      }
      y+=h;k++
    }
  }
  quads(w,id+'.print','paper',0x4c4a45,list)
}

const pip={
  diamond:[[0,1],[-.7,0],[0,-1],[.7,0]],
  heart:[[0,-1],...arc(.40,.36,.44,-.45,PI*.93,5),...arc(-.40,.36,.44,.07*PI,PI+.45,5)],
  spade:[[0,1],...arc(-.38,-.22,.42,2.6,PI*1.85,5),[-.08,-.45],[-.3,-1],[.3,-1],[.08,-.45],...arc(.38,-.22,.42,PI*1.15,PI*2+.54,5)],
}
const cover=(shape,x,y,s,flip,map)=>{
  const c=map(x,y),k=flip?-1:1
  return shape.map((p,i)=>{const q=shape[(i+1)%shape.length],mid=[(p[0]+q[0])/2,(p[1]+q[1])/2];return [c,map(x+k*p[0]*s,y+k*p[1]*s),map(x+k*mid[0]*s,y+k*mid[1]*s),map(x+k*q[0]*s,y+k*q[1]*s)]})
}
const layouts={A:[[0,0]],5:[[-1,2],[1,2],[0,0],[-1,-2],[1,-2]],7:[[-1,2],[1,2],[-1,0],[1,0],[0,1],[-1,-2],[1,-2]],
  9:[[-1,3],[1,3],[-1,1],[1,1],[0,0],[-1,-1],[1,-1],[-1,-3],[1,-3]],10:[[-1,3],[1,3],[0,2],[-1,1],[1,1],[-1,-1],[1,-1],[0,-2],[-1,-3],[1,-3]]}
function face(w,id,suit,rank,red,map) {
  if (w.lod==='far') return
  const s=pip[suit],list=[],color=red?0xa8262a:0x1d1d20
  for (const f of [0,1]) {
    const q=(x,y)=>f?map(-x,-y):map(x,y)
    if (w.lod==='near') list.push(...lettering(rank,.0072,{map:(a,b)=>q(-.0258+a,.0335+b),weight:.18}))
    list.push(...cover(s,-.0258,.0292,.0027,false,q))
  }
  const rows=layouts[rank]??[[0,1],[0,-1]]
  for (const [x,y] of rows) list.push(...cover(s,x*.0115,y*.0098,rank==='A'?.0105:.0050,y<0,map))
  // Every printed mark faces out of the card, including mirrored strokes.
  const print=(key,tint,marks)=>quads(w,key,'paper',tint,marks,{normal:[0,1,0]})
  print(id,color,list)
  if (!layouts[rank]) { // Court cards: a mirrored crowned bust in flat colour
    const tint=[0xb0332e,0xc79c45,0x2f4a78,0x24242a],part=[[],[],[],[]]
    for (const f of [1,-1]) {
      const q=(x,y)=>map(f*x,f*y),poly=(i,pts)=>part[i].push(...cover(pts.map(([x,y])=>[x,y]),0,0,1,false,(x,y)=>q(x*.001,y*.001+.0135)))
      poly(0,[[-15,-13],[15,-13],[11,1],[5,4],[-5,4],[-11,1]]);poly(2,[[-4,-13],[4,-13],[2.5,3],[-2.5,3]])
      poly(1,[[-6,13],[6,13],[8,20],[3,16.5],[0,21],[-3,16.5],[-8,20]]);poly(3,[[-6.5,13],[-6.5,4],[-3,5],[-3,13]]);poly(3,[[6.5,13],[3,13],[3,5],[6.5,4]])
    }
    part.forEach((l,i)=>print(id+'.court.'+i,tint[i],l))
    print(id+'.court.face',0xe8c9a4,[1,-1].flatMap(f=>cover(arc(0,0,.0042,0,TAU*.92,9),0,f*.0222,1,false,(x,y)=>map(x,y))).map(q=>q.map(([x,y,z])=>[x,y+.00004,z])))
  }
}

/** Turned chess man on its base. kind is one of K Q R B N P. */
const profiles={
  P:[[.0125,0],[.0130,.002],[.0125,.005],[.0095,.008],[.0062,.013],[.0046,.020],[.0070,.0235],[.0046,.0255],[.0068,.030],[.0066,.034],[.0045,.0375],[0,.0385]],
  R:[[.0150,0],[.0156,.002],[.0150,.006],[.0115,.010],[.0082,.016],[.0076,.030],[.0110,.0335],[.0110,.0430],[.0078,.0430],[.0078,.0395],[0,.0395]],
  B:[[.0145,0],[.0150,.002],[.0145,.006],[.0105,.010],[.0066,.017],[.0050,.032],[.0092,.0355],[.0052,.0380],[.0080,.0450],[.0068,.0515],[.0024,.0565],[.0032,.0585],[.0020,.0615],[0,.0620]],
  Q:[[.0165,0],[.0172,.002],[.0165,.007],[.0120,.0115],[.0078,.020],[.0056,.042],[.0104,.0455],[.0060,.0480],[.0068,.056],[.0104,.0665],[.0080,.0670],[.0030,.0690],[.0038,.0720],[0,.0745]],
  K:[[.0170,0],[.0178,.002],[.0170,.007],[.0124,.012],[.0084,.021],[.0062,.045],[.0110,.0490],[.0064,.0515],[.0074,.060],[.0106,.0700],[.0070,.0735],[0,.0745]],
}
function man(w,id,k,[x,y,z],color,turn) {
  const n=w.detail(36,16,8),o={wear:.15,dirt:.08},at=[x,y,z]
  if (w.lod!=='far') {
    const r=profiles[k==='N'?'R':k][0][0]
    spun(w,id+'.felt','cloth',0x284737,[[0,0],[r-.0003,0],[r,.00035]],{at,n,...quiet})
  }
  if (k==='N') {
    spun(w,id,'wood',color,[[.015,w.lod==='far'?0:.00035],...profiles.R.slice(1,4),[.0085,.0135],[0,.0145]],{at,n,...o})
    // Horse: neck and head as one bent sweep with ears and a cut mane.
    placed(w,at,[0,turn,0],()=>{
      w.sweep(id+'.neck','wood',color,curve([[-.001,.010,0],[-.0045,.022,0],[-.0030,.034,0],[.0025,.0400,0],[.0085,.0375,0],[.0135,.0315,0]],w.detail(14,8,4)),t=>[mix(.0098,.0036,t**.8)+.0018*exp(-(((t-.62)/.13)**2)),mix(.0072,.0030,t**1.1)],{normal:[1,0,0],n:w.detail(12,8,5),...o})
      if (w.lod!=='far') for (const s of signs) w.sweep(id+'.ear.'+s,'wood',color,[[-.001,.0400,s*.0024],[-.0022,.0445,s*.0030],[-.0030,.0480,s*.0026]],t=>.0020*(1-t*.8),{n:4,...o})
      if (w.lod==='near') for (let i=0;i<6;i++) {
        const t=i/5
        w.sweep(id+'.mane.'+i,'wood',color,[[-.007+.010*t*t,.0185+.0205*t,0],
          [-.015+.009*t*t,.017+.024*t,0]],[.0012,.0022],{n:6,...o})
      }
    })
    return
  }
  const profile=profiles[k],base=profile[0][0]
  const body=w.lod==='far'?profile.filter((_,i,l)=>i%2===0||i===l.length-1):
    [[base,.00035],...profile.slice(1)]
  if (w.lod==='near'&&k==='P') body.splice(-4,4,...flow(profile.slice(-4),10))
  spun(w,id,'wood',color,body,{at,n,...o})
  if (k==='K') {w.sweep(id+'.cross','wood',color,[[x,y+.073,z],[x,y+.0845,z]],[.0016,.0012],{n:w.detail(5,4,3),...o});w.sweep(id+'.cross.arm','wood',color,[[x-.0042,y+.0800,z],[x+.0042,y+.0800,z]],[.0016,.0012],{n:w.detail(5,4,3),...o})}
  if (w.lod==='far') return
  if (k==='R') for (let i=0;i<4;i++) {const a=(i+.5)*PI/2;pad(w,id+'.merlon.'+i,'wood',color,[x+.0094*cos(a),y+.0440,z+.0094*sin(a)],[.0030,.0026,.0030],{edge:.3,n:6,...o})}
  if (k==='Q'&&w.lod==='near') for (let i=0;i<8;i++) {const a=i/8*TAU;pad(w,id+'.point.'+i,'wood',color,[x+.0098*cos(a),y+.0672,z+.0098*sin(a)],[.0016,.0016,.0016],{edge:1,n:5,...o})}
}

/** Half width of a violin body, s from the tail (0) to the neck (1). */
const waist=curve([[.17,.1032,0],[.20,.1035,0],[.30,.094,0],[.385,.0755,0],[.47,.0575,0],[.55,.0555,0],[.625,.0655,0],[.72,.0815,0],[.79,.0840,0],[.82,.0838,0]],120)
const round=(t,W)=>W*(1-limit(t)**2.5)**(1/2.2)
export const bout=s=>{if (s<.19) return round((.19-s)/.19,.1035);if (s>.80) return round((s-.80)/.20,.0839);let i=waist.findIndex(p=>p[0]>=s);if (i<1) i=i<0?waist.length-1:1;const a=waist[i-1],b=waist[i];return Math.max(0,mix(a[1],b[1],limit((s-a[0])/(b[0]-a[0]||1))))}
// A section of a sound hole gives x and both edges across the belly,
// in millimetres. The eyes, wings and bridge notches share the same cut.
const soundHole=[
  [-166,41,41],[-165.5,39,43],[-164,37.4,44.6],[-162,36.8,45.2],[-160,37.2,45.1],[-158.5,38.7,44.5],
  [-157.5,41,44.4],[-156,44,46],[-154,46.4,48],[-151,47.9,49.5],[-148,47.8,50.2],
  [-144,46.1,50.4],[-140,42.9,49],[-136,40.2,46.6],[-130,37.9,43.5],[-121,35.8,40.5],
  [-118,35.2,40],[-117,32,39.8],[-116,35,39.5],[-115,34.8,42.9],[-114,34.6,39],
  [-107,33.2,37.8],[-101,30.8,36.5],[-96,27.7,34.6],[-92,24.3,30.7],[-88,22.7,26.8],
  [-85,22.3,24.5],[-82,22.9,24.3],[-80,24.5,25.8],[-79,25,28.5],[-78,24.7,30.2],
  [-76,24.5,31.2],[-74,25,30.8],[-72.8,26.4,29.4],[-72.5,27.9,27.9]
]
const corner=s=>.0085*(exp(-(((s-.372)/.016)**2))+exp(-(((s-.632)/.015)**2)))

// The curved belly is split at the two apertures. All three patches,
// their cut edges and the inlaid outline use the same section stations.
function fiddle(w,m) {
  const L=m.body,x0=-.297,skin=tone(w,1,[0x8a4a1e,0x9c5a24,0x743a1a]),y0=.014,rib=.030,o={wear:.2,dirt:.08}
  const inset=.0056,overhang=.0022
  const slit=soundHole.map(([x,a,b])=>{
    const spread=.0042*smooth(-163,-127,x)*smooth(-74,-105,x)
    return {s:(x*.001-x0-inset)/(L-2*inset),a:a*.001+spread,b:b*.001+spread}
  })
  const regular=path(w.detail(104,38,18),t=>({s:.5-.5*cos(PI*t)}))
  const rows=w.lod==='far'?regular:[
    ...regular.filter(r=>r.s<slit[0].s),...slit,...regular.filter(r=>r.s>slit.at(-1).s)
  ]
  const n=rows.length-1,span=s=>bout(s)+corner(s)
  const arch=(q,s)=>.0112*(1-abs(q)**2.3)*(.55+.45*sin(PI*limit(s*1.02)))**.8*smooth(0,.04,Math.min(s,1-s))
  const edge=(s,border)=>[x0+L*s+border*(smooth(.96,1,s)-smooth(.04,0,s)),s===0||s===1?0:span(s)+border]
  const at=(s,z)=>{
    const [x,width]=edge(s,overhang),q=width?z/(width*.937):0
    return [x+inset*(1-2*s),y0+rib+.0043+arch(q,s),z]
  }
  const belly=(u,i,side)=>{
    const {s,a,b}=rows[i],W=.937*edge(s,overhang)[1]
    const z=side?side*mix(b??.63*W,W,u):(2*u-1)*(a??.63*W)
    const q=W?z/W:0
    return [...at(s,z),s*L/.28,z/.28,.83+.21*sqrt(Math.max(0,1-q*q))+.035*sin(z*900+3*sin(s*9))]
  }
  w.skin('top','wood',skin,w.detail(20,8,4),n,(u,_,i,j)=>belly(u,j,0),{poles:true,...o})
  w.skin('back','wood',skin,w.detail(20,10,4),n,(u,_,i,j)=>{
    const {s}=rows[j],[x,W]=edge(s,overhang),q=2*u-1
    return [x,y0-.0028-arch(q,s)*.973,q*W,s*L/.28,q*W/.28,1]
  },{reverse:true,poles:true,...o})
  if (w.lod!=='far') {
    // The inside of the arched maple back is visible through the eyes.
    // It joins the inner rim above the plush, even with the case shut.
    w.skin('back.inside','wood',0x351b0e,w.detail(16,8,4),n,(u,_,i,j)=>{
      const {s}=rows[j],[x,W]=edge(s,0),q=2*u-1
      return [x,y0-arch(q,s)*.93,q*W,s*L/.28,q*W/.28,.54]
    },{poles:true,...quiet})
  }
  for (const side of signs) {
    w.skin('top.wing.'+side,'wood',skin,w.detail(7,4,2),n,(u,_,i,j)=>belly(u,j,side),{reverse:side<0,poles:true,...o})
    if (w.lod!=='far') {
      const cut=[...slit.map(({s,a})=>at(s,a*side)),...slit.slice(0,-1).reverse().map(({s,b})=>at(s,b*side))]
      w.skin('f.'+side,'wood',0x2a1209,cut.length-1,1,(u,v,i)=>{
        const [x,y,z]=cut[i]
        return [x,y-.0035*v,z,u,.012*v,.65]
      },{seam:true,reverse:side>0,...quiet})
    }
    // A maple sliver between two strips of dark wood. The inlay is
    // part of the arch, with no printed line hovering over a curve.
    const ebony=new Color(0x28150f),pale=new Color(0xe4b877),edgeWood=new Color(skin)
    const trims=w.lod==='far'?[[0,1,edgeWood]]:[
      [0,.45,edgeWood],[.45,.56,ebony],[.56,.68,pale],[.68,.79,ebony],[.79,1,edgeWood]
    ]
    w.skin('purfling.'+side,'wood',skin,2*trims.length-1,n,(u,_,i,j)=>{
      const {s}=rows[j],[x,W]=edge(s,overhang),strip=trims[i>>1],d=strip[i%2]
      return [x+inset*(1-2*s)*d,y0+rib+.0032+.0011*d,side*W*(1-.063*d),s*L/.28,d*.02,1,0,strip[2]]
    },{reverse:side>0,...quiet})
    const strip=[[y0-.0028,overhang,.75],[y0,overhang,.75],[y0,0,.8],[y0,0,1],[y0+rib,0,1],[y0+rib,0,.7],[y0+rib,overhang,.7],[y0+rib+.0032,overhang,.8]]
    w.skin('ribs.'+side,'wood',skin,n,strip.length-1,(t,v,i,j)=>{
      const {s}=rows[i],[y,border,c]=strip[j],[x,W]=edge(s,border)
      return [x,y,side*W,s*L/.28,y/.28,c*(.88+.1*sin(s*130))]
    },{reverse:side<0,...o})
  }
  // Neck, fingerboard and scroll. The head bends down to the ground.
  const ebony=0x1b1816,maple=tone(w,2,[0xa26a34,0x8f5a2b]),ny=y0+rib
  w.sweep('neck','wood',maple,curve([[.050,ny-.012,0],[.066,ny-.008,0],[.10,ny-.004,0],[.17,ny-.006,0],[.195,ny-.008,0]],w.detail(14,8,4)),t=>[mix(.016,.0085,smooth(0,.35,t)),mix(.0165,.0125,t)],{normal:[0,1,0],n:w.detail(16,9,6),...o})
  w.skin('board','wood',ebony,w.detail(8,4,2),w.detail(8,3,1),(u,v)=>{const x=mix(-.062,.192,v),W=mix(.0210,.0120,v),a=mix(1.15,-1.15,u);return [x,ny+.0055+mix(.0125,.0010,v)+.0055*(cos(a)-.4)*1.0,-W*sin(a)/sin(1.15),v,u,1]},{...o,reverse:false})
  w.skin('board.under','wood',ebony,1,1,(u,v)=>{const x=mix(-.062,.192,v),W=mix(.0210,.0120,v);return [x,ny+.0010+mix(.0120,.0008,v),mix(-W,W,u),v,u,.8]},{reverse:true,...quiet})
  for (const s of signs) w.skin('board.side.'+s,'wood',ebony,1,1,(u,v)=>{const x=mix(-.062,.192,u),W=mix(.0210,.0120,u),y=ny+.0010+mix(.0120,.0008,u);return [x,mix(y,y+.0046,v),s*W,u,v,.9]},{reverse:s<0,...quiet})
  w.skin('board.end','wood',ebony,1,1,(u,v)=>[-.062,ny+mix(.013,.0185,v),mix(-.0205,.0205,u),u,v,.9],quiet)
  const box=curve([[.188,ny-.004,0],[.215,ny-.0105,0],[.245,ny-.022,0],[.262,ny-.030,0]],w.detail(10,6,3))
  for (const s of signs) w.sweep('pegbox.'+s,'wood',maple,box.map(([x,y])=>[x,y,s*.0088]),t=>[mix(.0105,.0085,t),.0026],{normal:[0,1,0],n:w.detail(8,6,4),...o})
  w.sweep('pegbox.floor','wood',maple,box.map(([x,y])=>[x,y-.0085,0]),[.0024,.0090],{normal:[0,1,0],n:w.detail(8,6,4),...o})
  // The volute winds one and three quarter turns and narrows to its eye.
  const cx=.2815,cy=.0168
  const throat=curve([[.257,.014,0],[.263,.0135,0],[.271,.016,0],[.275,.024,0],[.270,.030,0]],w.detail(18,10,5))
  w.sweep('throat','wood',maple,throat,t=>[mix(.0072,.004,t),mix(.0102,.0092,t)],{normal:[0,1,0],n:w.detail(12,8,5),...o})
  w.sweep('scroll','wood',maple,path(w.detail(46,24,12),t=>{const a=2.35-t*TAU*1.6,r=mix(.0175,.0040,t**.8);return [cx+r*cos(a),cy+.0012+r*sin(a),0]}),t=>[mix(.0042,.0036,t),mix(.0095,.0165,t)],{normal:[0,1,0],n:w.detail(10,7,5),...o})
  const pegs=[[.212,1,.0105],[.226,-1,.0145],[.240,1,.0205],[.254,-1,.0265]]
  pegs.forEach(([x,s,d],i)=>{
    const y=ny-d,p=(z)=>[x,y,s*z]
    rod(w,'peg.'+i,'wood',ebony,p(-.012),p(.017),.0031)
    pad(w,'peg.head.'+i,'wood',ebony,p(.0265),[.0090,.0036,.0095],{edge:.8,n:w.detail(22,9,6)})
  })
  // Bridge, tailpiece, chin rest and four strings.
  const by=ny+.0145,bx=x0+L*.505
  const cuts=w.detail(18,8,4),stringZ=.0165*.82
  const crown=z=>by+.02985-.0068*(z/stringZ)**2
  const bridge=(u,v,t)=>{
    const q=2*u-1,z=-q*mix(.0195,.0160,v)
    const foot=at(.505,z)[1]-.00025
    return [bx+.0022*t,mix(foot,crown(z),v),z,u,v,.9]
  }
  // Give the bridge a continuous maple edge under the strings.
  for (const t of [0,1]) {
    w.skin(t?'bridge.rear':'bridge','wood',0xc99a5a,cuts,1,(u,v)=>bridge(u,v,t),{...quiet,reverse:!t})
    w.skin('bridge.edge.'+t,'wood',0xc99a5a,cuts,1,(u,v)=>bridge(u,t,v),{...quiet,reverse:!!t})
    w.skin('bridge.end.'+t,'wood',0xc99a5a,1,1,(u,v)=>bridge(t,u,v),{...quiet,reverse:!t})
  }
  w.sweep('tailpiece','wood',ebony,[[-.293,ny+.0085,0],[-.286,ny+.0150,0],[-.25,ny+.0205,0],[-.19,ny+.0245,0]],t=>[.0030,mix(.0075,.0185,t)],{normal:[0,1,0],n:w.detail(24,12,6),...o})
  pad(w,'chinrest','wood',ebony,[-.262,ny+.0145,-.048],[.034,.0065,.028],{edge:.9,n:w.detail(20,12,7),shape:([x,y,z])=>[x,y>0?y-.0085*(1-(x/.034)**2)*(1-(z/.028)**2):y,z]})
  rod(w,'button','wood',ebony,[-.300,y0+rib*.5,0],[-.291,y0+rib*.5,0],.0048)
  if (w.lod==='far') return
  // Keep the round-over in the plane of the string. Sweeping a tube
  // normal to the camber would raise the shoulders at the outside courses.
  const nx=.193,nr=.001,centre=z=>ny+.0119-.0015*(z/.0056)**2-nr
  const arc=path(w.detail(20,10,6),t=>(t-.5)*PI)
  const section=[[-nr,null],...arc.map(a=>[nr*sin(a),nr*cos(a)]),[nr,null],[-nr,null]]
  const profile=(i,z)=>{
    const [x,y]=section[i]
    return [nx+x,y===null?ny-.001:centre(z)+y,z]
  }
  w.skin('nut','wood',ebony,section.length-1,w.detail(24,12,6),(u,v,i)=>
    [...profile(i,(v-.5)*.022),u,v,1],{seam:true,reverse:true,...quiet})
  for (const s of signs) w.skin('nut.end.'+s,'wood',ebony,section.length-1,1,(u,v,i)=>{
    const [x,y,z]=profile(i,s*.011)
    return [mix(nx,x,v),mix(ny+.002,y,v),z,u,v,1]
  },{centre:true,reverse:s<0,...quiet})
  for (let i=0;i<4;i++) {
    const q=(i-1.5)/1.5,z=q*stringZ,tail=z*.92,r=mix(.00042,.00026,i/3)
    const y=ny+.0241+.003*sqrt(1-(tail/.0181)**2)
    ring(w,'eyelet.'+i,'brass',brass,[-.195,y,tail],.00118,.00033,{n:14,sides:6,...quiet})
    // Leave the nut on a tangent and wind onto the actual peg spindle.
    const [px,side,d]=pegs[[0,1,3,2][i]],py=ny-d,R=.0031+r-.00005
    const zN=q*.0056,yN=centre(zN),radius=nr+r-.00008
    // The string sits in a shallow groove across the bridge, with its
    // clearance measured normal to the sloping crown at each course.
    const height=crown(z)+r*hypot(1,.0136*z/stringZ**2)-.00010
    const start=[bx+.002,height,z]
    // External tangents from bridge to nut, and from nut to peg.
    const tangent=(dx,dy,dr)=>Math.atan2(dy,dx)-Math.asin(dr/hypot(dx,dy))
    const enter=tangent(nx-start[0],start[1]-yN,radius),a=tangent(px-nx,yN-py,R-radius)
    const bend=path(w.detail(5,3,2),t=>{
      const b=mix(enter,a,t)
      return [nx+radius*sin(b),yN+radius*cos(b),zN]
    })
    const turns=path(w.detail(40,18,8),u=>{
      const angle=a+TAU*1.65*u
      return [px+R*sin(angle),py+R*cos(angle),q*.0038+side*(u-.5)*.0019]
    })
    const string=[[-.195,y-.00038,tail],[-.194,y+.00062,tail],[bx+.0002,height,z],start,...bend,...turns]
    w.sweep('string.'+i,'steel',i>1?0xc2c3ba:0xd9c699,string,r,{n:w.detail(8,5,3),normal:[0,0,1],...quiet})
  }
}
/** Bow with stick, hair, frog and screw, along X from -L/2. */
function bow(w,at,rot) {
  placed(w,at,rot,()=>{
    const L=.37,stick=0x5b2f18
    w.sweep('bow.stick','wood',stick,curve([[-L+.004,.010,0],[-.15,.0070,0],[.12,.0050,0],[L-.03,.0085,0],[L-.010,.0110,0]],w.detail(22,10,4)),t=>mix(.0042,.0028,t),{n:w.detail(10,7,4)})
    w.sweep('bow.tip','wood',stick,[[L-.012,.0115,0],[L-.004,.006,0],[L+.002,-.0065,0]],t=>[mix(.0042,.0030,t),.0042],{n:w.detail(8,6,4)})
    w.sweep('bow.hair','cloth',0xe9e2cc,[[-L+.050,-.0070,0],[L-.002,-.0060,0]],[.0010,.0048],{n:w.detail(6,5,4),...quiet})
    b_frog(w,L)
  })
}
function b_frog(w,L) {
  slabAt(w,'bow.frog',0x1a1817,[-L+.010,-.0085,-.0058],[-L+.052,.0052,.0058])
  spun(w,'bow.screw','brass',0xc6c5bd,[[0,-L-.012],[.0040,-L-.011],[.0042,-L-.001],[.0036,-L+.004]],{axis:'x',at:[0,.0100,0],n:w.detail(14,8,5)})
  w.sweep('bow.grip','cloth',0x2a211b,[[-L+.058,.0098,0],[-L+.095,.0095,0]],.0046,{n:w.detail(10,7,5),...quiet})
}
/** Eased cuboid between two corners. */
const slabAt=(w,id,color,a,b,name='wood',o={})=>loft(w,id,name,color,[[a[1],(b[0]-a[0])/2,(b[2]-a[2])/2,.0012,(a[0]+b[0])/2,(a[2]+b[2])/2],[b[1],(b[0]-a[0])/2,(b[2]-a[2])/2,.0012,(a[0]+b[0])/2,(a[2]+b[2])/2]],{k:1,...o})

const emitters={
  boundBook(w) { volume(w,'book',[.142,.032,.21],0,3,{gild:rnd(w.seed,2)>.7}) },
  bookPile(w,b,m) {
    let y=0
    for (let i=0;i<m.books;i++) {
      const f=rnd(w.seed,i+20),H=.024+.018*f,X=.182-i*.012+.010*rnd(w.seed,i+30),Z=.250-i*.017+.010*rnd(w.seed,i+40)
      const fixed=i===0?[.190,.036,.252]:i===m.books-1?[.125,.176-y,.180]:[X,H*(i===3?.9:1),Z]
      placed(w,[.006*(rnd(w.seed,i+50)-.5)*(i?1:0),y,.006*(rnd(w.seed,i+60)-.5)*(i?1:0)],[0,i?.22*(rnd(w.seed,i+70)-.5)+(i%3===1?PI:0):0,0],()=>volume(w,'book.'+i,fixed,0,i*11+4))
      y+=fixed[1]
    }
  },
  openBook(w,b,m) {
    const P=m.page,[W]=P,Z=m.length/2,c=tone(w,3,bindings),n=w.detail(22,11,5),edge=P[2],p=0xeadfc4,o={wear:.05,dirt:.05}
    slab(w,'case','cloth',c,[W+.0085,Z+.003],[0,.0030],{r:.002,ease:.001,...worn})
    const rows=w.detail(10,5,2)
    for (const s of signs) {
      const at=(q,z,lift=0)=>[s*q,page(q,P)+lift,z]
      w.skin('page.'+s,'paper',p,n,1,(u,v)=>{const q=W*u;return [...at(q,mix(-Z,Z,v)),q/.28,v*.7,.72+.28*smooth(0,.10,u)]},{reverse:s>0,...o})
      // Leaves below, stepped at the fore-edge.
      for (const z of signs) w.skin('block.'+s+'.'+z,'paper',p,n,rows,(u,v,i,j)=>{const q=W*u;return [s*(q+.0035*(1-v)*u),mix(.0029,page(q,P),v),z*Z,q/.28,v*.04,.84+.14*rnd(w.seed,j+9)]},{reverse:s*z<0,...quiet})
      w.skin('fore.'+s,'paper',p,1,rows,(u,v,i,j)=>[s*(W+.0035*(1-v)),mix(.0029,page(W,P),v),mix(-s*-1*Z,-s*Z,u),u*.7,v*.04,.84+.14*rnd(w.seed,j+9)],{reverse:false,...quiet})
      if (w.lod==='far') continue
      const text=(key,face)=>{
        const map=(x,y)=>{const q=s>0?.018+x:W-.014-x;return at(limit(q/W)*W,-Z+.022-y,.0003+face)}
        const out=setText(w,key,[W-.034,.150],w.lod==='near'?.0052:.0104,map,{ink:.32,indent:7})
        return out
      }
      quads(w,'text.'+s,'paper',0x4a463f,text(s+4,0))
      if (w.lod==='near') quads(w,'head.'+s,'paper',ink,lettering(s>0?'CHAPTER IX':'THE CROSSING',.0036,{map:(x,y)=>at((s>0?W*.53:W*.47)+s*x,-Z+.016-y,.0003)}))
    }
    // One leaf of paper turns over. Its shape is a pure function of the state.
    w.rig='leaf'
    const k=w.detail(18,10,5),grid=(u,v)=>[W*.995*u,page(W*u,P)+.0006,mix(-Z+.0008,Z-.0008,v)]
    w.skin('leaf','paper',p,k,1,(u,v)=>[...grid(u,v),u*.5,v*.7,1],{reverse:true,...quiet})
    if (w.lod!=='far') quads(w,'leaf.text','paper',0x4a463f,setText(w,31,[W-.034,.150],w.lod==='near'?.0052:.0104,(x,y)=>[.018+x,page(.018+x,P)+.0010,-Z+.022-y],{ink:.32,indent:7}))
    w.rig='fixed'
    b.bindings.set('leaf',mesh=>{
      const a=mesh.geometry.attributes.position,rest=a.array.slice(),normal=mesh.geometry.attributes.normal,n0=normal.array.slice()
      let last
      return ({state:{turn:t}})=>{
        if (t===last) return
        last=t
        for (let i=0;i<a.count;i++) {
          const q=rest[3*i],y=rest[3*i+1],u=q/W,lag=.55*sin(PI*t)*(u-.55),g=PI*limit(t+lag*(1-abs(2*t-1))),s=sin(g),c=cos(g)
          a.setXYZ(i,q*c,y+q*s*(1-.10*u*s),rest[3*i+2])
          // Paper is lit on both sides, so turning the rest normal is close enough.
          normal.setXYZ(i,n0[3*i]*c-n0[3*i+1]*s,n0[3*i]*s+n0[3*i+1]*c,n0[3*i+2])
        }
        a.needsUpdate=normal.needsUpdate=true
        mesh.geometry.computeBoundingSphere();mesh.geometry.computeBoundingBox()
      }
    })
    if (w.lod!=='far') {
      const x=.012
      band(w,'ribbon','cloth',0x8c2f2c,[...path(8,t=>[mix(-Z-.001,Z+.002,t),page(x,P)+.0013+.0004*sin(t*9)]),[Z+.0045,.006]],.0004,[x-.0022,x+.0022],{warp:([z,y,q])=>[q,y,z],...quiet})
    }
  },
  foldedNewspaper(w,b,m) {
    // Lower copies show the folded edges. Only the exposed copy needs type.
    for (let j=1;j<m.copies;j++) {
      const o=.004*(rnd(w.seed,70+j)-.5)
      placed(w,[o,(j-1)*.012,0],[0,o*9,0],()=>{
        const layers=w.detail(4,2,1),p=.012/layers
        for (let i=0;i<layers;i++) slab(w,'copy.'+j+'.'+i,'paper',tone(w,j+i,[0xd8ceb4,0xe3dbc9]),[.149,.108],[i*p,(i+1)*p],{r:.003,ease:.0006})
      })
    }
    placed(w,[0,(m.copies-1)*.012,0],[0,0,0],()=>drawPaper(w,m))
  },
  openNewspaper(w,b,m) {
    const [A,B]=m.sheet,f=(x,z)=>.0025+.010*smooth(.03,.17,abs(x))*(1-smooth(.20,.36,abs(x)))+.014*smooth(.26,.375,abs(x))*(.4+.6*abs(sin(z*5+x*3+1)))+.013*exp(-abs(x)/.012)+.004*noise(x*1.1+.5,z+.5,6,5,w.seed)+.004
    const nx=w.detail(60,30,12),nz=w.detail(20,10,5)
    const at=(x,z,l=0)=>[x*(1-.6*smooth(0,.4,abs(x))*.03),Math.max(.0012,f(x,z)-.0052)+l,z]
    // Rest the underside on the table. Clamping both layers to the same
    // height would leave opposite faces in the same plane.
    for (const [i,d] of [[0,0],[1,.0012]]) w.skin('sheet.'+i,'paper',[0xe2d8bf,0xd8cdb2][i],nx,nz,(u,v)=>{
      const x=mix(-A/2+.004*i,A/2-.004*i,u),z=mix(-B/2+.003*i,B/2+.002*i,v),p=at(x,z)
      return [p[0],p[1]-d,p[2],u*2.6,v*1.9,(i?.85:1)*(1-.25*exp(-abs(x)/.006))]
    },{reverse:i===0,...quiet})
    if (w.lod==='far') return
    const tint={...quiet}
    for (const [i,x0] of [[0,-A/2],[1,0]]) newsprint(w,'page.'+i,[A/2,B],(x,y)=>at(x0+x,-B/2+y,.0011),i+3,i===1)
  },
  letterSet(w,b,m) {
    const cream=tone(w,1,[0xeee4cc,0xe6dcc6,0xdfe0d8]),blue=0x25365c
    // Written sheet, opened from two folds.
    const X=.082,Z=.105,curl=z=>.0100*smooth(.030,.105,abs(z))*(.7+.3*Math.sign(z))+.0022*exp(-(((abs(z)-.035)/.006)**2))
    placed(w,[-.073,0,-.012],[0,.055,0],()=>{
      const rows=w.detail(28,16,8),cols=w.detail(8,4,2),step=2*Z/rows,paper=sheetThickness
      const at=(x,z,h=paper)=>[x,curl(z)*(1+.10*sin(x*20))+h,z]
      for (const front of [true,false]) w.skin(front?'sheet':'sheet.back','paper',cream,cols,rows,(u,v)=>{
        const x=mix(-X,X,u),z=mix(-Z,Z,v)
        return [...at(x,z,front?paper:0),u,v,.98-.10*exp(-(((abs(z)-.035)/.004)**2))]
      },{reverse:front,...quiet})
      for (const s of signs) {
        w.skin('sheet.side.'+s,'paper',cream,rows,1,(u,v)=>
          [...at(s*X,mix(-Z,Z,u),v*paper),u,v,1],{reverse:s>0,...quiet})
        w.skin('sheet.end.'+s,'paper',cream,cols,1,(u,v)=>
          [...at(mix(-X,X,u),s*Z,v*paper),u,v,1],{reverse:s<0,...quiet})
      }
      // Interpolate across each fold so ink stays on the meshed paper.
      const inkAt=(x,z)=>{
        const row=(z+Z)/step,p=Math.floor(row),a=p*step-Z
        return [x,mix(at(x,a)[1],at(x,a+step)[1],row-p)+.0001,z]
      }
      if (w.lod!=='far') quads(w,'sheet.writing','paper',blue,script(w,3,[2*X-.034,.165],w.lod==='near'?.0118:.0165,(x,y)=>inkAt(-X+.020+x,-Z+.026-y),{pen:w.lod==='near'?.00055:.0009}))
      if (w.lod==='near') quads(w,'sheet.date','paper',blue,script(w,9,[.050,.012],.010,(x,y)=>inkAt(.020+x,-Z+.012-y),{pen:.00055,short:.9}))
    })
    // Envelope with stamp, postmark and address.
    placed(w,[.093,0,-.060],[0,-.16,0],()=>{
      slab(w,'envelope','paper',tone(w,2,[0xe9dfc8,0xdcd6c6]),[.074,.052],[0,.0021],{r:.0015,ease:.0008,...quiet})
      if (w.lod==='far') return
      const y=.00216,q=(x,z,X,Z)=>[[x,y,Z],[X,y,Z],[X,y,z],[x,y,z]]
      quads(w,'stamp','paper',0x9c3434,[q(.045,-.045,.066,-.020)])
      quads(w,'stamp.frame','paper',0xeee3cc,[[.0462,-.0438,.0648,-.0428],[.0462,-.0222,.0648,-.0212],[.0462,-.0438,.0472,-.0212],[.0638,-.0438,.0648,-.0212]].map(a=>q(...a).map(([x,h,z])=>[x,h+.000055,z])))
      quads(w,'stamp.head','paper',0xeed9c8,cover(arc(0,0,.0058,0,TAU*.95,10),0,0,1,false,(x,z)=>[.0555+x*.85,y+.000055,-.0325-z]))
      if (w.lod==='near') quads(w,'postmark','paper',0x33312e,[.0110,.0098,.0060].flatMap(r=>path(23,(_,i)=>i/24).map(t=>{const a=t*TAU,b=(t+1/24)*TAU,p=(g,k)=>[.040+k*cos(g),y+.000110,-.031+k*sin(g)];return [p(b,r),p(a,r),p(a,r-.0004),p(b,r-.0004)]})))
      quads(w,'address','paper',blue,script(w,5,[.075,.045],w.lod==='near'?.0125:.016,(x,yy)=>[-.030+x,y,-.004-yy],{pen:w.lod==='near'?.0006:.0009,short:.55}))
    })
    // Fountain pen with its cap beside it.
    const pen=m.pen
    placed(w,pen,[0,1.10,0],()=>{
      const black=tone(w,4,[0x1c1b1c,0x3a1f1c,0x20302a]),n=w.detail(18,10,6),x={axis:'x',n}
      spun(w,'pen.barrel','paint',black,[[0,-.065],[.0050,-.064],[.0062,-.050],[.0066,-.010],[.0066,.024],[.0062,.026],[.0050,.027],[.0044,.045],[.0048,.047],[0,.047]],{...x,wear:.05,dirt:.02})
      for (const p of [.018,-.040]) spun(w,'pen.band.'+p,'brass',gilt,[[.0064,p],[.0068,p+.0004],[.0068,p+.0032],[.0064,p+.0036]],x)
      w.skin('pen.nib','brass',gilt,w.detail(8,5,3),w.detail(8,5,2),(u,v)=>{const a=mix(-1.3,1.3,u),r=mix(.0040,.0004,v**1.4);return [mix(.045,.066,v),r*cos(a)-.0004,-r*sin(a)*1.05,u,v,1]},{...quiet,reverse:true})
      spun(w,'pen.feed','rubber',0x151515,[[.0030,.046],[.0024,.055],[0,.061]],{...x,at:[0,-.0014,0],n:w.detail(10,6,4)})
    })
    placed(w,[.147,.0076,.037],[0,1.36,0],()=>{
      const n=w.detail(18,10,6),black=tone(w,4,[0x1c1b1c,0x3a1f1c,0x20302a])
      spun(w,'cap','paint',black,[[0,-.031],[.0052,-.0305],[.0066,-.028],[.0074,.028],[.0074,.030],[.0060,.030],[.0060,.010],[0,.010]],{axis:'x',n,wear:.05,dirt:.02})
      spun(w,'cap.band','brass',gilt,[[.0072,.022],[.0076,.0224],[.0076,.0276],[.0072,.028]],{axis:'x',n})
      w.sweep('cap.clip','brass',gilt,[[-.028,.0062,0],[-.024,.0086,0],[.006,.0092,0],[.012,.0080,0]],[.0006,.0014],{n:5})
    })
  },
  playingCards(w,b,m) {
    const [A,B]=m.card,back=tone(w,1,[0x8c2f33,0x2c4270]),near=w.lod==='near',cream=0xf0e8d6
    // The pack, a little out of true, with one card turned up.
    placed(w,[.105,0,0],[0,-.14,0],()=>{
      loft(w,'pack','paper',cream,path(w.detail(6,3,1),t=>[.0166*t,A/2+.0005*sin(t*9),B/2+.0004*cos(t*11),.004,.0009*sin(t*5+1)-.0008,.0006*sin(t*8)]),{light:p=>.86+.10*sin(p[1]*7000)**2,...quiet})
      const y=.01666,q=(x,z,X,Z)=>[[x,y,Z],[X,y,Z],[X,y,z],[x,y,z]],e=.0032
      quads(w,'pack.back','paper',back,[q(-A/2+e,-B/2+e,A/2-e,B/2-e)])
      if (w.lod!=='far') {
        const g=near?.0062:.0124,lat=[]
        for (let i=-9;i<=9;i++) for (let j=-9;j<=9;j++) {const x=(i+(j&1)/2)*g,z=j*g/2*1.2;if (abs(x)<A/2-e-g*.55&&abs(z)<B/2-e-g*.62) lat.push([[x-g*.42,y+.00006,z],[x,y+.00006,z+g*.48],[x+g*.42,y+.00006,z],[x,y+.00006,z-g*.48]])}
        quads(w,'pack.lattice','paper',0xe6d3bd,lat)
      }
    })
    const [,pz]=m.pivot,cz=-pz+.0
    const hand=[['spade','A',0],['heart','K',1],['heart','Q',1],['heart','10',1],['diamond','9',1],['spade','7',0],['diamond','5',1]]
    for (let i=0;i<cards;i++) {
      w.rig='card'+i
      const y=i*.00055,z0=cz
      slab(w,'card.'+i,'paper',cream,[A/2,B/2],[y,y+.00055],{r:.0036,ease:0,at:[0,z0],...quiet})
      face(w,'face.'+i,hand[i][0],hand[i][1],hand[i][2],(x,yy)=>[x,y+.00058,z0-yy])
    }
    w.rig='fixed'
  },
  chessBoard(w,b,m) {
    const q=m.pitch,T=m.top,H=4*q,pale=[0xc9a26a,0xbf955c,0xd2ae78],deep=[0x5a3520,0x4e2d1c,0x66402a],frame=tone(w,1,[0x4a2b1b,0x3d2418]),o={wear:.12,dirt:.06}
    const F=.21
    loft(w,'frame','wood',frame,[[.004,F-.002,F-.002,.004],[.006,F,F,.005],[.014,F,F,.005],[.0165,F-.003,F-.003,.004],[T-.0008,H+.004,H+.004]],{caps:[true,false],...o})
    // Narrow, mitred veneers finish the exposed edge of the playing field.
    let edge=H
    for (const [i,c] of [0x261712,0xd3ae74,0x36221c].entries()) {
      const d=edge+[.0011,.0017,.0012][i]
      loft(w,'inlay.'+i,'wood',c,[...(i===2?[[T-.0008,d,d]]:[]),[T,d,d],[T,edge,edge]],{k:1,caps:[false,false],...o})
      edge=d
    }
    for (const i of signs) for (const j of signs) spun(w,'foot.'+i+'.'+j,'cloth',0x3d5a43,[[0,0],[.008,0],[.008,.005]],{at:[i*.19,0,j*.19],n:w.detail(14,8,6),...quiet})
    for (let i=0;i<8;i++) for (let j=0;j<8;j++) {
      const dark=(i+j)%2===0,c=tone(w,i*8+j+90,dark?deep:pale),x=(i-3.5)*q,z=(3.5-j)*q,s=q/2,off=rnd(w.seed,i*8+j)
      w.skin('square.'+i+'.'+j,'wood',c,1,1,(u,v)=>[x+mix(-s,s,u),T,z+mix(-s,s,v),off*3+(dark?v:u)*q/.28,off*7+(dark?u:v)*q/.28,1],{reverse:true,...o})
    }
    const box=0xc79655,ebony=0x241a15
    for (const [side,list] of Object.entries(position)) list.forEach((s,i)=>{
      const k=s[0].toUpperCase(),x=(s.charCodeAt(1)-97-3.5)*q,z=(3.5-(Number(s[2])-1))*q,j=.0022
      man(w,side+'.'+i,k,[x+j*(rnd(w.seed,i+200+(side==='white'?0:40))-.5)*2,T,z+j*(rnd(w.seed,i+300)-.5)*2],side==='white'?box:ebony,(side==='white'?PI/2:-PI/2)+.5*(rnd(w.seed,i+400)-.5))
    })
  },
  violin(w,b,m) {
    fiddle(w,m)
    // The bow lies on its side next to the lower bout.
    bow(w,[0,.0058,.150],[PI/2,0,0])
  },
  violinCase(w,b,m) {
    const black=0x262322,plush=tone(w,1,[0x2e5a45,0x6e2b30,0x2f4666]),S=m.split,o={wear:.35,dirt:.12},n=w.detail(64,36,20)
    // Outline shared by tray and lid, broad at the body and narrow at the scroll.
    const half=t=>mix(.121,.062,smooth(.40,.92,t)),X=.385,r=.030
    const outline=(inset)=>{
      const top=path(n/2,t=>[mix(-X+.055,X-.040,t),half(t)-inset]),R=X-inset
      const ends=[...arc(-X+.055,half(0)-.055,.055-inset,PI,PI/2,w.detail(14,5,2)).slice(0,-1),...top,...arc(X-.040,half(1)-.040,.040-inset,PI/2,0,w.detail(14,5,2)).slice(1)]
      ends[0][0]=-R
      return [...ends,...ends.map(([x,z])=>[x,-z]).reverse(),ends[0]]
    }
    const wall=(id,name,color,rows,rev,extra={})=>{
      const rings=rows.map(([y,inset])=>outline(inset).map(([x,z])=>[x,y,z])),N=rings[0].length-1
      w.skin(id,name,color,N,rows.length-1,(u,v,i,j)=>[...rings[j][i],u*8,rows[j][0]/.28,1],{seam:true,reverse:rev,...o,...extra})
    }
    const cap=(id,name,color,y,inset,up,k=()=>0,extra={})=>{
      const ring=outline(inset),N=ring.length-1
      w.skin(id,name,color,N,w.detail(6,3,1),(u,v,i)=>{const [x,z]=ring[i],q=1-v;return [x*(1-q)+q*.02*0,y+k(q),z*(1-q),x*v/.28,z*v/.28,1]},{seam:true,centre:true,reverse:up,...o,...extra})
    }
    wall('tray','paint',black,[[.008,.006],[.012,0],[S,0]],false);cap('tray.base','paint',black,.008,.006,false)
    wall('tray.lining','cloth',plush,[[S,.007],[.014,.007]],false,quiet);cap('tray.bed','cloth',plush,.014,.007,true,()=>0,quiet)
    wall('tray.rim','paint',0x3a342e,[[S,0],[S,.007]],false)
    for (const i of signs) for (const j of signs) spun(w,'foot.'+i+'.'+j,'brass',brass,[[0,0],[.007,0],[.009,.004],[.009,.0085]],{at:[i*.29+.02,0,j*(i>0?.040:.075)],n:w.detail(12,8,5)})
    // Violin and bow lie in the plush.
    placed(w,[.005,.0135,.0],[0,0,0],()=>fiddle(w,{body:.356}))
    pad(w,'neck.rest','cloth',plush,[.125,.036,0],[.022,.030,.05],{edge:.4,n:w.detail(14,9,6),...quiet})
    placed(w,[.31,.022,.045],[0,0,0],()=>pad(w,'rosin.box','cloth',plush,[0,0,0],[.030,.012,.010],{edge:.3,n:w.detail(12,8,5),...quiet}))
    const zf=y=>half((.02+X-.055)/(2*X-.095))
    const fz=half(.5)-.0
    const front=x=>half(limit((x+X-.055)/(2*X-.095)))
    wire(w,'handle','paint',0x3a2a20,[[-.048,.052,front(-.03)+.004],[-.036,.052,front(0)+.020],[.02,.052,front(.02)+.026],[.076,.052,front(.05)+.024],[.088,.052,front(.07)+.006]],t=>mix(.0072,.0045,(2*abs(t-.5))**2),{normal:[0,1,0],steps:w.detail(18,10,6),n:w.detail(10,7,5)})
    for (const x of [-.048,.088]) b.box('handle.plate.'+x,'brass',[x,.052,front(x)+.002],[.020,.022,.005],{color:brass,radius:.001})
    for (const x of [-.17,.20]) b.box('catch.plate.'+x,'brass',[x,S-.014,front(x)+.0018],[.028,.022,.004],{color:brass,radius:.001})
    b.box('lock','brass',[.02,S-.011,front(.02)+.0018],[.030,.020,.004],{color:brass,radius:.001})
    w.rig='lid'
    const z0=-m.rear,T=m.top-S
    const lifted=(draw)=>placed(w,[0,0,z0],[0,0,0],draw)
    lifted(()=>{
      wall('lid','paint',black,[[0,0],[T-.006,0],[T,.006]],false);cap('lid.top','paint',black,T,.006,true,q=>.026*(1-(1-q)**2.4))
      wall('lid.lining','cloth',plush,[[T-.004,.007],[0,.007]],false,quiet);cap('lid.lining.top','cloth',plush,T-.004,.007,false,q=>.024*(1-(1-q)**2.4),quiet)
      wall('lid.rim','paint',0x3a342e,[[0,.007],[0,0]],false)
      bow(w,[-.005,.013,-.052],[PI/2,0,0])
      for (const x of [-.24,.24]) {w.sweep('bow.keeper.'+x,'brass',brass,[[x,.030,-.060],[x,.002,-.060],[x,.002,-.040],[x,.030,-.040]],[.0050,.0010],{normal:[1,0,0],n:6})}
      for (const x of [-.17,.20]) {
        const z=front(x)
        slabAt(w,'catch.'+x,brass,[x-.009,-.004,z+.0039],[x+.009,.020,z+.0062],'brass')
        slabAt(w,'catch.mount.'+x,brass,[x-.009,.001,z-.001],[x+.009,.020,z+.004],'brass')
      }
    })
    w.rig='fixed'
    for (const x of [-.22,-.04]) b.rod('hinge.'+x,'brass',[x-.02,S,m.rear-.002],[x+.02,S,m.rear-.002],.0028,{color:brass,n:b.detail(10,7,4)})
  },
  teddyBear(w,b,m) {
    const fur=tone(w,1,[0xb98a4e,0xa8763e,0xc79c62,0x8c6038]),felt=0xd2b487,seed=w.seed,dark=0x2a1c14
    const fluff={wear:0,dirt:.08,light:(p,u,v)=>.86+.34*noise(u,v,46,26,seed)+.10*noise(u,v,9,7,seed)}
    const shag=k=>([x,y,z],u,v)=>{const f=1+k*noise(u,v,38,22,seed+3);return [x*f,y*f,z*f]}
    const n=w.detail(44,20,10)
    pad(w,'body','cloth',fur,[0,.105,-.040],[.062,.098,.058],{edge:.92,n,shape:([x,y,z],u,v)=>{const t=limit((y+.098)/.196),k=mix(1.10,.72,t);return shag(.05)([x*k,y,z*k+.012*(1-t)],u,v)},...fluff})
    const belly=([x,y,z])=>[x,Math.max(-.105,y),z]
    pad(w,'seat','cloth',fur,[0,.045,-.045],[.066,.045,.055],{edge:.9,n:w.detail(32,16,8),...fluff})
    pad(w,'head','cloth',fur,[0,m.head,-.022],[.055,.052,.052],{edge:.95,n,shape:shag(.05),...fluff})
    pad(w,'muzzle','cloth',fur,[0,m.head-.012,.030],[.026,.021,.034],{edge:.95,n:w.detail(28,14,8),shape:shag(.03),...fluff})
    for (const s of signs) {
      pad(w,'ear.'+s,'cloth',fur,[s*.042,m.head+.046,-.026],[.021,.023,.0095],{edge:.95,n:w.detail(24,12,7),shape:([x,y,z],u,v)=>shag(.06)([x,y,z+(z>0?-.012*(1-(x/.021)**2)*(1-(y/.023)**2):0)],u,v),...fluff})
      // Long curved arms and stout legs, all disc-jointed at the body.
      const limb=(id,line,rad)=>w.sweep(id,'cloth',fur,curve(line,w.detail(18,9,5)),(t)=>{const k=Math.max(.04,sqrt(limit(1-((2*t-1)**8))));return rad(t).map(v=>v*k)},{normal:[0,0,1],n:w.detail(22,12,7),light:(t,u)=>.88+.30*noise(u,t,40,24,seed+s),wear:0,dirt:.08})
      limb('arm.'+s,[[s*.050,.170,-.030],[s*.080,.150,-.014],[s*.096,.120,.020],[s*.098,.105,.052]],t=>[mix(.026,.0165,t),mix(.022,.0175,t)])
      limb('leg.'+s,[[s*.046,.040,-.045],[s*.058,.032,.000],[s*.064,.0265,.050],[s*.066,.027,.082]],t=>[mix(.034,.024,t),mix(.030,.024,t)])
      limb('foot.'+s,[[s*.066,.014,.080],[s*.067,.040,.086],[s*.068,.062,.082]],t=>[.0165,.0215])
      pad(w,'sole.'+s,'cloth',felt,[s*.067,.036,.1005],[.0165,.023,.0045],{edge:.95,n:w.detail(18,10,6),...quiet})
      pad(w,'paw.'+s,'cloth',felt,[s*.0980,.1035,.0440],[.0150,.0140,.0148],{edge:.95,n:w.detail(16,9,6),...quiet})
      // Boot-button eyes.
      const eye=[s*.0205,m.head+.012,.0235]
      pad(w,'eye.'+s,'glass',0x0c0a09,eye,[.0055,.0055,.0042],{edge:1,n:w.detail(14,9,6),...quiet})
    }
    // Stitched nose and mouth.
    if (w.lod!=='far') {
      const nose=(x,y)=>[x,m.head-.004+y,.0628-22*x*x-Math.max(0,y)*.5]
      for (let i=0;i<9;i++) {const x=mix(-.0085,.0085,i/8);w.sweep('nose.'+i,'cloth',dark,[nose(x,.0058-abs(x)*.2),nose(x*.9,.0010),nose(x*.35,-.0050)],.0012,{n:4,...quiet})}
      for (const s of signs) wire(w,'mouth.'+s,'cloth',dark,[[0,m.head-.009,.0645],[0,m.head-.0175,.0625],[s*.0065,m.head-.0225,.0565],[s*.0125,m.head-.0195,.0505]],.0010,{n:4,steps:8,...quiet})
      const red=tone(w,5,[0x8c2f2c,0x2f4666,0x3f6048])
      band(w,'bow.collar','cloth',red,path(w.detail(28,16,10),t=>{const a=-t*TAU;return [.040*sin(a),-.030+.037*cos(a)]}),.0012,[-.007,.007],{warp:([x,z,y])=>[x,m.head-.049+y+.10*(z+.03)*-.25,z],...quiet})
      for (const s of signs) {
        sheet(w,'bow.loop.'+s,red,w.detail(8,5,3),w.detail(12,7,4),(u,v)=>{const q=(u-.5)*(.010+.018*sin(PI*v*.9)),a=v*PI*1.15;return [s*(.002+.030*sin(a*.86)),m.head-.052+q-.004*v,.013+.006*(1-cos(a))+.002*cos(u*9)]},{reverse:s<0,...quiet})
        sheet(w,'bow.end.'+s,red,4,w.detail(8,4,2),(u,v)=>[s*(.002+.020*v)+(u-.5)*(.010+.008*v),m.head-.054-.036*v,.015+.012*sin(v*2)+.0015*cos(u*12)],{...quiet})
      }
      pad(w,'bow.knot','cloth',red,[0,m.head-.052,.0165],[.006,.0065,.0045],{edge:.7,n:9,...quiet})
    }
  },
  spinningTop(w,b,m) {
    w.rig='top'
    const wood=0xc39a5c,R=m.radius,H=m.height,n=w.detail(80,28,16),bands=[tone(w,1,[0xa03a2e,0x2f5a86,0x3f6a48]),tone(w,2,[0xd2a13a,0xe5dcc3]),0x26364f],o={wear:.3,dirt:.1}
    spun(w,'peg','steel',0x8a8d88,[[0,0],[.0014,.0022],[.0028,.005],[.0032,.010]],{n:w.detail(48,16,8)})
    const y=m.belly
    // The paint and the raised beads stay inside the cone from tip to belly.
    const parts=[[wood,[.0032,.0095],[.006,.0115],[.013,.0196]],[bands[0],[.013,.0196],[.018,.0275]],[bands[1],[.018,.0275],[.023,.0338]],[bands[2],[.023,.0338],[R-.002,y-.002],[R,y]],[bands[1],[R,y],[R-.0012,y+.0045]],[bands[0],[R-.0012,y+.0045],[.0215,y+.0098]],[wood,[.0215,y+.0098],[.0110,y+.0125],[.0056,y+.0140],[.0046,y+.0170],[.0040,H-.010],[.0052,H-.004],[.0046,H-.001],[0,H]]]
    if (w.lod==='near') {
      // Rolled edges on the turned finger grip, with two narrow rebates.
      parts[6]=[wood,[.0215,y+.0098],[.0110,y+.0125],[.006,y+.0138],[.0053,y+.0143],
        [.0048,y+.0152],[.0046,y+.0170],[.0041,H-.011],[.0041,H-.009],
        [.0044,H-.007],[.0048,H-.0059],[.00445,H-.0057],[.00455,H-.0052],
        [.0051,H-.005],[.0053,H-.0036],[.0049,H-.0034],[.0049,H-.0029],
        [.00525,H-.0027],[.005,H-.0015],[.0046,H-.001],[.0036,H-.0004],[0,H]]
    }
    // Two unequal brush marks on the shoulder make the spin legible.
    const cream=new Color(0xffedb5),coat=new Color(bands[0])
    const mark=(u,r)=>{const a=u+(r-.025)*6;return a>.11&&a<.185||a>.215&&a<.24?cream:coat}
    parts.forEach(([c,...p],i)=>spun(w,'body.'+i,i%6?'paint':'wood',c,p,{n,own:i===5?mark:undefined,...o}))
    // Turning grooves cut the paint.
    if (w.lod==='near') for (const [r,h] of [[.013,.0196],[.023,.0338],[.0215,y+.0098]]) ring(w,'groove.'+h,'wood',0x5a3d22,[0,h,0],r,.0004,{n,sides:6})
    w.rig='fixed'
  },
}
export function emit(b,plan) {
  emitters[plan.kind](dressed(b),b,plan.measures)
}

function drawPaper(w,m) {
  // Half broadsheet folded once more, the fold towards the reader.
  const X=.150,Z=.110,c=[0xe3d9c1,0xddd2b8],lay=w.detail(14,8,4)
  for (let i=0;i<m.layers;i++) {
    const y=.0011+i*.0027,q=.0014*(rnd(w.seed,i)-.5)
    band(w,'fold.'+i,'paper',c[i%2],[[-Z+.002+i*.0012,y-.0004],...path(lay,t=>[mix(-Z*.9,Z-.004,t),y+.0006*sin(PI*t)]).slice(0,-1),[Z-.0045,y],...arc(Z-.0045,y+.0010,.0010,-PI/2,PI/2,w.detail(5,3,2)).slice(1),...path(lay,t=>[mix(Z-.006,-Z+.003+i*.0009,t),y+.0021+.0005*sin(PI*t)]).slice(1)],.0011,[-X+q,X-.001+q],{warp:([z,y,x],s)=>[x+.0006*sin(s*7+i),Math.max(0,y),z],...quiet,light:(s,q,e)=>e?.97:.82})
  }
  const top=.0011+3*.0027+.0021+.0006+.0003,lift=z=>top+.0005*sin(PI*limit((Z-.006-z)/(2*Z)))
  newsprint(w,'front',[2*X-.004,2*Z-.010],(x,y)=>[-X+.002+x,lift(-Z+.005+y),-Z+.005+y],1,true)
}
