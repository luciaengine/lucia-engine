import { signs, stations, cedar, walnut, moss, ash, clamp } from './frame.js'

export function floor(f,x,z,y,l,w,endInset=0) {
  // Unbroken joists under the seams. The boards seat 8 mm into the top of each joist.
  const beams=stations(z-w/2+.11,z+w/2-.11,Math.max(1,Math.ceil((w-.22)/.69)))
  for(const zz of beams)f.box('joist',[x,y-.11,zz],[l-2*endInset,.136,.096],walnut)
  const n=Math.max(2,Math.round(l/.145))
  for(let i=0;i<n;i++) {
    const xx=x-l/2+(i+.5)*l/n
    f.beam('deck-board',[xx,y-.025,z-w/2],[xx,y-.025,z+w/2],.05,l/n-.006,ash)
  }
  f.deck('deck',x,y,z,l,w).below=.178
}

// Equally pitched hips meet at a point on a square footprint, a ridge otherwise.
// All planes use the same ridge and eave points. Standing seams end at the hip ribs.
export function roof(f,x,z,top,l,w,rise,finish='verdigris',inset=.42) {
  const long=l>=w, L=Math.max(l,w)/2, D=Math.min(l,w)/2
  rise=Math.min(rise,D*1.1)
  const pitch=rise/D, burial=.114*Math.hypot(1,pitch)
  const eave=top+.133-(inset-.04)*pitch
  const ridge=L-D<.004?0:L-D
  const p=(u,v,t=0)=>long?[x+u,eave+t*rise,z+v]:[x+v,eave+t*rise,z-u]
  const color=finish==='clay'?0xa24c32:finish==='slate'?0x48525a:moss
  const rib=finish==='clay'?0x89351c:finish==='slate'?0x363841:0x264f42
  const edge=finish==='clay'?.036:.021
  for(const side of signs) {
    const a=p(-L,side*D), b=p(L,side*D), c=p(ridge,0,1), d=p(-ridge,0,1)
    f.sheet('roof-plane',[ridge?[a,b,c,d]:[a,b,c]],color,'roof')
    f.sheet('hip-plane',[[p(side*L,-D),p(side*L,D),p(side*ridge,0,1)]],color,'roof')
    f.beam('eaves-board',p(-L,side*D,-.062/rise),p(L,side*D,-.062/rise),.174,.056,walnut)
    f.beam('end-fascia',p(side*L,-D,-.062/rise),p(side*L,D,-.062/rise),.168,.056,cedar)
    for(const dir of signs)f.tube('hip-rib',[p(side*L,dir*D),p(side*ridge,0,1)],edge*1.35,rib,'roof')
    if(!f.low) {
      for(const u of stations(-L,L,Math.ceil(2*L/.31)).slice(1,-1)){
        const t=clamp((L-Math.abs(u))/D,0,1)
        f.tube('standing-seam',[p(u,side*D),p(u,side*D*(1-t),t)],edge*.53,rib,'roof',6)
      }
      for(const v of stations(-D,D,Math.ceil(2*D/.31)).slice(1,-1)){
        const t=1-Math.abs(v)/D
        f.tube('standing-seam',[p(side*L,v),p(side*(L-t*D),v,t)],edge*.53,rib,'roof',6)
      }
    }
  }
  if(ridge)f.tube('ridge-cap',[p(-ridge,0,1),p(ridge,0,1)],edge*1.8,rib,'roof')
  else f.tube('finial',[p(0,0,.98),p(0,0,1.21)],.061,rib,'roof',f.low?6:12,.018)
  for(const side of signs) {
    for(const u of stations(-L+.14,L-.14,Math.max(2,Math.ceil(2*L/.78)))) {
      const t=clamp((L-Math.abs(u))/D,0,1)
      const foot=p(u,side*D), peak=p(u,side*D*(1-t),t)
      foot[1]-=burial;peak[1]-=burial
      f.beam('rafter',foot,peak,.12,.068,cedar)
    }
  }
}

export function header(f,x,z,y,l,w,brace=.42,depth=.13) {
  const B=Math.min(brace,l*.31,w*.31)
  for(const i of signs) {
    const a=x+i*l/2, b=z+i*w/2
    f.box('long-header',[x,y-.081,b],[l+.20,.162,depth],cedar)
    f.beam('cross-header',[a,y-.086,z-w/2-.09],[a,y-.086,z+w/2+.09],.145,.135,ash)
    for(const j of signs) {
      const c=z+j*w/2
      f.beam('knee-brace',[a,y-B-.13,c],[a-i*B,y-.12,c],.09,.075,cedar)
      f.beam('knee-brace',[a,y-B-.13,c],[a,y-.12,c-j*B],.09,.075,cedar)
    }
  }
}
