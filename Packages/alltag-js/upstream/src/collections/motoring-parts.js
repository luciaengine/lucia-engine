import { TAU, mix, path } from '../skin.js'
import { turned } from '../craft.js'
import { signs } from '../geometry.js'

const {sin,cos,PI,max,min,sqrt,abs,sign}=Math
export const black=0x17181a,chrome=0xc9ccca,dark=0x26282a,tyre=0x1d1d1e

/** Smooth monotone curve through [position, value] keys. */
export function track(keys) {
  const n=keys.length,d=[],t=[]
  for (let i=0;i<n-1;i++) d.push((keys[i+1][1]-keys[i][1])/(keys[i+1][0]-keys[i][0]))
  for (let i=0;i<n;i++) { const a=d[i-1],b=d[i];t.push(a===undefined?b:b===undefined?a:a*b<=0?0:2*a*b/(a+b)) }
  return x=>{
    if (x<=keys[0][0]) return keys[0][1]
    if (x>=keys[n-1][0]) return keys[n-1][1]
    let i=0;while (x>keys[i+1][0]) i++
    const h=keys[i+1][0]-keys[i][0],s=(x-keys[i][0])/h,u=1-s
    return keys[i][1]*(1+2*s)*u*u+t[i]*h*s*u*u+keys[i+1][1]*s*s*(3-2*s)-t[i+1]*h*s*s*u
  }
}
/**
 * Painted lower body from tail to nose. top, half and waist are curves along Z, the flanks bow
 * round the waist and are cut out round the wheels. Returns point(z,q,s) on the skin, q from the
 * sill (0) over the waist (.35) to the middle of the lid (1).
 */
export function hull(w,{paint,tail,nose,top,half,waist,sill,axles=[],arch=0,radius=0,edge=.42,tuck=.09,name='lacquer'}) {
  const low=z=>{ let y=sill;for (const a of axles) { const d=abs(z-a);if (d<arch) y=max(y,radius+sqrt(arch*arch-d*d)) }return y }
  const point=(z,q,s=1)=>{
    const W=half(z),m=waist(z),y0=min(low(z),m-.01)
    if (q<=.35) { const y=mix(y0,m,q/.35);return [s*W*(1-tuck*((m-y)/(m-sill+.001))**2),y,z] }
    const a=(q-.35)/.65*PI/2
    return [s*W*max(0,cos(a))**edge,m+(top(z)-m)*sin(a)**edge,z]
  }
  const cuts=new Set(path(w.detail(34,16,7),t=>mix(tail,nose,t)))
  for (const a of axles) if (arch) for (const x of path(w.detail(18,10,6),t=>a-arch*cos(PI*t))) cuts.add(x)
  const zs=[...cuts].filter(z=>z>=tail&&z<=nose).sort((a,b)=>a-b).filter((z,i,l)=>!i||z-l[i-1]>.004),n=w.detail(15,9,5)
  const qs=[...path(3,t=>.35*t),...path(n,t=>.35+.65*(.5-.5*cos(PI*t))).slice(1)],row=[...qs.map(q=>[q,-1]),...qs.slice(0,-1).reverse().map(q=>[q,1])]
  const at=(z,i)=>{ const [q,s]=row[i],p=point(z,q,s);return [...p,p[2]/.28,(p[0]+p[1])/.28,1] }
  const o={wear:.05,dirt:(x,y)=>.05+.35*max(0,1-(y-sill)/.35)}
  w.skin('hull',name,paint,row.length-1,zs.length-1,(u,v,i,j)=>at(zs[j],i),{reverse:true,...o})
  for (const [id,z] of [['tail',tail],['nose',nose]]) w.skin('hull.'+id,name,paint,row.length-1,1,(u,v,i)=>{ const p=at(z,i),c=[0,sill,z];return [mix(c[0],p[0],v),mix(c[1],p[1],v),z,p[0]/.28,p[1]/.28,1] },{centre:true,reverse:id==='tail',...o})
  // Dark wheel houses, their rolled lips and the floor.
  for (const a of axles) if (arch) for (const s of signs) {
    const W=half(a),k=w.detail(18,10,6),ring=t=>[radius+arch*sin(PI*t),a-arch*cos(PI*t)]
    w.skin('house.'+a+'.'+s,'rubber',black,k,1,(u,v)=>{const [y,z]=ring(u);return [s*mix(W*.995,W-.30,v),y,z,u*4,v,.7]},{reverse:s<0})
    w.skin('house.wall.'+a+'.'+s,'rubber',black,k,1,(u,v)=>{const [y,z]=ring(u);return [s*(W-.30),mix(sill-.06,y,v),mix(a,z,v),u*4,v,.6]},{reverse:s>0})
    if (w.lod!=='far') w.sweep('lip.'+a+'.'+s,name,paint,path(k,t=>{const z=a-arch*.997*cos(PI*t),p=point(z,0,s);return [p[0]*1.003,p[1],z]}),.009,{n:w.detail(6,4,3),wear:.05})
  }
  w.b.box('underside','rubber',[0,sill+.03,(tail+nose)/2],[2*half((tail+nose)/2)-.62,.10,nose-tail-.12],{color:black,radius:.01})
  /** Fine shut line on the skin through [z,q] points. */
  const line=(id,s,pts,r=.0032,color=0x0c0d0e,slot='rubber')=>{ if (w.lod!=='far') w.sweep(id,slot,color,path(w.detail(14,7,3),t=>{const f=t*(pts.length-1),i=min(pts.length-2,Math.floor(f)),[a,b]=pts[i],[c,d]=pts[i+1],p=point(mix(a,c,f-i),mix(b,d,f-i),s);return p}),r,{n:4,cap:false,wear:0,dirt:0}) }
  return {point,line,low}
}
/**
 * Glass house on the belt: front and rear screens, side bays, roof. foot and crown are
 * [rear z, front z], wide [half at the belt, half at the roof]. bays are [from, to, solid].
 */
export function cabin(w,b,{paint,belt,roof,foot,crown,wide,bays,rear='glass',post=.028,bulge=.05,crownRise=.05,lining=0x3a3a3a,glass=0x3d4745,seats=[]}) {
  const P=(s,f,v)=>[s*mix(wide[0],wide[1],v),mix(belt,roof,v),mix(mix(foot[0],crown[0],v),mix(foot[1],crown[1],v),f)]
  const n=w.detail(10,5,3),o={wear:.04,dirt:.05}
  const pane=(id,name,color,A,push,lo,hi,flip,l=[.03,.97])=>w.skin(id,name,color,n,w.detail(5,3,2),(u,v)=>{
    const p=A(mix(lo,hi,u),mix(l[0],l[1],v)),k=(1-(2*u-1)**2)*.6+.4*(1-(2*v-1)**2);return [p[0]+push[0]*k,p[1],p[2]+push[2]*k,u*3,v*2,1]
  },{reverse:flip,wear:0,dirt:0})
  const bar=(id,from,to,r=[post,post*.8],k=1,off=[0,0,0])=>w.sweep(id,'lacquer',paint,path(k===1?1:w.detail(10,5,3),t=>{const c=off.map(x=>x*(1-(2*t-1)**2));return from.map((x,i)=>mix(x,to[i],t)+c[i])}),r,{n:w.detail(9,6,4),...o})
  for (const s of signs) {
    for (const [i,[f0,f1,solid]] of bays.entries()) pane('side.'+s+'.'+i,solid?'lacquer':'window',solid?paint:glass,(f,v)=>P(s,f,v),[s*.012,0,0],f0,f1,s>0,solid?[-.04,1.02]:undefined)
    for (const f of [0,...bays.slice(1).map(x=>x[0]),1]) if (f===0||f===1||!bays.find(x=>x[0]===f)?.[2]) bar('post.'+s+'.'+f,P(s,f,-.04),P(s,f,1),f===0||f===1?[post,post*1.1]:[post*.6,post])
    bar('cant.'+s,P(s,-.004,1),P(s,1.004,1),[post,post],2,[s*.012,0,0]);bar('belt.'+s,P(s,0,0),P(s,1,0),[.012,.014])
  }
  const screen=(f)=>(u,v)=>{const p=P(1,f,v);return [mix(-p[0],p[0],u),p[1],p[2]]}
  pane('screen.front','window',glass,screen(1),[0,0,bulge],0,1,false)
  pane('screen.rear',rear==='glass'?'window':'lacquer',rear==='glass'?glass:paint,screen(0),[0,0,-bulge*.7],0,1,true,rear==='glass'?undefined:[-.04,1.02])
  for (const [f,q] of [[1,bulge],[0,-bulge*.7]]) for (const v of [0,1]) bar('header.'+f+'.'+v,P(-1,f,v),P(1,f,v),v?[post,post]:[.016,.016],2,[0,0,q])
  // Roof with a soft crown. The band inside darkens the edge of the lining.
  const N=w.detail(16,8,4),M=w.detail(16,8,4),lid=(u,v,h)=>{const x=2*u-1,z=2*v-1,p=P(1,v,1),k=(1-abs(x)**3.2)*(1-abs(z)**3.2),e=bulge*(1-x*x);return [x*(p[0]+post*.5),roof+post*.55+h+crownRise*k,p[2]+(z>0?e*z:e*.7*z),u*4,v*6,1]}
  w.skin('roof','lacquer',paint,N,M,(u,v)=>lid(u,v,0),{reverse:true,...o})
  w.skin('roof.lining','cloth',lining,N,M,(u,v)=>{const p=lid(u,v,-.03);p[1]-=.01;return p},{wear:0,dirt:0})
  // The tub shows only above the belt: a dark tray, seat backs and the wheel.
  w.skin('tray','rubber',black,1,1,(u,v)=>{const p=P(1,v,.06);return [mix(-p[0],p[0],u),belt+.046,p[2],u*3,v*3,.8]},{reverse:true})
  if (w.lod!=='far') {
    for (const [i,[x,z,h,q=.21]] of seats.entries()) w.skin('seat.'+i,'cloth',lining,w.detail(12,8,5),w.detail(6,4,2),(u,v)=>{const a=u*TAU,r=sqrt(max(0,1-max(0,(v-.7)/.3)**2)),e=t=>sign(t)*abs(t)**.5;return [x+q*r*e(cos(a)),belt+h*(v>.7?.7+.3*sin((v-.7)/.3*PI/2):v),z-.06*v-.05*r*e(sin(a)),u*3,v*2,.9]},{seam:true})
  }
  return {P}
}
/** Tyre on a pressed disc or cast rim, axle along X at the origin of the rig. */
export function roadWheel(w,id,x,R,s,{width=.17,rim=R*.62,cap=chrome,disc=0xb9bcbb,spokes=0,z=0}) {
  const h=width/2,at=[x,0,z],n=w.detail(44,24,12),k=(list)=>s>0?list:list.map(([r,q])=>[r,-q]).reverse()
  turned(w,id+'.tyre','rubber',tyre,[[rim,-h*.82],[R*.90,-h],[R*.985,-h*.72],[R,-h*.35],[R,h*.35],[R*.985,h*.72],[R*.90,h],[rim,h*.82]],{at,axis:'x',crisp:false,n,wear:.1,dirt:.3})
  turned(w,id+'.rim',spokes?'steel':'lacquer',disc,k([[rim*1.02,h*.80],[rim*.95,h*.84],[rim*.90,h*.45],[rim*.86,h*.30]]),{at,axis:'x',n,wear:.1})
  turned(w,id+'.back','rubber',black,k([[rim*1.02,h*.10],[0,h*.08]]),{at,axis:'x',n:w.detail(28,16,8)})
  if (spokes) for (let i=0;i<spokes;i++) { const a=i/spokes*TAU;w.sweep(id+'.spoke.'+i,'steel',disc,[[x+s*h*.62,cos(a)*rim*.10,z+sin(a)*rim*.10],[x+s*h*.66,cos(a)*rim*.55,z+sin(a)*rim*.55],[x+s*h*.42,cos(a)*rim*.93,z+sin(a)*rim*.93]],t=>[.014,mix(.030,.022,t)],{n:w.detail(8,5,4),normal:[1,0,0],cap:false}) }
  else turned(w,id+'.disc','lacquer',disc,k([[rim*.88,h*.36],[rim*.74,h*.62],[rim*.58,h*.50],[rim*.36,h*.46]]),{at,axis:'x',crisp:false,n,wear:.1})
  turned(w,id+'.cap','steel',cap,k([[rim*(spokes?.20:.40),h*.42],[rim*(spokes?.19:.36),h*.74],[rim*.18,h*.88],[0,h*.90]]),{at,axis:'x',crisp:false,n:w.detail(28,16,8),wear:.05})
  turned(w,id+'.inner','rubber',black,k([[0,-h*.5],[rim*1.01,-h*.5]]),{at,axis:'x',n:w.detail(28,16,8)})
}
/** Round lamp looking along +Z (or -Z with d -1) with a bright bowl, bezel and lens. */
export function lamp(w,id,[x,y,z],r,{d=1,depth=r*1.1,shell=chrome,slot='steel',lens=0xe9efe9,flat=false}={}) {
  const f=l=>(d>0?l:l.map(([a,q])=>[a,-q]).reverse()),at=[x,y,z],n=w.detail(28,16,9)
  if (!flat) turned(w,id+'.bowl',slot,shell,f([[0,-depth],[r*.55,-depth*.82],[r*.9,-depth*.35],[r,0]]),{at,axis:'z',crisp:false,n,wear:.05})
  turned(w,id+'.bezel','steel',chrome,f([[r,-.006],[r*1.06,.004],[r*1.02,.014],[r*.9,.014]]),{at,axis:'z',n,wear:.05})
  turned(w,id+'.lens','enamel',lens,f([[r*.93,.010],[r*.6,.010+r*.12],[0,.010+r*.17]]),{at,axis:'z',crisp:false,n,wear:0,dirt:.05,light:(u,q)=>.72+.28*(1-q/r)+.05*sin(u*TAU*9)})
}
