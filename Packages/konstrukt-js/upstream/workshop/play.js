import { clamp, signs, stations, cedar, walnut, ash, iron, cord, moss } from './frame.js'
import { floor, roof, header } from './roof.js'
import { playSand } from './sandpit.js'

const teal=0x23756e, ochre=0xc78732

export function playTower(f,o) {
  const {L}=f, w=clamp(o.width??1.8,1.05,4),l=L-.16,d=w-.16
  const base=f.levels(L,w).base, y=o.endY??base+clamp(o.height??1.35,.35,2.8)
  if(y-base<.24)throw new RangeError('Raise the platform above the ground.')
  const roofed=o.roof!=='none',h=y+clamp(o.headroom??2.03,1.9,3.2), guard=clamp(o.railingHeight??.91,.56,1.25)
  // Joist ends seat into the transverse end joists instead of sharing the rim's end plane.
  floor(f,0,0,y,L,w,.08)
  for(const a of signs)for(const b of signs){
    const x=a*l/2,z=b*d/2
    f.post('tower-post',x,z,roofed?h-.061:y+guard+.078,.13,cedar,.2)
    if(!roofed)f.box('post-cap',[x,y+guard+.081,z],[.151,.044,.151],teal)
    if(y-base>.7)for(const axis of [0,1]){
      const arm=Math.min(.57,y-base-.17)
      f.beam('deck-brace',[x,y-arm-.08,z],[x-(axis?0:a*arm),y-.098,z-(axis?b*arm:0)],.085,.081,walnut)
    }
  }
  for(const s of signs) {
    f.box('rim-joist',[0,y-.123,s*d/2],[L,.15,.102],walnut)
    f.beam('end-joist',[s*l/2,y-.124,-w/2],[s*l/2,y-.124,w/2],.143,.107,cedar)
  }
  const openings = o.openings??['start','end']
  if(!Array.isArray(openings) || openings.some(side=>!['start','end','left','right'].includes(side)))
    throw new TypeError('Choose tower openings from start, end, left and right.')
  for(const [id,s,transverse] of [['start',-1,true],['end',1,true],['left',-1,false],['right',1,false]]){
    const pos=(u,h)=>transverse?[s*l/2,h,u]:[u,h,s*d/2], span=transverse?d:l
    if(openings.includes(id)){
      f.connector(id,transverse?[s*L/2,y,0]:[0,y,s*w/2],transverse?[s,0,0]:[0,0,s],span-.13)
      continue
    }
    for(const level of [.09,guard])f.beam('safety-rail',pos(-span/2,y+level),pos(span/2,y+level),.082,.086,teal)
    const n=Math.max(2,Math.round((span-.09)/.14))
    for(const [i,t] of stations(-span/2+.033,span/2-.033,n).slice(1,-1).entries())
      f.beam('guard-slat',pos(t,y+.097),pos(t,y+guard),transverse?.046:.093,transverse?.093:.046,i%4?ash:ochre)
  }
  if(roofed){
    // Keep a 5 mm shoulder on the 130 mm posts while the header is lowered.
    header(f,0,0,h,l,d,.295,.12)
    roof(f,0,0,h,L+.37,w+.37,Math.min(.83,.39*Math.min(L,w)),o.roof??'clay',.265)
  }
  f.plan.width=w+(roofed?.37:0)
  f.plan.deckY=y
}

function access(f,o,w) {
  const r=f.L/2, bottom=f.levels(.08,w,-r).base
  const top=o.endY??f.levels(f.L,w).base+clamp(o.height??1.35,.45,3.8)
  if(top<=bottom+.17)throw new RangeError('Raise the endpoint above the approach.')
  f.connector('start',[-r,bottom,0],[-1,0,0],w)
  f.connector('end',[r,top,0],[1,0,0],w)
  f.plan.width=w
  return {r,top,bottom}
}

export function ladder(f,o) {
  const w=clamp(o.width??.68,.37,1.45),{r,top,bottom}=access(f,o,w),d=w/2-.036
  const step=clamp(o.spacing??.24,.15,.36), n=Math.max(2,Math.round((top-bottom)/step))
  const pos=(t,z)=>[-r+t*f.L,bottom+t*(top-bottom),z]
  for(const s of signs){
    f.beam('stringer',pos(0,s*d),pos(1,s*d),.095,.072,cedar,'wood',[0,1,0])
    f.box('socket',[-r,(bottom+f.ground(-r,s*d))/2-.015,s*d],[.098,bottom-f.foot(-r,s*d,.098)+.055,.084],walnut)
    if(o.handles!==false) {
      // The return bends past vertical. A transverse radial stays normal
      // to the entire grip and cannot flip over the last bend.
      f.tube('handgrip',[pos(.7,s*d),[r-.25*f.L,top+.18,s*d],[r-.13*f.L,top+.305,s*d],[r,top+.27,s*d],pos(1,s*d)],
        .025,teal,'metal',undefined,.025,[0,0,1])
    }
  }
  for(let i=1;i<n;i++){
    const t=i/n
    if(o.rungs==='flat')f.beam('step',pos(t,-d),pos(t,d),.048,Math.min(.14,f.L/n*.94),ash)
    else f.tube('rung',[pos(t,-d),pos(t,d)],.028,ash,'wood')
    if(!f.low)for(const s of signs)f.tube('pin',[pos(t,s*d),pos(t,s*(d+.044))],.012,iron)
  }
  f.surface('climb',[pos(0,-d),pos(1,-d),pos(1,d),pos(0,d)])
}

export function climbingNet(f,o) {
  const w=clamp(o.width??1.52,.62,3.5),{r,top,bottom}=access(f,o,w),d=w/2-.046
  const pitch=clamp(o.spacing??.235,.12,.43), sag=clamp(o.sag??.13,0,.4)
  const rows=Math.max(2,Math.round(Math.hypot(f.L,top-bottom)/pitch)),cols=Math.max(2,Math.round(2*d/pitch))
  const pt=(t,v)=>[f.L*t-r,bottom+.055+(top-bottom-.055)*t-sag*16*t*(1-t)*v*(1-v),d*(2*v-1)]
  const us=stations(0,1,rows), vs=stations(0,1,cols)
  for(const v of [0,1]){
    const [x,,z]=pt(0,v)
    f.tube('side-spar',[pt(0,v),pt(1,v)],.047,cedar,'wood')
    f.tube('tie-down',[[x,f.foot(x,z,.13),z],pt(0,v)],.048,iron)
    f.tube('end-spar',[pt(v,0),pt(v,1)],.044,ash,'wood')
  }
  for(const t of us.slice(1,-1))f.tube('weft',vs.map(v=>pt(t,v)),.016,cord,'rope',f.low?4:7)
  for(const v of vs.slice(1,-1)){
    f.tube('warp',us.map(t=>pt(t,v)),.016,cord,'rope',f.low?4:7)
    if(f.low)continue
    for(const t of us.slice(1,-1)){
      const [x,y,z]=pt(t,v)
      f.tube('knot',[[x,y,z-.026],[x,y,z+.026]],.029,teal,'rope',7)
    }
  }
  f.surface('climb',[pt(0,0),pt(1,0),pt(1,1),pt(0,1)])
}

export function slide(f,o) {
  const w=clamp(o.width??.76,.46,1.45),{r,top,bottom}=access(f,o,w),d=w/2
  const end=bottom+Math.min(.20,(top-bottom)*.24)
  const steps=stations(0,1,f.low?12:32)
  const rail=o.color==='rust'?0xc85736:o.color==='honey'?ochre:teal
  function pt(t,z,offset=0){
    const u=clamp((t-.1)/.83,0,1)
    return [t*f.L-r,end+(top-end)*u*u*(3-2*u)+offset,z]
  }
  const bed=[], flanks=[]
  for(let i=1;i<steps.length;i++){
    const a=steps[i-1],b=steps[i]
    bed.push([pt(a,-d),pt(a,d),pt(b,d),pt(b,-d)])
    for(const s of signs)flanks.push([pt(a,s*d,-.025),pt(a,s*d,.14+a*.09),pt(b,s*d,.14+b*.09),pt(b,s*d,-.025)])
  }
  f.sheet('chute',bed,0xc0ccc6,'metal')
  f.sheet('cheeks',flanks,rail,'enamel')
  for(const s of signs) {
    f.tube('rolled-edge',steps.map(t=>pt(t,s*d,.14+t*.09)),.024,rail,'enamel')
    f.tube('runner',steps.map(t=>pt(t,s*d*.86,-.018)),.028,iron,'metal',6)
  }
  for(const t of [.09,.84]){
    for(const s of signs) {
      const [x,y,z]=pt(t,s*d*.86,-.018)
      const foot=f.foot(x,z)
      if(y<=foot)throw new RangeError('Slide intersects the slope. Adjust the height or grade.')
      f.tube('slide-leg',[[x,foot,z],[x,y,z]],.032,iron)
    }
  }
  for(const t of steps.slice(1))f.surface('slide',[pt(t-1/(steps.length-1),-d),pt(t,-d),pt(t,d),pt(t-1/(steps.length-1),d)])
  f.deck('clearance',-r-.61,bottom,0,1.22,w+.4)
}

export function balanceBeam(f,o) {
  const {L}=f,w=clamp(o.width??.19,.1,.35), y=f.levels(L,w).base+clamp(o.height??.41,.2,1.2)
  const z=w/2,half=L/2-.08
  if(o.section==='flat')f.box('balance-rail',[0,y-.072,0],[L,.144,w],ash)
  else f.tube('balance-log',[[-L/2,y-z,0],[L/2,y-z,0]],z,cedar,'wood',f.low?8:16)
  for(const x of stations(-half,half,Math.ceil(2*half/1.53))) {
    const cap=o.section==='flat'?y-.116:y-.72*w
    f.post('saddle',x,0,cap,w*.83,walnut)
    if(!f.low)f.tube('dowel',[[x,cap-.033,-w*.44],[x,cap-.033,w*.44]],.013,iron)
  }
  for(const s of signs)f.connector(s<0?'start':'end',[s*L/2,y,0],[s,0,0],w)
  f.deck('balance',0,y,0,L,w)
  f.plan.width=w
}

export function sandbox(f,o) {
  playSand(f,o,rectangular)
}

function rectangular(f,o) {
  const {L}=f, w=clamp(o.width??2.3,1,5),h=clamp(o.height??.28,.16,.62)
  const {base,bottom}=f.levels(L,w),y=base+h
  for(const s of signs){
    f.box('sleeper',[0,(y+bottom)/2-.024,s*(w/2-.055)],[L,y-bottom+.048,.11],cedar)
    // Fit the return between the sleepers and recess its ends 20 mm for a clear shoulder.
    f.box('return',[s*(L/2-.075),(y+bottom)/2-.024,0],[.11,y-bottom+.048,w-.22],walnut)
    f.box('seat-board',[0,y+.021,s*(w/2-.054)],[L+.12,.048,.224],ash)
    for(const k of signs)f.box('cap',[k*(L/2-.078),y+.051,s*(w/2-.071)],[.255,.02,.223],teal)
  }
  f.box('sand',[0,(base+bottom+h*.7)/2,0],[L-.215,y-.3*h-bottom,w-.215],0xe9c685,'sand')
  f.deck('sand',0,y-.3*h,0,L-.22,w-.22)
  f.plan.width=w+.13
}
