import {stream} from '../random.js'
import {outlineAt,limeNotch,sinus,shortEar} from './blades.js'

// Each lobe has its own centre and two unequal radii. Round its union
// with the tapering blade so that the bays do not become saw teeth.
const lobes=[
  [.090,.046,.110,.19],[.224,.076,.20,.407],[.409,.097,.36,.49],
  [.617,.110,.39,.57],[.800,.086,.25,.49],[.917,.083,0,.427]
]
function oakWidth(t){
  let w=.028+.365*Math.max(0,Math.sin(Math.PI*t))**1.15
  for(const [centre,span,start,wide] of lobes){
    const y=(t-centre)/span
    if(Math.abs(y)>=1)continue
    const lobe=start+wide*Math.sqrt(1-y*y)
    w=Math.max(w,lobe)+Math.max(0,.085-Math.abs(w-lobe))**2/.34
  }
  return w
}
// The waxy upper face carries a highlight. On the lower face most
// light comes through the green tissue instead of reflecting off it.
export const leafFinish={backMix:.65,backRough:.86,backSpec:.018,faceSpec:.64,softSpec:.16,softRough:.115,
  fresh:[.69,1.14,.55],sky:.009,rim:.04,crown:.08,baseSpec:.012,glintStart:.945,f90:.12,
  slope:.34,blur:.06,filtered:.99,backFiltered:.97,overlap:.02}
export const leafType={oak:0,beech:1,lime:2,hornbeam:3}
export const closeOutline=(f,kind,t)=>kind==='oak'?oakWidth(t):outlineAt(f.outline,t)

const fract=x=>x-Math.floor(x)
const smooth=x=>x<=0?0:x>=1?1:x*x*(3-2*x)

// A fine, uneven fringe on beech. Lengths are fractions of a half width.
// Keep the signed distance to the blade separate for edge filtering.
export function fringe(x,y,h){
  const u=y*86+Math.sign(x)*.27+h*11
  const gap=Math.abs(fract(u+.17*Math.sin(2.31*u)+.09*Math.sin(4.3*u))-.5)
  return Math.max(0,1-7*gap)*(.019+.009*Math.sin(u*4.8))*smooth(24*y*(1-y))
}

export function margin(f,kind,x,y,h,refine=1){
  const a=Math.abs(x),side=Math.sign(x),turn=h*6.2832
  const w=y*(1-y),bend=.09+.055*Math.sin(turn*3)
  const sway=kind==='oak'?side*(.097*Math.sin(16*y+turn*5)+.043*Math.sin(27*y+turn))+.066*Math.sin(11*y+3*turn):side*.056*Math.sin(16*y+turn*5)
  const t=y+w*(x*bend-a*(kind==='oak'?.31:.43)+sway)
  const width=closeOutline(f,kind,t)
  const tooth=kind==='oak'?.006:kind==='beech'?.012:kind==='lime'?.031:.039
  const teeth=1-Math.abs(2*fract(y*27+.18*Math.sin(y*61+turn)+turn)-1)
  const ripple=Math.sin(23*y+3*turn+side*2)*.034+Math.sin(39*y+turn)*.017
  const bite=h>.84&&side===(h>.92?1:-1)?Math.sqrt(Math.max(0,1-((y-.23-.56*fract(17.3*h))/.039)**2))*.171:0
  if(kind==='lime'){
    const shift=shortEar*smooth(x/.42)*(1-y)**3
    const outer=outlineAt(f.outline,y-shift)*(1+ripple-teeth*tooth)-a-bite
    return Math.min(outer,(y-shift-limeNotch(a))*2)
  }
  const blade=width*(1+ripple-teeth*tooth)
  if(kind==='oak'||!refine)return blade-bite-a
  // Round off the root and tip of serrated blades without dulling the teeth.
  let close=blade*Math.sqrt(smooth(16*y))*smooth(32*(1-y))
  if(kind==='beech'){
    // An ovoid arc closes at both ends. The second factor turns only
    // the last few millimetres into a short, drawn-out point.
    const u=y+w*(x*.044+.035*Math.sin(turn)),u5=u*u*u*u*u
    const arc=2*Math.sqrt(Math.max(0,u*(1-u)*(1-u5*u5)))
    const scallop=.012*Math.sin(y*49+turn+2*side)+.007*Math.sin(y*31+turn*3)
    close=arc*(1.07-.14*u)*(1-.34*smooth((u-.83)/.17))*(1+scallop)
  }
  return blade+refine*(close-blade)-bite-a
}

// Metres normalized by blade size. The extra lift grows from the midrib
// towards the edge and changes phase from one side of the leaf to the other.
export function bladePoint(x,t,L,W,curl,h,arch=1){
  const a=Math.abs(x),turn=h*6.2832,side=Math.sign(x)
  const phase=16*t+turn+1.3*x,fold=.092+.027*Math.sin(6*t+turn)
  const wave=Math.sin(phase),roll=.045*Math.sin(4*t+turn)
  const lift=a*(fold+.041*wave)+x*roll
  const z=arch*W*lift-.30*L*t*curl*(1-arch+arch*t)
  const dx=-2*arch*(side*(fold+.041*wave)+roll+.0533*a*Math.cos(phase))
  const dy=.30*curl*(1-arch+arch*2*t)-arch*W/L*(a*(.162*Math.cos(6*t+turn)+.656*Math.cos(phase))+.18*x*Math.cos(4*t+turn))
  const lean=.078*Math.cos(turn)*t
  return {x:W*(x*.5+lean*t),y:t*L,z,dx,dy:dy-2*lean*dx*W/L}
}

// A small relief map per species. RG encode the transverse and longitudinal
// slope, B the optical thickness of the vein, A pigment and small lesions.
// The same samples drive the offline preview and the close material.
export const leafWidth=192,leafHeight=288
const charts=new Map()
export function veinChart(kind){
  if(charts.has(kind))return charts.get(kind)
  const W=leafWidth,H=leafHeight,r=stream(715+105*leafType[kind]),n=W*H
  const ridge=new Float32Array(n),sap=new Float32Array(n),tone=new Float32Array(n)
  const data=new Uint8ClampedArray(n*4)
  // Vary the pigment in islands at several scales, down to fine stipple.
  tone.fill(.5)
  for(const [step,weight] of [[48,.18],[18,.11],[7,.066],[3,.044],[1,.035]]){
    const stride=Math.ceil(W/step)+1
    const lattice=Float32Array.from({length:stride*(Math.ceil(H/step)+1)},()=>r.range(-weight,weight))
    for(let y=0;y<H;y++){
      const row=Math.floor(y/step)*stride,t=(y%step)/step
      for(let x=0;x<W;x++){
        const i=row+Math.floor(x/step),u=(x%step)/step
        tone[y*W+x]+=(1-t)*((1-u)*lattice[i]+u*lattice[i+1])+t*((1-u)*lattice[i+stride]+u*lattice[i+stride+1])
      }
    }
  }
  function line(a,b,width,strength){
    const ax=(a[0]+1)*.5*W,ay=a[1]*H,bx=(b[0]+1)*.5*W,by=b[1]*H
    const dx=bx-ax,dy=by-ay,d=Math.max(.001,dx*dx+dy*dy),extent=width*1.9
    const x0=Math.max(0,Math.floor(Math.min(ax,bx)-extent)),x1=Math.min(W,Math.ceil(Math.max(ax,bx)+extent))
    const y0=Math.max(0,Math.floor(Math.min(ay,by)-extent)),y1=Math.min(H,Math.ceil(Math.max(ay,by)+extent))
    for(let y=y0;y<y1;y++)for(let x=x0;x<x1;x++){
      const u=x+.5-ax,v=y+.5-ay,t=Math.min(1,Math.max(0,(dx*u+dy*v)/d))
      const q=((u-dx*t)**2+(v-dy*t)**2)/(width*width),k=y*W+x
      if(q>3.5)continue
      const value=strength*Math.exp(-1.45*q)
      sap[k]=Math.max(sap[k],value)
      ridge[k]=Math.max(ridge[k],value*(.48+.38*width))
    }
  }
  // Secondary veins climb towards the lobe tips, curve and fork before
  // reaching the margin. Lime fans several veins from close to the stalk.
  for(const side of [-1,1]){
    const count={oak:6,beech:8,lime:6,hornbeam:12}[kind]
    for(let k=0;k<count;k++){
      const start=(k+.54+r.range(-.16,.16))/count
      let base=.92*start,reach=1,rise=.108+.16*start
      if(kind==='oak'){
        const [to,,a,b]=lobes[k]
        reach=a+b;rise=Math.min(.18,.033+.20*to);base=to-rise+.075*reach
      }else if(kind==='lime'){
        base=sinus+[.00,.012,.032,.184,.38,.56][k]
        rise=[-.05,.12,.32,.36,.32,.28][k]
      }
      base+=r.range(-.012,.012)
      const curve=r.range(-.027,.023),point=t=>[side*reach*t,base+rise*(.72*t+.28*t*t)+Math.sin(Math.PI*t)*curve]
      let p=point(0)
      for(let j=1;j<=12;j++){
        const t=j/12,q=point(t)
        line(p,q,1.53-.72*t,.82-.37*t)
        if(j>2&&j<11){
          const end=point(t+r.range(.115,.21))
          end[1]+=(j%2?1:-1)*r.range(.022,.052)
          line(q,end,.78,.28)
        }
        p=q
      }
    }
  }
  const start=kind==='lime'?sinus:0,at=i=>start+(1-start)*i/24
  for(let i=0;i<24;i++)line([0,at(i)],[0,at(i+1)],2.96-.087*i,1-.012*i)
  // A few faded haloes and brown pinpricks. A second coordinate in the
  // shader moves these between leaves without shifting the veins.
  for(let j=0;j<28;j++){
    const u=r()*W,v=r()*H,size=.82+1.47*r()**2
    for(let y=Math.max(0,Math.floor(v-size*2));y<Math.min(H,v+size*2);y++)
      for(let x=Math.max(0,Math.floor(u-size*2));x<Math.min(W,u+size*2);x++){
        const d=Math.hypot(x-u,(y-v)*.83)/size,k=x+y*W
        if(d<.58)tone[k]=.04+d*.13
        else if(d<1.6)tone[k]=Math.max(tone[k],1-.26*(d-.72)**2)
      }
  }
  const h=k=>ridge[k]+tone[k]*.29
  for(let i=0;i<n;i++){
    const x=i%W,y=(i-x)/W
    data[i*4]=128+111*(h(x?i-1:i)-h(x+1<W?i+1:i))
    data[i*4+1]=128+111*(h(y?i-W:i)-h(y+1<H?i+W:i))
    data[i*4+2]=sap[i]*255;data[i*4+3]=tone[i]*255
  }
  const bytes=new Uint8Array(data.buffer)
  charts.set(kind,bytes)
  return bytes
}

// Mean over blade tissue (not the whole rectangular chart). Sample the
// moving pigment at the same offset as the shader. No new atlas or mip.
const means=new Map()
export function meanTissue(f,kind){
  if(means.has(kind))return means.get(kind)
  const map=veinChart(kind),W=leafWidth,H=leafHeight
  let rib=0,stain=0,count=0
  for(let y=1;y<H;y+=3)for(let x=1;x<W;x+=3){
    const h=fract(x*.618+y*.431),u=(x+.5)*2/W-1,v=(y+.5)/H
    if(margin(f,kind,u,v,h)<0)continue
    const i=Math.floor((u*.344+.354+h*.289)*W),j=Math.floor((v*.72+fract(h*3.127)*.28)*H)
    stain+=map[4*(i+W*j)+3];rib+=map[4*(x+W*y)+2];count++
  }
  const result={stain:stain/(255*count),rib:rib/(255*count)}
  means.set(kind,result)
  return result
}
