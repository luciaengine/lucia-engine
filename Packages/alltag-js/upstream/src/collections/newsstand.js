import { signs } from '../geometry.js'
import { TAU, mix, path, rnd } from '../skin.js'
import { beam, tone, oak, pine } from '../craft.js'
import { dressed, placed, quads, lettering, measure, setText, rod, wire } from '../still.js'

const {sin,cos,PI,atan2}=Math,gilt=0xc09a4a,ink=0x2a2826,news=0xded5be
const cloths=[0x5c2723,0x27402f,0x24324c,0x4c3422,0x6b5b34,0x33303a,0x74492b,0x8a7c5c,0x3d5250,0x7d2f2a]
const titles=['JOURNAL','ECHO','GLOBUS','TRIBUNE','MERKUR','REVUE','PANORAMA','URANIA']

/** Many sharp boxes as one part. Each entry is [x0, y0, z0, x1, y1, z1]. */
function bricks(w,id,name,color,list,light) {
  quads(w,id,name,color,list.flatMap(([x,y,z,X,Y,Z])=>[
    [[x,y,Z],[X,y,Z],[X,Y,Z],[x,Y,Z]],[[X,y,z],[x,y,z],[x,Y,z],[X,Y,z]],[[X,y,Z],[X,y,z],[X,Y,z],[X,Y,Z]],
    [[x,y,z],[x,y,Z],[x,Y,Z],[x,Y,z]],[[x,Y,Z],[X,Y,Z],[X,Y,z],[x,Y,z]],[[x,y,z],[X,y,z],[X,y,Z],[x,y,Z]]]),light?{light:q=>light(Math.floor(q/6))}:{})
}
/** Rectangle on a printed plane. map(x,y) has x to the right and y upwards. */
const patch=(map,x,y,X,Y,k=0)=>[map(x,y,k),map(X,y,k),map(X,Y,k),map(x,Y,k)]
const pick=(w,k,list)=>list[Math.floor(rnd(w.seed,k)*list.length)]

/** One upright volume: spine at z 0 facing +Z, t thick, h high, d deep, left edge at x 0. */
function volume(w,id,[t,h,d],key) {
  const R=n=>rnd(w.seed,key*31+n),color=tone(w,key*31,cloths),c=.0024,plain=R(1)>.72,far=w.lod==='far'
  if (far) return bricks(w,id,'cloth',color,[[0,0,-d,t,h,0]])
  const bulge=Math.min(.004,t*.16),n=w.detail(6,3,1),arc=path(n,f=>[f*t,-bulge+bulge*sin(PI*f)])
  bricks(w,id+'.boards','cloth',color,[[0,0,-d,c,h,-bulge],[t-c,0,-d,t,h,-bulge]])
  quads(w,id+'.spine','cloth',color,arc.slice(1).flatMap(([x,z],i)=>{const [a,b]=arc[i];return [[[a,0,b],[x,0,z],[x,h,z],[a,h,b]],[[a,h,b],[x,h,z],[x,h,-bulge-c],[a,h,-bulge-c]]]}))
  bricks(w,id+'.leaves','paper',tone(w,key*31+2,[0xd9c9a4,0xe4d6b6,0xcdbb93]),[[c,.003,-d+.004,t-c,h-.004,-bulge-c]])
  const on=(y,k=.0004)=>x=>{const f=x/t;return [x,y,-bulge+bulge*sin(PI*f)+k]}
  const strip=(y,Y)=>path(n-1,k=>k).map((_,i)=>[on(y)(i*t/n),on(y)((i+1)*t/n),on(Y)((i+1)*t/n),on(Y)(i*t/n)])
  const lines=plain?[.10,.90]:[.06,.075,.30,.64,.82,.925,.94]
  quads(w,id+'.bands','brass',gilt,lines.flatMap(f=>strip(f*h,f*h+.0013)))
  if (!plain&&t>.02) quads(w,id+'.label','cloth',pick(w,key*31+3,[0x1d1a18,0x6a221e,0x1f3527]),strip(.655*h,.805*h))
  if (w.lod==='near') {
    const word=pick(w,key*31+4,['ATLAS','REISEN','BRIEFE','LYRIK','ROMANE','OPERA','HISTORIA','FLORA']),size=Math.min(.0075,t*.42),along=t<.03||plain
    const span=along?Math.min(1,.42*h/measure(word,size)):Math.min(1,.78*t/measure(word,size))
    quads(w,id+'.title','brass',gilt,lettering(word,size*span,{map:(x,y)=>along?on(h*(plain?.55:.47)+x,.0006)(t/2-y+size*span/2):on(h*.73+y-size*span/2,.0008)(t/2+x),weight:.17}))
  }
}
function bookRow(w,m) {
  const L=m.length/2,z=m.depth/2;let x=-L,i=0;const end=L-m.pile-.012
  while (x<end-.012) {
    const R=n=>rnd(w.seed,i*13+n+50),t=Math.min(mix(.013,.044,R(1)**1.4),end-x),h=i===3?m.height:mix(.165,.228,R(2)),d=i===0?m.depth:mix(.115,.16,R(3))
    // A thin last volume leans on its neighbour if its tipped head still fits.
    const a=.16,base=x+.001+h*.94*sin(a),lean=end-x-t<.05&&t<.03&&base+t*cos(a)<=end
    if (lean) {placed(w,[base,0,z-R(4)*.008],[0,0,a],()=>volume(w,'book.'+i,[t,h*.94,d],i+1));break}
    placed(w,[x,0,z-(i?R(4)*.012:0)],[0,0,0],()=>volume(w,'book.'+i,[t-.0006,h,d],i+1));x+=t;i++
  }
  // The pile lies on its side with the spines to the front.
  let y=0;for (let k=0;k<4;k++) {const t=mix(.018,.036,rnd(w.seed,k+700)),h=k?mix(.15,m.pile,rnd(w.seed,k+710)):m.pile,a=k?(rnd(w.seed,k+720)-.5)*.10:0
    placed(w,[L-m.pile+(k?(m.pile-h)*.5+.004:0),y+t,z-.004-(k?.004:0)],[0,a,-PI/2],()=>volume(w,'pile.'+k,[t-.0006,h,mix(.115,.15,rnd(w.seed,k+730))],k+60));y+=t}
}

/** Front page of a folded newspaper on the plane y=0, head towards -Z. */
function front(w,id,[W,H],key) {
  const map=(x,y,k=0)=>[x-W/2,.0004+k*.0002,-H/2+y],list=[],bar=(x,y,X,Y)=>list.push([map(x,Y),map(X,Y),map(X,y),map(x,y)]),far=w.lod==='far'
  if (far) return
  const word=pick(w,key,titles),size=Math.min(.026,.026*W*.86/measure(word,.026));list.push(...lettering(word,size,{map:(x,y)=>map(W/2+x,.040-y),weight:.18}))
  bar(.012,.047,W-.012,.0478);bar(.012,.0535,W-.012,.0541)
  const cols=4,g=.005,cw=(W-.024-g*(cols-1))/cols,cut=rnd(w.seed,key+1)>.5
  for (let c=0;c<cols;c++) {const x=.012+c*(cw+g);let y=.060
    if (cut&&(c===1||c===2)) {if (c===1) {bar(x,y,x+2*cw+g,y+.001);bar(x,y+.071,x+2*cw+g,y+.072);quadsPicture(w,id+'.cut',(a,b,k)=>map(x+a*(2*cw+g),y+.070-b*.068,k+1),key,true)}y+=.078}
    while (y<H-.03) {const h=Math.min(H-.010-y,.05+.05*rnd(w.seed,key+c*7+y*900));bar(x+cw*.1,y,x+cw*.9,y+.0024);list.push(...setText(w,key*3+c*11+Math.round(y*1e3),[cw,h-.008],w.lod==='near'?.0036:.0072,(a,b)=>map(x+a,y+.0075-b),{ink:.32}));y+=h}}
  quads(w,id+'.print','paper',0x3f3c38,list)
}
/** Little townscape in the unit square: sky, ground, houses with roofs, a tower or trees. map(x,y,layer). */
function scene(w,key,map) {
  const R=n=>rnd(w.seed,key*19+n),sky=[],ground=[],wall=[],dark=[],q=(l,x,y,X,Y,k)=>l.push(patch(map,x,y,X,Y,k)),base=mix(.22,.36,R(1))
  q(sky,.02,base,.98,.98,1);q(ground,.02,.02,.98,base,1);let x=.02
  while (x<.96) {const i=Math.round(x*50),W=mix(.12,.26,R(i+3)),X=Math.min(.98,x+W),h=base+mix(.14,.36,R(i+4));q(wall,x,base,X,h,2);const e=Math.min(.95,h+.10);dark.push([map(x,h,3),map(X,h,3),map(X-(X-x)*.3,e,3),map(x+(X-x)*.3,e,3)])
    if (w.lod==='near') for (let a=x+.03;a<X-.03;a+=.05) q(dark,a,h-.09,a+.022,h-.04,3);x=X+(R(i+5)>.7?.08:0)}
  if (R(2)>.45) {const c=mix(.25,.75,R(6));q(wall,c-.05,base,c+.05,.74,4);dark.push([map(c-.06,.74,4),map(c+.06,.74,4),map(c+.004,.94,4),map(c-.004,.94,4)])}
  if (R(7)>.4) for (const s of [0,1]) {const c=mix(.12,.88,R(8+s));dark.push([map(c-.07,base*.8,4),map(c+.07,base*.8,4),map(c+.045,base+.20,4),map(c-.045,base+.20,4)])}
  return {sky,ground,wall,dark}
}
const moods=[{sky:0xc8c0aa,ground:0x8d7f68,wall:0xa59276,dark:0x574939},{sky:0xb4c3c8,ground:0x8b8a64,wall:0xb08c74,dark:0x4c4f44},{sky:0xd3c3a4,ground:0x7d8462,wall:0xb9a386,dark:0x6d4236}]
function quadsPicture(w,id,map,key,grey) {
  const s=scene(w,key,map),m=grey?{sky:0xb9b2a2,ground:0x8a8478,wall:0x96907f,dark:0x46423c}:moods[key%3];for (const k of Object.keys(s)) quads(w,id+'.'+k,'paper',m[k],s[k])
}
function paperBoard(w,m) {
  const L=m.length/2,D=m.depth/2,rise=m.back-m.front,a=atan2(rise,m.depth-.04),len=Math.hypot(rise,m.depth-.04)
  const wood=(id,p,q,size,side,key,tones=oak,o={})=>beam(w,id,p,q,size,{side,key,color:tone(w,key,tones),rough:.0004,...o})
  for (const i of signs) w.skin('cheek.'+i,'wood',tone(w,i+3,oak),1,1,(u,v)=>[i*(L-.018),mix(0,mix(m.front,m.back,u)-.012,v),mix(D-.02,-D+.02,u),u*2,v*.4],{reverse:i<0})
  wood('rear',[-L+.018,m.back/2-.008,-D+.026],[L-.018,m.back/2-.008,-D+.026],[m.back-.016,.014],[0,1,0],9)
  placed(w,[0,(m.front+m.back)/2,0],[a,0,0],()=>{
    for (let i=0;i<4;i++) wood('board.'+i,[-L+.004,-.009,-len/2+(i+.5)*len/4],[L-.004,-.009,-len/2+(i+.5)*len/4],[len/4-.0015,.018],[0,0,1],i+12,pine)
  })
  wood('lip',[-L,.040,D-.009],[L,.040,D-.009],[.078,.018],[0,1,0],20)
  placed(w,[0,(m.front+m.back)/2,0],[a,0,0],()=>{
    for (let r=0;r<2;r++) for (let c=0;c<m.columns;c++) {
      const key=r*10+c+30,R=n=>rnd(w.seed,key*7+n),n=2+Math.floor(R(1)*4),t=.0065,W=.222,H=.30,x=(c-(m.columns-1)/2)*.241,z=r?-.125:.125,y=r?0:.0004,sheets=[]
      for (let k=0;k<n;k++) {const dx=(rnd(w.seed,key*7+k+20)-.5)*.007,dz=(rnd(w.seed,key*7+k+40)-.5)*.008;sheets.push([x+dx-W/2,y+k*t,z+dz-H/2,x+dx+W/2,y+(k+.86)*t,z+dz+H/2])}
      const top=sheets.at(-1);bricks(w,'pile.'+r+'.'+c,'paper',tone(w,key,[news,0xe5dcc6,0xd6cbb0]),sheets,k=>.86+.14*(k===n-1))
      const {frame}=w;placed(w,[(top[0]+top[3])/2,top[4],(top[2]+top[5])/2],[0,0,0],()=>front(w,'front.'+r+'.'+c,[W,H],key));w.frame=frame
    }
  })
}

const covers=[0x8f3f34,0x35495a,0xab8a48,0x55614a,0xd3c4a2,0x67424f,0x96603f,0x3d5551]
function magazineSteps(w,m) {
  const L=m.length/2,D=m.depth/2,n=m.tiers,wood=(id,p,q,size,side,key,tones=oak,o={})=>beam(w,id,p,q,size,{side,key,color:tone(w,key,tones),rough:.0005,...o})
  const step=(m.depth-.05)/n,rise=(m.height-.30)/(n-1)
  // Stepped cheeks, one board below each tier.
  for (const i of signs) for (let t=0;t<n;t++) wood('cheek.'+i+'.'+t,[i*(L-.009),0,D-(t+.5)*step-.014],[i*(L-.009),t*rise+.17,D-(t+.5)*step-.014],[step-.0006,.018],[0,0,1],i*7+t+20)
  for (let t=0;t<n;t++) {
    const y=t*rise+.035,z=D-t*step-.022;wood('shelf.'+t,[-L+.018,y,z-step/2],[L-.018,y,z-step/2],[step,.014],[0,0,1],t+40,pine);wood('lath.'+t,[-L+.002,y+.034,z+.011],[L-.002,y+.034,z+.011],[.030,.010],[0,1,0],t+46)
    const back=y+.26,a=.19;wood('back.'+t,[-L+.018,y+.13,z-step+.004],[L-.018,y+.13,z-step+.004],[.25,.010],[0,1,0],t+52,pine)
    for (let c=0;c<m.each;c++) {
      const key=t*10+c+80,R=q=>rnd(w.seed,key*7+q),W=.188,H=mix(.250,.262,R(1)),x=(c-(m.each-1)/2)*.198+(R(2)-.5)*.006,col=pick(w,key*7+3,covers),count=1+Math.floor(R(4)*4)
      placed(w,[x,y+.0075,z-.004],[-a,0,(R(5)-.5)*.02],()=>{
        bricks(w,'issue.'+t+'.'+c,'paper',0xd8ccb2,[[-W/2,0,-.004*count,W/2,H-.001,-.0008]]);const map=(u,v,k=0)=>[(u-.5)*W,v*H,k*.0003];quads(w,'cover.'+t+'.'+c,'paper',col,[patch(map,0,0,1,1,0)])
        if (w.lod==='far') return
        const pale=col===0xd3c4a2?0x6a2f28:pick(w,key*7+6,[0xe9dfc4,0xf0e6cc,0xdccb9f]),word=pick(w,key*7+7,titles),size=Math.min(.024,.024*W*.80/measure(word,.024))
        quads(w,'title.'+t+'.'+c,'paper',pale,[...lettering(word,size,{map:(p,q)=>map(.5+p/W,.86+q/H,2),weight:.20}),...[[.05,.965,.95,.972],[.05,.825,.95,.832],[.05,.03,.95,.037]].map(q=>patch(map,...q,1))]);quads(w,'mount.'+t+'.'+c,'paper',0xe9dfc4,[patch(map,.09,.09,.91,.79,1)])
        quadsPicture(w,'art.'+t+'.'+c,(p,q,k)=>map(.11+p*.78,.105+q*.67,k+1),key)
      })
    }
  }
}

// Six small colour prints. Work in a 100 by 100 picture area between
// the paper margins. Each successive wash sits a few microns forward.
function postcard(w,key,scene,map) {
  const washes=new Map(),R=i=>rnd(w.seed,key*11+i)
  const [sky,haze,land,ground,ink,accent]=[
    [0x73b4c5,0xc3d7c8,0x487785,0x22638c,0x142946,0xb63124], // regatta
    [0x437aa0,0x91aebe,0x586579,0x7d9952,0x183f38,0xc34c31], // high pass
    [0xf8b76e,0xf28153,0x80505a,0x317581,0x21394a,0xae3029], // lighthouse
    [0x89b4c7,0xf2d49a,0x41604e,0xe3aa45,0x483239,0xbd4328], // mill
    [0xd9bf95,0xf3d296,0x77907a,0x488b9b,0x294457,0x9f4f32], // viaduct
    [0x6da7bb,0xb9d3c7,0x486454,0x2a7081,0x2b3643,0xba432b]  // quay
  ][scene]
  const paper=0xffefcf,point=(x,y,k)=>map(.052+x*.00896,.123+y*.0083,k)
  let k=0
  function brush(color,ax,ay,bx,by,cx,cy,dx,dy) {
    if (!washes.has(color)) washes.set(color,[])
    k++
    washes.get(color).push([point(ax,ay,k),point(bx,by,k),point(cx,cy,k),point(dx,dy,k)])
  }
  const rect=(col,x,y,X,Y)=>brush(col,x,y,X,y,X,Y,x,Y)
  const peak=(col,x,y,h,r)=>brush(col,x-r,y,x+r,y,x+.5,y+h,x-.5,y+h)
  const fir=(x,y,h)=>{
    peak(ink,x,y,h,h*.23)
    if (w.lod==='near') peak(ink,x,y+h*.32,h*.79,h*.193)
  }
  const evening=R(14)<.32
  rect(evening?0xcc8f80:sky,0,0,100,100)
  const sun=scene===2?23:(R(15)<.5?14:72)+R(1)*12
  // An ellipse on the tall stock prints as a circle.
  for (let i=0;i<6;i++) {
    const l=PI*i/6,r=PI*(i+1)/6,x=10*sin(l),X=10*sin(r),y=81-7.5*cos(l),Y=81-7.5*cos(r)
    brush(paper,sun-Math.max(.15,x),y,sun+Math.max(.15,x),y,sun+Math.max(.15,X),Y,sun-Math.max(.15,X),Y)
  }
  brush(evening?0xefbc81:haze,0,28,100,28,100,58,0,64)
  brush(land,0,22,100,22,100,51+5*R(2),0,37)
  rect(ground,0,0,100,32)
  if (scene===0) {
    const x=45+R(3)*10
    rect(ink,x,16,x+1.6,81)
    brush(paper,x-37,25,x-2,25,x-2,78,x-4,76)
    brush(accent,x+3,23,x+33,27,x+5,68,x+3,71)
    brush(ink,x-31,14,x+23,14,x+38,21,x-39,21)
    brush(paper,x-25,8,x+13,9,x+19,11,x-18,11)
  } else if (scene===1) {
    const x=42+R(3)*12
    peak(land,x,29,60,40)
    brush(paper,x-15,67,x+15,67,x+.5,89,x-.5,89)
    brush(haze,x-3,60,x+17,28,x+37,28,x,85)
    brush(ground,0,0,100,0,100,24,0,42)
    fir(16,12,48);fir(30,8,27);fir(86,5,50)
    rect(paper,48,13,70,25);peak(accent,59,25,11,15);rect(ink,55,13,61,21)
  } else if (scene===2) {
    brush(ink,18,0,100,0,100,19,57,27)
    brush(paper,50,21,76,21,70,70,56,70)
    brush(accent,53,43,73,43,72,54,54,54)
    rect(ink,51,70,75,73);rect(ink,55,73,71,82);rect(paper,59,73,67,81)
    peak(accent,63,82,9,13);rect(ink,61,29,65,35)
  } else if (scene===3) {
    brush(accent,0,2,100,11,100,21,0,7)
    brush(paper,29,21,67,21,59,62,37,62);peak(ink,48,62,11,17)
    rect(ink,43,21,53,36)
    for (let i=0;i<4;i++) {
      const a=i*PI/2+.38+R(4)*.35,c=cos(a),s=sin(a)
      const blade=(u,v)=>[48+u*c-v*s,60+.76*(u*s+v*c)]
      brush(ink,...blade(0,0),...blade(46,0),...blade(46,8),...blade(11,2))
    }
  } else if (scene===4) {
    rect(accent,0,19,100,51);rect(ink,0,51,100,55)
    for (let i=0;i<3;i++) {
      const x=18+32*i
      rect(ground,x-12,18,x+12,32)
      brush(land,x-12,32,x+12,32,x+11,40,x-11,40)
      brush(land,x-11,40,x+11,40,x+6,45,x-6,45)
    }
    fir(8,21,31);fir(86,17,56)
  } else {
    for (let i=0;i<4;i++) {
      const x=14+24*i,h=46+R(i+3)*17+(i===1?10:0)
      rect(i===1?haze:paper,x-11,28,x+11,h)
      peak(accent,x,h,i===1?18:10,12)
      for (const j of [-7,2]) rect(ink,x+j,h-9,x+j+4,h-4)
    }
    rect(ink,0,24,100,28);rect(ink,35,12,37,44)
    brush(accent,19,9,49,9,59,16,12,16)
  }
  if (w.lod==='near') for (let i=0;i<7;i++) {
    const x=R(5+i)*79,y=2+R(12+i)*16
    brush(i%3?paper:ink,x,y,x+16,y+.5,x+18,y+1,x+5,y+1.5)
  }
  for (const [color,list] of washes) quads(w,'card.'+key+'.'+color,'paper',color,list)
}

function postcardStand(w,m) {
  const black=0x23272a,h=m.half,b=m.bottom,t=m.top,r=.0042
  for (let i=0;i<3;i++) {const a=PI/2+i*TAU/3,at=(d,y)=>[d*cos(a),y,d*sin(a)];wire(w,'foot.'+i,'paint',black,[at(.018,.30),at(.05,.17),at(.13,.10),at(.21,.055),at(m.foot-.014,.012)],.009,{n:w.detail(9,6,4)});w.sweep('toe.'+i,'paint',black,[at(m.foot-.014,0),at(m.foot-.014,.010)],.016,{n:w.detail(12,8,5)});wire(w,'scroll.'+i,'paint',black,[at(.02,.24),at(.075,.235),at(.095,.19),at(.07,.165),at(.055,.185)],.005,{n:w.detail(7,5,3)})}
  w.sweep('post','paint',black,[[0,.10,0],[0,t+.04,0]],.012,{n:w.detail(12,8,5)});w.sweep('collar','brass',gilt,[[0,b-.055,0],[0,b-.030,0]],.022,{n:w.detail(16,10,6)})
  w.sweep('finial','brass',gilt,path(w.detail(10,6,4),f=>[0,t+.035+f*(m.height-t-.035),0]),f=>.004+.020*sin(PI*Math.min(1,.12+f*.88)),{n:w.detail(16,10,6)})
  w.rig='rack'
  for (const i of signs) for (const j of signs) rod(w,'corner.'+i+'.'+j,'paint',black,[i*h,b,j*h],[i*h,t,j*h],r)
  for (const y of [b,t]) for (const i of signs) {rod(w,'rim.x.'+i+'.'+y,'paint',black,[-h,y,i*h],[h,y,i*h],r);rod(w,'rim.z.'+i+'.'+y,'paint',black,[i*h,y,-h],[i*h,y,h],r);rod(w,'spoke.'+i+'.'+y,'paint',black,[-h,y,-i*h],[h,y,i*h],r*.8)}
  const p=(t-b)/m.rows,W=.098,H=.142
  for (let f=0;f<4;f++) placed(w,[0,0,0],[0,f*PI/2,0],()=>{
    const boxes=[],holders=[]
    for (let q=0;q<m.rows;q++) {const y=b+q*p+.010;holders.push([-h+.002,y+.018,h+.0035,h-.002,y+.022,h+.0065],[-h+.002,y-.002,h-.012,h-.002,y,h+.0065])
      for (let c=0;c<m.columns;c++) {
        const key=f*100+q*10+c+300,x=(c-1)*.106
        const map=(u,v,k=0)=>[x+(u-.5)*W,y+v*H,h+.002-v*.011+k*.000012]
        const face=k=>[map(0,0,k),map(1,0,k),map(1,1,k),map(0,1,k)],front=face(0),back=face(-55)
        boxes.push(front,[...back].reverse())
        for (let i=0;i<4;i++) {const j=(i+1)%4;boxes.push([back[i],back[j],front[j],front[i]])}
        // A complete set in each pair of rows, staggered as the rack turns.
        if (w.lod!=='far') postcard(w,key,(c+3*q+2*Math.floor(q/2)+5*f)%6,map)
      }}
    quads(w,'cards.'+f,'paper',0xe8dfc8,boxes);bricks(w,'holders.'+f,'paint',black,holders)
  })
  w.rig='fixed'
}

function cigarBoxes(w,m) {
  const L=m.length/2,D=m.depth/2,[W,H,Q]=m.box,wood=(id,p,q,size,side,key,tones=oak,o={})=>beam(w,id,p,q,size,{side,key,color:tone(w,key,tones),rough:.0004,...o})
  wood('step.low',[-L,.009,D-.09],[L,.009,D-.09],[.18,.018],[0,0,1],1);wood('step.high',[-L,m.step+.007,-D+.095],[L,m.step+.007,-D+.095],[.19,.018],[0,0,1],2);wood('riser',[-L+.004,m.step/2,-.004],[L-.004,m.step/2,-.004],[m.step-.004,.014],[0,1,0],3);wood('rear',[-L+.004,m.step/2,-D+.012],[L-.004,m.step/2,-D+.012],[m.step-.002,.014],[0,1,0],4)
  for (let r=0;r<2;r++) for (let i=0;i<m.columns;i++) {
    const key=r*10+i+20,R=n=>rnd(w.seed,key*7+n),y=r?m.step+.0165:.0185,z=r?-.082:.092,x=(i-1)*.243+(R(1)-.5)*.006,c=.004,cedar=tone(w,key,[0x9a6a44,0x8d5c3a,0xa87850]),mood=pick(w,key*7+2,[0x8f2f28,0x2f5a48,0x2f4668,0xa07c3c])
    placed(w,[x,y,z],[0,(R(3)-.5)*.05,0],()=>{
      const a=W/2,q=Q/2;bricks(w,'box.'+key,'wood',cedar,[[-a,0,-q,a,c,q],[-a,c,q-c,a,H,q],[-a,c,-q,a,H,-q+c],[-a,c,-q+c,-a+c,H,q-c],[a-c,c,-q+c,a,H,q-c]])
      const label=(map,id,s)=>{quads(w,id,'paper',0xe6d7ae,[patch(map,.03,.05,.97,.95,1)]);if (w.lod==='far') return;quads(w,id+'.field','paper',mood,[patch(map,.06,.10,.94,.90,2)]);const word=pick(w,key*7+4,['CORONA','HABANA','FLOR FINA','REGALIA','AROMA']),k=Math.min(s,s*.72/measure(word,s)*W);quads(w,id+'.word','paper',mood===0xa07c3c?0x5a1f1a:0xe2c27a,[...lettering(word,k,{map:(p,e)=>map(.5+p/W,.5+(e-k/2)/(id.startsWith('lid')?Q:H),4),weight:.18}),patch(map,.10,.17,.90,.20,3),patch(map,.10,.80,.90,.83,3)])}
      label((u,v,k)=>[(u-.5)*W,v*H,q+k*.0002],'end.'+key,.016)
      placed(w,[0,H,-q+c/2],[-.22,0,0],()=>{bricks(w,'lid.'+key,'wood',cedar,[[-a,0,-c,a,Q,0]]);label((u,v,k)=>[(u-.5)*W,v*Q,k*.0002],'lid.label.'+key,.030)})
      // A lower layer fills the box, the upper one has gaps.
      const n=11,rr=(W-2*c-.002)/n/2,left=4+Math.floor(R(5)*7)
      if (w.lod==='far') return bricks(w,'cigars.'+key,'cloth',0x5a3b24,[[-a+c,c,-q+c,a-c,H-.012,q-c]])
      for (const l of [0,1]) for (let k=0;k<(l?left:n);k++) {const X=-a+c+.001+rr*(2*k+1),Y=c+rr+l*rr*2,col=tone(w,key*50+l*20+k,[0x5e3c24,0x6b472c,0x523420]);w.sweep('cigar.'+key+'.'+l+'.'+k,'cloth',col,path(w.detail(6,3,1),f=>[X,Y,mix(q-c-.003,-q+c+.006,f)]),f=>rr*(.62+.38*sin(PI*Math.min(1,.18+f*.9))),{n:w.detail(8,5,3)});if (w.lod==='near'&&(l||k>=left)) w.sweep('ring.'+key+'.'+l+'.'+k,'paper',pick(w,key,[0xb03a2c,0xc49a42]),[[X,Y,.030],[X,Y,.020]],rr*1.03,{n:8,caps:false})}
    })
  }
}
const emitters={bookRow,paperBoard,magazineSteps,postcardStand,cigarBoxes}
export function emit(b,plan) {
  emitters[plan.kind](dressed(b),plan.measures)
}
