import {Triangle} from 'three'
import {antlers} from './stag-rack.js'
import {clamp,smooth,TAU} from './frame.js'
import {vec,bell,section,mix,blend} from './stag-shape.js'
import {neckAt,neckEdge} from './stag-body.js'
import {skull,face,eye,eyeFrame,ear,earAxis,HEAD,EAR,EYE,IRIS,LID,JAW,NAPE,THROAT,COLLAR} from './stag-skeleton.js'

const {sin,cos,abs,min,max,sqrt,acos,PI,pow}=Math
const inverse=skull.clone().invert()

// Dental axis, lower jaw, bridge and half width. Extra stations describe
// the orbit, the change in slope at the nasals and the overhanging pad.
const profile=[
  [-.054,-.02,-.018,.002],[-.041,-.06,.023,.043],[-.017,-.104,.063,.064],
  [.012,-.131,.085,.075],[.038,-.145,.102,.08],[.067,-.147,.111,.083],
  [.097,-.143,.105,.085],[.124,-.136,.095,.084],[.149,-.129,.086,.0855],
  [.171,-.122,.0795,.0865],[.19,-.116,.0745,.083],[.212,-.11,.07,.077],
  [.236,-.104,.066,.072],[.263,-.098,.0625,.0655],[.293,-.092,.0595,.0575],
  [.316,-.089,.058,.053],[.34,-.088,.0565,.051],[.361,-.09,.0555,.0525],
  [.378,-.09,.053,.055],[.391,-.083,.051,.0565],[.401,-.068,.048,.0565],
  [.411,-.05,.043,.0545],[.419,-.0425,.035,.048],
  [.4255,-.033,.021,.034],[.428,-.012,-.007,.002]
]
export const mouth=x=>-.053+.012*smooth(.276,.406,x)-.002*bell((x-.337)/.032,0)
export const eyeRadius=({x,y})=>Math.hypot((x-.15)/.033,(y-.021+.087*(x-.15))/.021)
const jawWeight=(x,y)=>smooth(-.004,-.043,y-mouth(x))*smooth(.031,.158,x)*smooth(.418,.398,x)

// The hair line dips between the wings (Mohr, 1918, fig. 3). Only
// a narrow, damp cleft reaches the upper lip at the midline.
export function nosePad({x,y,z},noise=0) {
  const side=abs(z)
  const top=.031-.013*smooth(.022,.056,side)-.01*max(0,1-side/.026)
  const bottom=-.0385+.0305*smooth(.018,.049,side)
  return smooth(.395,.411,x+noise)*smooth(top+.007,top-.004,y-noise)
    *smooth(bottom-.006,bottom+.003,y+.64*noise)
}

// From the inner canthus down the shallow sulcus into the preorbital
// pouch. The same curve guides the skin, the pigment and the hairs.
export function glandLine(x) {
  const t=clamp((x-.174)/.044)
  return .0152-.027*t-.0019*sin(TAU*t)
}
export const glandDepth=x=>smooth(.173,.193,x)*smooth(.22,.203,x)

function width([x,lo,hi,r],y) {
  const h=clamp(2*(y-lo)/(hi-lo)-1,-1,1)
  const orbit=bell((x-.15)/.023,(y-.021)/.013)
  const rim=bell((Math.hypot((x-.147)/.036,(y-.02)/.026)-1)/.56,0)
  const brow=bell((x-.143)/.04,(y-.05)/.013)
  // Flat masseter with a hard lower turn. The arch under the orbit
  // continues into the taper of the maxilla above the mouth.
  const jaw=smooth(-.015,.047,x)*smooth(.203,.115,x)
  const cheek=bell((x-.099-.26*(y+.072))/.046,(y+.07)/.052)
  const angle=bell((x-.104)/.052,(h+.7)/.17)
  const temple=bell((x-.084)/.039,(y-.033)/.042)
  const arch=y+.021+.152*(x-.151)+1.08*(x-.167)**2
  const hollow=bell((x-.217)/.052,(arch-.019)/.022)
  const ridge=bell((x-.181)/.089,arch/.018)
  const flat=bell((x-.262)/.086,(y-.011)/.029)
  const nasal=bell((x-.301)/.081,(h-.746)/.187)
  const pad=smooth(.359,.396,x)*smooth(-.056,-.026,y)
  const seam=y-mouth(x),lip=bell((x-.356)/.075,0)*smooth(.409,.384,x)
  const groove=lip*(.0056*bell(seam/.0028,0)-.0018*bell((seam-.005)/.004,0))
  const w=r*(1+.033*h)+.0125*cheek+.014*brow-.007*orbit+.008*rim-.006*hollow+.007*ridge
    -.007*temple+.0115*angle-.005*flat+.004*nasal-groove
    -.008*bell((x-.324)/.082,(y+.069)/.015)-.003*bell((x-.165)/.044,(arch+.032)/.024)
  return max(.0001,w)*pow(max(0,1-h*h),.406-.137*jaw+.046*flat-.094*pad)
}

function faceAt(x,y,s,extra=0) {
  let i=0
  while(i<profile.length-2&&profile[i+1][0]<x)i++
  const t=(x-profile[i][0])/(profile[i+1][0]-profile[i][0])
  const z=width(section(profile,(i+t)/(profile.length-1)),y)
  return face(x,y,s*(z+extra))
}

// Sample a runnel on the same cross-sections as the chin. Flow from
// the side of the lower lip to the lowest hairs at the front. Build
// these paths once so a seek needs only two bind points per drop.
export function chinTrail(start,end,side) {
  const trail=[]
  for(let i=0;i<=24;i++){
    const t=i/24,f=t*t*(2-t)
    const row=section(profile,mix(start,end,f)/(profile.length-1))
    const x=row[0],y=row[1]+.016*abs(side)*(1-f)**2.7+.00014
    const z=Math.sign(side)*width(row,y)
    trail.push({point:face(x,y,z),weight:jawWeight(x,y)})
  }
  return trail
}

// The skin of the cheek leaves the skull along an oblique line from
// the poll to the throat latch, then crosses to the neck.
function latch(a) {
  const h=cos(a)
  return h>0?.044-.061*h:.044+.046*h*h-.033*h
}
// Skull, two rings of the neck and their edge. A vertex keeps the four
// largest shares. The fifth is never more than a few hundredths.
function strongest(neck,station,h) {
  const i=min(8,Math.floor(station)),next=station-i,edge=neckEdge(h),ridge=(h>0?NAPE:THROAT)+i-1
  const rows=[[HEAD,1-neck],[i+1,neck*(1-edge)*(1-next)],[i+2,neck*(1-edge)*next],
    [ridge,neck*edge*(1-next)],[ridge+1,neck*edge*next]].sort((a,b)=>b[1]-a[1]).slice(0,4)
  const sum=rows.reduce((n,row)=>n+row[1],0)
  return rows.flatMap(([bone,share])=>[bone,share/sum])
}
function track(x) {
  let i=0
  while(i<profile.length-2&&profile[i+1][0]<x)i++
  // Invert the interpolated stations with a few secant steps.
  let t=(i+(x-profile[i][0])/(profile[i+1][0]-profile[i][0]))/(profile.length-1)
  for(let k=0;k<4;k++)t+=(x-section(profile,t)[0])/(section(profile,t+.002)[0]-section(profile,t-.002)[0])*.004
  return t
}

// Ease the groove behind the jaw. The collar and the front of the cheek
// stay where they are.
function relaxFold(g,grid,drape) {
  const end=drape+g.count(7,3,1),n=grid[0].length,p=vec(),sum=vec()
  for(let step=0;step<g.count(13,5,2);step++){
    const next=[]
    for(let i=0;i<=end;i++)for(let j=0;j<n;j++){
      const id=grid[i][j],near=[grid[i+1][j],grid[i][(j+1)%n],grid[i][(j+n-1)%n]]
      near.push(i?grid[i-1][j]:id)
      sum.setScalar(0)
      for(const k of near)sum.add(p.fromArray(g.pos,3*k))
      const t=.5*smooth(-1,3,i)*smooth(end+1,end-5,i)
      next.push(id,p.fromArray(g.pos,3*id).lerp(sum.multiplyScalar(.25),t).clone())
    }
    for(let i=0;i<next.length;i+=2)next[i+1].toArray(g.pos,3*next[i])
  }
}

function cranium(g) {
  g.mark('face')
  const sides=g.count(30,16,9),drape=g.count(20,8,4),common=drape+g.count(23,8,4)
  // Leave two windows in the last few rings for the nasal passages.
  const rear=common+g.count(30,13,7),front=rear+g.count(18,7,4),rows=front+g.count(2,1,1)
  const top=g.count(3,2,1),bottom=g.count(18,9,6)
  const seam=Math.round(.65*sides),start=Array.from({length:sides+1},(_,k)=>track(latch(k*PI/sides)))
  const grid=[],join=[],first=g.indices.length
  for(let i=0;i<=rows;i++){
    const ring=[]
    for(let j=0;j<2*sides;j++){
      const s=j<sides?1:-1,k=min(j,2*sides-j)
      if(i>rear&&i<front&&k>top&&k<bottom){ring.push(-1);continue}
      const t=i<=common?mix(start[k],.417,max(0,i-drape)/(common-drape)):
        i<=rear?mix(.417,.762,(i-common)/(rear-common)):
        i<front?mix(.762,.982,(i-rear)/(front-rear)):mix(.982,1,(i-front)/(rows-front))
      const u=clamp(1-(i+1)/(drape+1))
      const row=section(profile,t-.055*u),[x,lo,hi]=row
      const line=acos(clamp(2*(mouth(x)-lo)/(hi-lo)-1,-.95,.95))
      const soft=smooth(.213,.282,x)*smooth(.418,.397,x)
      // One shared line of vertices closes the lips. The jaw moves below
      // this seal, including when the throat draws in a mouthful of water.
      const v=k<seam?(seam-k)/seam:(k-seam)/(sides-seam)
      const compressed=(k<seam?-line:PI-line)*pow(v,1.38)
      const a=mix(k*PI/sides,line+compressed,soft)
      let y=mix(lo,hi,.5+.5*cos(a)),fold=0
      // Draw the existing cheek rows together on either side of the
      // gland. Its upper lip is fuller than the lower one. Both run
      // back into the cheek before reaching the end of the groove.
      const bank=g.count(13,7,4)-k,d=abs(bank)
      if(x>.165&&x<.231&&d<4){
        const pull=smooth(.165,.18,x)*smooth(.231,.214,x)
        const offset=[0,.00164,.0057,.014][d]*(1+.58*g.level)
        const f=[1,1,.86,.54][d]*g.count(1,.78,.26)*pull
        y=mix(y,glandLine(x)+Math.sign(bank)*offset,f)
        fold=(bank===0?-.00144:bank===1?.00052:bank===-1?.00021:0)
          *g.count(1,.52,.17)*glandDepth(x)
      }
      const z=s*(width(row,y)+fold)
      const cleft=.0024*smooth(.39,.426,x)*bell(z/.0067,(y+.022)/.023)
      const p=face(x-cleft,y,z)
      if(!u){ring.push(g.vertex(p,blend(HEAD,JAW,jawWeight(x,y))));continue}
      // Cross from the cheek to the side of the neck. The last fifth
      // lies on the neck itself and carries on its change of section.
      // The nape is four times as long as the cheek and bends ring by ring.
      const h=cos(a),nape=smooth(.05,.9,h)
      const f=smooth(0,.8-.25*nape,u),station=mix(7.25+1.5*nape,COLLAR,u)
      p.lerp(neckAt(station,a*s),f)
      g.nape[g.pos.length/3]=smooth(0,1,u)
      ring.push(g.vertex(p,strongest(smooth(-.05,.82-.37*nape,u),station,h)))
    }
    const last=grid[i-1]
    if(i>rear&&i<=front){
      for(let j=0;j<2*sides;j++){
        const next=(j+1)%(2*sides),k=min(j,2*sides-1-j)
        if(k>=top&&k<bottom)continue
        g.tri(last[j],last[next],ring[j])
        g.tri(last[next],ring[next],ring[j])
      }
    }else if(i)g.bridge(last,ring)
    else if(g.collar)g.bridge(g.collar,ring)
    else g.cap(ring,neckAt(COLLAR,0).add(neckAt(COLLAR,PI)).multiplyScalar(.5),COLLAR+1,true)
    if(i===rows)g.cap(ring,face(.4264,-.0105),HEAD)
    grid.push(ring)
  }
  if(g.collar)relaxFold(g,grid,drape)
  // Roll the actual edges of two openings into the nasal passages.
  // The parametric grid curves from the side to the front of the pad.
  for(const s of [-1,1]){
    const last=[],angles=[]
    function edge(i,j) {
      last.push(grid[i][s>0?j:2*sides-j])
      const u=(i-rear)/(front-rear),v=(j-top)/(bottom-top)
      const p=vec().fromArray(g.pos,3*last.at(-1)).applyMatrix4(inverse)
      if(p.y>mouth(p.x)+.003)join.push(last.at(-1))
      const gridAngle=Math.atan2(.479-v,u-.56)
      const theta=Math.atan2((p.y+.002)*2.19,p.x-abs(p.z)-.37)-gridAngle
      angles.push(gridAngle+.65*Math.atan2(sin(theta),cos(theta)))
    }
    for(let i=front;i>rear;i--)edge(i,top)
    for(let j=top;j<bottom;j++)edge(rear,j)
    for(let i=rear;i<front;i++)edge(i,bottom)
    for(let j=bottom;j>top;j--)edge(front,j)
    nostril(g,s,last,angles,join)
  }
  roundPad(g,first,join)
}

// Relative radius and relief in metres, from the wing to the dark recess.
const alarFold=[
  [1.109,0],[1,.00086],[.91,.00157],[.803,.00155],
  [.693,.00051],[.565,-.00263],[.39,-.012]
]
function nostril(g,s,last,angles,join) {
  const rings=g.count(7,4,2)
  for(let i=0;i<rings;i++){
    const t=g.level===2?.171+.59*i:i/(rings-1),ring=[]
    g.mark(t<.45?'wing':'nostril')
    const [radius,relief]=section(alarFold,t)
    for(let j=0;j<angles.length;j++){
      // The opening narrows towards the cheek and rolls around the nose.
      const a=angles[j],u=radius*cos(a),v=radius*sin(a)
      // The forward rim keeps the end of the measured snout. Behind
      // it the upper lip curls down around a narrow, lateral tail.
      const tail=smooth(.12,-.97,u),roll=smooth(.14,.79,t)
      const adj=relief*.71-.0065*u*u-.0012*v*v
      const x=.418+.016*u+adj-.0032*tail
      const z=.046-.0175*u+adj+tail*(.0011-.0016*roll)
      const turn=.0048*bell((u+.18)/.327,(v+.63)/.72)*smooth(.98,.51,t)*smooth(.72,.32,u)-.0021*tail*tail
      const y=.0045+.0052*u-.0118*u*u+.0148*v*(1+.58*u-.045*tail)+s*.00052+turn
      const p=face(x,y,s*z)
      if(i===0&&g.level===0){
        p.lerp(vec().fromArray(g.pos,3*last[j]),.51)
        const q=p.clone().applyMatrix4(inverse)
        const base=faceAt(q.x,q.y,s)
        if(s*(base.z-p.z)>0)p.lerp(base,.87)
      }
      g.alar[g.pos.length/3]=t
      ring.push(g.vertex(p,HEAD))
    }
    if(i<g.count(2,1,1))join.push(...ring)
    g.bridge(last,ring,s<0)
    last=ring
  }
  g.cap(last,face(g.level===2?.41:.402,.001,s*(g.level===2?.04:.032)),HEAD,s<0)
}

// Share the change of curvature across the rectangular cut and the
// outer lip of each nostril. The oral seam and inner folds stay fixed.
function roundPad(g,first,join) {
  const links=new Map()
  for(const id of join)links.set(id,[])
  const {indices,pos}=g
  for(let i=first;i<indices.length;i+=3)for(let k=0;k<3;k++)
    links.get(indices[i+k])?.push(indices[i+(k+1)%3])
  const shift=vec(),p=vec(),v=vec()
  const next=join.map(()=>vec())
  for(let step=0;step<g.count(7,4,2);step++){
    for(let i=0;i<join.length;i++){
      const id=join[i]
      p.fromArray(pos,id*3)
      shift.setScalar(0)
      let total=0
      for(const j of links.get(id)){
        v.fromArray(pos,j*3).sub(p)
        const weight=1/max(.002,v.length())
        shift.addScaledVector(v,weight)
        total+=weight
      }
      next[i].copy(p).addScaledVector(shift,.61/total)
    }
    for(let i=0;i<join.length;i++)next[i].toArray(pos,join[i]*3)
  }
}

function whiskers(g,s){
  if(g.level===2)return
  g.mark('whisker')
  const count=g.count(21,8)
  for(let i=0;i<count;i++){
    const x=.33+.059*(.5+.5*sin(25.64*i+3*s)),y=-.035+.014*cos(5.5*i)
    const p=faceAt(x,y,s,-.001),w=.00023+.00009*sin(17*i)
    const f=.5+.4*cos(41*i+s)
    const v=p.clone().add(vec(.013*sin(i*13.4),-.005-.015*f,s*(.009+.017*f)))
    g.tube([[...p.toArray(),w],[...v.toArray(),.000075]],g.count(2,1),3,HEAD,(q,t)=>{
      q.x+=.00059*sin(PI*t)
      q.z+=s*.0011*sin(PI*t)
    })
  }
}

// A 0.56 mm rise above the globe at the apex. Both height and slope
// join the sphere continuously at the edge, including during a blink.
const globe=.026,aperture=.019,rise=.00056
// Half angles of the open lids, from the middle of the globe.
const upper=.52,lower=.46
function orbit(g,i) {
  const s=i?1:-1,c=eye(s),{u,v,n}=eyeFrame(s)
  const at=(x,y,z)=>c.clone().addScaledVector(u,x).addScaledVector(v,y).addScaledVector(n,z)
  const steps=g.count(28,16,9)
  // Concentric sections on a corneal dome. The pupil is elongated in
  // the local horizon, independently of the direction of the snout.
  let last
  const iris=[[.0258,.0258],[.0236,.0236],[.0212,.0212],[.019,.019],[.0165,.0165],[.0135,.0125],
    [.0116,.007],[.0107,.0034],[.006,.0021]]
  for(let k=0;k<iris.length;k++){
    if(g.level===2&&[1,3,5,6,8].includes(k))continue
    const [a,b]=iris[k],ring=[]
    g.mark(k<4?'sclera':k<7?'iris':'pupil')
    for(let j=0;j<steps;j++){
      const d=j*TAU/steps,x=a*cos(d),y=b*sin(d)
      const r2=x*x+y*y,z=sqrt(globe*globe-r2),dome=max(0,1-r2/(aperture*aperture))
      const slope=1/z+4*rise*dome/(aperture*aperture)
      const normal=n.clone().addScaledVector(u,x*slope).addScaledVector(v,y*slope).normalize()
      const id=g.vertex(at(x,y,z+rise*dome*dome),IRIS+i)
      g.cornea.push([id,x/aperture,y/aperture,normal])
      ring.push(id)
    }
    if(last)g.bridge(last,ring,s<0)
    last=ring
  }
  g.cornea.push([g.pos.length/3,0,0,n])
  g.cap(last,at(0,0,globe+rise),IRIS+i,s<0)
  // Keep the spacing at the wet edge and upper fold. The remaining
  // rows turn under the cheek, where the skin hides the extra samples.
  const rows=g.count([0,1,2,3,4,5,6,8,10,13],[0,1,2,3,4,5],[0,1,2,3])
  // A large, slightly oval opening. The outer corner is round and the
  // nasal one a little tighter. Both close before they enter the skin.
  // The same curve roots the lashes.
  const opening=a=>{
    const t=min(1,abs(a)/(a>0?.84:.83))
    return pow(1-t*t,a>0?.55:.5)
  }
  const slope=a=>-.12*a-.035*smooth(.39,.91,a)
  for(const sign of [-1,1]){
    const bone=LID+2*i+(sign<0?1:0)
    let prev
    const wet=sign<0&&g.level<2
    for(const k of wet?[0,.021*rows.at(-1),...rows.slice(1)]:rows){
      const ring=[],t=k/rows.at(-1)
      // Resolve the silhouette and wet edge, not the hidden return.
      const cols=g.count(k<=1?64:k===2?32:16,16,8)
      for(let j=0;j<=cols;j++){
        const b=2*j/cols-1
        // Closer columns near both corners, where the margins turn.
        const a=.45*b+.55*sin(.5*PI*b),corner=smooth(.74,1,abs(a)),x=(.0249+.00083*corner)*a
        // End the glistening edge where the two rims meet.
        const foldEnd=smooth(-.74,-.82,a)
        g.mark(wet&&t<.023&&foldEnd<1?'waterline':t<(wet?.115:.19)?'rim':'lid')
        const height=sqrt(.02675**2-x*x),open=sign>0?upper:-lower
        // Bring the wet edges together before the fold disappears under the skin.
        const gap=opening(a)*(1-foldEnd*smooth(.15,.03,t))
        const theta=open*gap+slope(a)+sign*.69*t
        // The rim stands on the eye with a visible edge. The upper lid
        // is thicker and folds once more below the ridge of the brow.
        const thick=(sign>0?.0031:.0019)*smooth(0,.17,t)*smooth(.968,.63,abs(a))
        const fold=(sign>0?.0023:.001)*bell((t-.46)/.13,0)
        const bead=wet&&t<.023?(k?.00018:-.00022)*gap*(.81+.19*sin(9*a+s)):0
        const r=height+thick-fold+bead
        const y=r*sin(theta),z=r*cos(theta)+.0012*sin(PI*t)
        const p=at(x,y,z)
        // Blend the lid back onto the bony orbital margin.
        const q=at(.042*a,sign*(.012+.023*sqrt(1-a*a)),.011).applyMatrix4(inverse)
        p.lerp(faceAt(q.x,q.y,s,-.0045),smooth(.16,1,t))
        // Carry the shared corner a millimetre onto the temple. Keep its
        // height over the globe so the sclera cannot peek past the fold.
        if(j===0&&t<.35){
          const base=g.pos.length
          g.guide.push([base,p.x],[base+1,p.y],[base+2,p.z])
          p.addScaledVector(u,-.001*smooth(.35,.11,t))
        }
        const join=max(smooth(.145,.425,t),.9*smooth(.7,.86,a),.9*smooth(-.74,-.88,a))
        if(join)g.margins.push([g.pos.length/3,join])
        // Each lid rolls in proportion to its opening. The corners stay
        // on the skull, so a blink cannot pull the skin away from them.
        const fixed=max(smooth(-.86,-1,a),smooth(.15,.82,t),min(.97,1-opening(a)))
        ring.push(g.vertex(p,blend(bone,HEAD,fixed)))
      }
      if(prev)g.bridge(prev,ring,sign*s<0,false)
      prev=ring
    }
    if(sign>0&&g.level<2){
      g.mark('lash')
      const groups=g.level?[2,3,2,3,2]:[2,3,4,2,4,3,2,4,3,3,2,2]
      for(let j=0;j<groups.length;j++)for(let k=0;k<groups[j];k++){
        const spread=k-(groups[j]-1)/2
        const a=1.41*(j+.45+.21*sin(4.4*j+s))/groups.length-.79+.026*spread
        const x=.0249*a,theta=upper*opening(a)+.033+slope(a)
        const r=sqrt(.02675**2-x*x)+.00129*smooth(1,.72,abs(a))
        const p=at(x,r*sin(theta),r*cos(theta)),wave=sin(14.1*j+3.4*k+s)
        const len=(.0118+.0022*wave+.0016*cos(9*j))*(1-.42*a*a)
        const sweep=-.32+.41*a+.074*spread
        const width=(g.level?.00044:.00027)+.000063*wave
        const hold=blend(bone,HEAD,1-opening(a))
        const root=g.vertex(p.clone().addScaledVector(u,-width),hold)
        g.vertex(p.clone().addScaledVector(u,width),hold)
        if(!g.level){
          const mid=p.clone().addScaledVector(n,.49*len).addScaledVector(v,-.167*len).addScaledVector(u,.44*sweep*len)
          g.vertex(mid.clone().addScaledVector(u,-width*.62),hold)
          g.vertex(mid.addScaledVector(u,width*.62),hold)
          g.bridge([root,root+1],[root+2,root+3],s<0,false)
        }
        const tip=g.vertex(p.addScaledVector(n,len).addScaledVector(v,(-.25+.108*wave)*len).addScaledVector(u,sweep*len),hold)
        g.tri(tip-2,tip-1,tip,s<0)
      }
    }
  }
  g.mark('glint')
  g.tube([[...at(-.0052,.0042,.025).toArray(),.00074],
    [...at(-.0052,.0042,.02572).toArray(),.00062]],1,g.count(9,6,4),EYE+i)
}

// A curled leaf with a rolled rim. Both sides share the edge and the
// inner surface is concave, including at the shadowed base of the ear.
function pinna(g,i) {
  const s=i?1:-1,p=ear(s)
  const axis=earAxis(s)
  const front=vec(.87,.026,s*.644).projectOnPlane(axis).normalize()
  const across=vec().crossVectors(axis,front).normalize()
  const steps=g.count(32,12,7),n=g.count(32,14,8)
  const shape=[[-.012,.014,.014,0],[.017,.027,.023,.002],[.046,.032,.031,.004],
    [.078,.046,.037,.003],[.116,.0575,.038,.001],[.153,.0585,.034,-.002],
    [.19,.053,.028,-.005],[.222,.0425,.021,-.0075],[.247,.0295,.014,-.009],
    [.265,.017,.0085,-.01],[.2755,.0065,.004,-.0105],[.2785,.0008,.001,-.0108]]
  let last
  for(let k=0;k<=steps;k++){
    const [x,w,h,b]=section(shape,k/steps),ring=[]
    const center=p.clone().addScaledVector(axis,x).addScaledVector(front,b)
    for(let j=0;j<n;j++){
      const a=j*TAU/n,y=cos(a),v=sin(a)
      const inner=pow(max(0,y),1.42)*smooth(-.004,.058,x)*smooth(.278,.232,x)
      const base=bell((x-.051)/.054,0),rim=bell((abs(v)-.889)/.154,(y-.38)/.52)
      const fold=base*s*v
      const ridge=bell((v*s-.38-3.1*(x-.06))/.216,(x-.058)/.049)
      const curl=h*(y-1.84*inner+.34*v*v+.151*rim+.37*fold+.16*fold*inner+.44*ridge*inner)
      const width=w*(v*(1-.39*base*max(0,y))+.106*s*inner+.087*sin(PI*x/.278)*s)
      const q=center.clone().addScaledVector(front,curl).addScaledVector(across,width)
      g.ear[g.pos.length/3]=[k/steps,y,v]
      g.mark(y>.14?'earInside':'ear')
      ring.push(g.vertex(q,EAR+i))
    }
    if(last)g.bridge(last,ring)
    if(!k||k===steps)g.cap(ring,center,EAR+i,!k)
    last=ring
  }
}

export function buildHead(g) {
  cranium(g)
  // The gland now lies in the cheek. Keep its landmark at the end of
  // the closed skin, before the separate whiskers and eye surfaces.
  g.mark('gland')
  for(let i=0;i<2;i++){
    const s=i?1:-1
    whiskers(g,s)
    orbit(g,i)
    pinna(g,i)
    antlers(g,s)
  }
}

// Project lid margins and the flared bases of the pedicles onto the
// actual cheek and forehead triangles. Match the interpolated skin at
// the join while leaving the wet rim and moving edge free to blink.
export function blendFace(g,geo) {
  const {normal,position,color,uv}=geo.attributes
  // An area-weighted vertex normal would pinch at the long pupil
  // triangles and put a second, stationary lens in the reflection.
  for(const [i,x,y,slope] of g.cornea){
    normal.setXYZ(i,slope.x,slope.y,slope.z)
    uv.setXY(i,x,y)
  }
  const part=g.regions.findIndex(region=>region.name==='face')
  const start=g.regions[part].start,end=g.regions[part+1].start
  // The first face vertex can be the last corner of a collar triangle.
  const index=geo.index.array,first=3*Math.floor(index.findIndex(i=>i>=start)/3)
  const tri=new Triangle(),p=vec(),near=vec(),weights=vec(),tmp=vec(),result=vec()
  for(const [i,amount,reach=.018] of g.margins){
    if(!amount)continue
    p.fromBufferAttribute(position,i)
    let best=reach**2,at=-1
    for(let k=first;k<index.length&&index[k]<end;k+=3){
      tri.a.fromBufferAttribute(position,index[k])
      if(tri.a.distanceToSquared(p)>(reach+.039)**2)continue
      tri.b.fromBufferAttribute(position,index[k+1])
      tri.c.fromBufferAttribute(position,index[k+2])
      tri.closestPointToPoint(p,near)
      const d=near.distanceToSquared(p)
      if(d<best&&tri.getBarycoord(near,weights)){best=d;at=k;result.copy(weights)}
    }
    if(at<0)continue
    const f=amount*smooth(reach,.003,sqrt(best))
    for(const attr of [normal,color]){
      near.fromBufferAttribute(attr,i).multiplyScalar(1-f)
      for(let j=0;j<3;j++)near.addScaledVector(tmp.fromBufferAttribute(attr,index[at+j]),f*result.getComponent(j))
      if(attr===normal)near.normalize()
      attr.setXYZ(i,near.x,near.y,near.z)
    }
  }
}
