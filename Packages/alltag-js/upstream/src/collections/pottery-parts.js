import { Color } from 'three'
import { rnd, TAU, limit, smooth, noise } from '../skin.js'

/** Joints of the bench top from back to front, in metres. */
export const planks=[-.32,-.192,-.068,.078,.2,.32]

// Contact, handling and clay residue of the pottery collection.
const {sin,cos,abs,hypot}=Math
const black=new Color(0x30231d),wet=new Color(0x633f31),soil=new Color(0x543b28)
const fresh=new Color(0xb17a56),pale=new Color(0xd0aa82),dust=new Color(0xb68b67)
const soot=new Color(0x392c28),oil=new Color(0x573321),bare=new Color(0xc69b6b)
const band=(x,c,r)=>smooth(r,0,abs(x-c))
const patch=(x,z)=>Math.exp(-x*x-z*z)
const F=(x,y,z,s,n)=>.32*noise(x+.47*z+s,y+.71*z-.14*x,n,n,56)+.28*noise(y-.67*z,x-.31*y+z+s,n,n,92)

/** Ages the vertex colours of one skin towards its worked, handled state. */
export function usage({id,name:slot},g) {
  if (id.startsWith('trace.')) return
  const {kind,measures:m}=this.plan,seed=this.seed,level=1-(1-this.level)**1.48
  const p=g.attributes.position,n=g.attributes.normal,color=g.attributes.color
  const base=color.array,c=new Color(),was=new Color()
  const phase=rnd(seed,137)*TAU
  const deck=id.startsWith('deck.'),cord=slot==='cord'
  const shell=id.endsWith('.shell')
  for(let i=0;i<p.count;i++){
    const x=p.getX(i),y=p.getY(i),z=p.getZ(i),ny=n.getY(i)
    const broad=F(x,y,z,phase,11),patchy=F(x,y,z,phase,33),speck=F(x,y,z,phase,141)
    const broken=limit(.53+.81*broad+.53*patchy+.41*speck)
    c.fromArray(base,3*i)
    if(kind==='dryingBench'){
      if(deck){
        // Split fibres hold dry slip. Repeated handling wears the front edge smooth.
        const h=y-m.bed,grasp=smooth(.15,.303,z)*smooth(.33,.04,abs(x))
        const joint=planks.some(k=>abs(k-z)<.003)
        const finger=band(z,.29,.042)*(.36+.24*cos(x*74)+.35*broken)
        const spill=smooth(.20,.294,z)*smooth(.1,.45,F(x*1.7,y*.23,z,phase,18))
        const dark=patch((x-.22)/.23,(z+.04)/.21)+.74*patch((x+.38)/.19,(z-.04)/.14)
        c.multiplyScalar(.84+.19*broad+.12*patchy+.14*speck-.32*dark)
        c.lerp(wet,limit(.17*broken+.28*dark)).lerp(black,limit(.36*grasp+.3*Number(joint)))
        c.lerp(pale,limit((.23*finger+.47*spill+.17*Number(joint))*smooth(.006,.044,h)))
        if(ny<-.7)c.multiplyScalar(.76)
      }else{
        const mud=smooth(.16+.064*broad,.006,y),kick=smooth(.29,.215,y)*smooth(.151,.22,y)
        const seam=band(y,.654,.043)+band(y,.757,.052)
        c.multiplyScalar(.77+.21*broad+.11*speck-.19*mud)
        c.lerp(soil,.64*mud).lerp(black,.31*seam+.22*Number(id.includes('tenon')))
        c.lerp(dust,(.36*kick+.18*mud)*broken)
        if(z>.11&&y>.36)c.lerp(pale,.28*smooth(.28,.55,patchy+.2*speck))
      }
    }else if(shell){
      const bowl=kind==='turningBoard',jar=kind==='storageUrn'
      const r=hypot(x,z),axis=x*n.getX(i)+z*n.getZ(i)
      const height=bowl?m.bowlHeight:m.height,localY=bowl?y-m.face:y,t=localY/height
      const lip=smooth(.946,.998,t),outside=smooth(-.015,.026,axis)
      const theta=Math.atan2(x,z)
      const pore=smooth(.25,.50,speck+.21*patchy)
      const valley=.5+.5*sin(localY*(bowl?693:526)+.85*cos(2*theta+phase)+.95*sin(35*localY+phase))
      if(bowl){
        // The lower third still carries brown water and finger furrows.
        const foot=smooth(.042,.013,localY)
        const film=smooth(.80,.22,t)*(.47+.26*valley+.38*broken)
        const pull=.5+.5*sin(localY*404+.83*sin(theta*2+phase)+.31*patchy)
        c.multiplyScalar(.76+.22*broad+.13*speck)
        c.lerp(wet,.64*foot).lerp(fresh,limit(.54*film+.13*pull))
        c.lerp(pale,limit(.32*lip+.13*valley*broken+.25*pore*foot))
        if(!outside)c.multiplyScalar(.78+.14*pull)
      }else{
        // The bottom picked up dirt in storage. Smoke and ash have mottled
        // the fired shoulder. A wet, freshly handled pot has a lighter lip.
        const bottom=smooth(.24+.09*broad,.01,t)
        const scorch=patch((t-.23)/.25,(sin(theta+phase)+.19)/.77)
        const ash=limit(smooth(.04,.44,patchy+.72*broad+.29*speck)*.78+.29*pore)
        const rubbed=band(t,.74,.15)*(.43+.28*cos(3*theta+phase)+.18*broken)
        const grit=limit(.36+.76*patchy+.64*speck+.33*broad)
        const neck=jar?band(localY,.314,.004)+band(localY,.322,.004)+band(localY,.358,.004):0
        const drips=jar?0:smooth(.16,.97,-x/Math.max(r,.01))*smooth(.39,.89,t)*
          (band(z+.002*sin(y*59),-.002,.008)+.45*band(z,.022,.005))
        c.multiplyScalar(.89+.26*broad+.18*patchy+.18*speck-.36*bottom)
        c.lerp(soot,limit((.52*scorch+.46*bottom)*outside*(.77+.39*grit)))
        c.lerp(black,limit(.23*neck+.19*bottom+.32*drips))
        c.lerp(pale,limit(.35*lip*grit+.18*drips+.20*neck*grit+.14*rubbed+
          outside*(ash*(.063+.26*bottom+.07*valley)+.066*pore)))
        if(!jar&&x>.034)c.lerp(oil,.40*(band(y,.28,.022)+band(y,.16,.022))*band(z,0,.026))
        if(axis<0)c.multiplyScalar(.76+.10*valley)
      }
    }else if(id.startsWith('jug.strap')){
      const pinch=band(y,.225,.060)*smooth(.08,.127,x)
      const joint=1-smooth(.065,.111,x)
      c.multiplyScalar(.81+.22*patchy+.24*speck-.22*pinch)
      c.lerp(oil,.58*pinch+.29*joint).lerp(pale,.17*broken*(1-pinch))
    }else if(kind==='turningBoard'){
      const r=hypot(x,z),a=Math.atan2(x,z),sweep=.5+.5*cos(r*431+sin(2*a+phase)+.3*patchy)
      if(id==='board'){
        const top=smooth(.10,.112,y),bed=smooth(.219,.114,r)
        const settle=smooth(.086,.162,r)
        c.multiplyScalar(.78+.18*patchy+.21*speck-.29*bed)
        c.lerp(wet,top*bed*.75)
        c.lerp(fresh,limit(.30*top*settle*(sweep+broken*.64)))
        c.lerp(pale,limit(.11*top*broken+.39*smooth(.29,.48,patchy+.27*speck)))
      }else if(id.startsWith('slip.swirl'))c.lerp(dust,.73)
      else if(id==='bowl.slip')c.lerp(fresh,.54+.23*sweep)
      else if(!id.startsWith('trace.'))c.multiplyScalar(.67+.24*patchy).lerp(soil,.36).lerp(dust,.18*broken)
    }else if(kind==='wickerTray'){
      const bed=id.startsWith('mat.'),edge=id.startsWith('rim'),r=hypot(x,z)
      const ring=band(hypot(x+.027,z-.006),.077,.018)
      const streak=patch((x-.08)/.05,(z+.04)/.05)
      const grip=smooth(.172,.228,abs(x))*smooth(.059,.086,y)
      const ground=smooth(.055,.007,y)
      const packed=smooth(.07,.39,patchy+.63*broad+.28*speck)
      c.multiplyScalar(.73+.24*patchy+.17*speck-.19*ground)
      c.lerp(soil,limit(.49*ground+.18*broken+.35*grip))
      c.lerp(oil,limit(.35*grip+.18*Number(edge)))
      c.lerp(dust,limit((.35*packed+.33*ring+.29*streak+.12*broken)*
        (bed&&ny>.15?1:.40)+.26*packed*ground+.16*Number(cord)*broken))
      if(bed&&ny<0&&r>.08)c.multiplyScalar(.79)
    }else if(kind==='potterTools'){
      const poll=id.startsWith('beetle.poll'),haft=id.startsWith('beetle.haft')
      const end=smooth(.045,.074,abs(x-m.headX)),palm=band(z,.086,.084)
      const grip=haft?palm:0
      const caked=smooth(.035,.392,patchy+.73*broad+.34*speck)
      c.multiplyScalar(.77+.23*patchy+.22*speck)
      if(cord){
        c.lerp(oil,.46+.26*broken).lerp(dust,limit(.34*caked+.21*smooth(.012,.002,y)))
      }else{
        c.lerp(oil,limit(.52*grip+.28*Number(haft)+.22*end))
        c.multiplyScalar(1-.24*grip)
        const face=band(hypot(y-m.headRadius,z-m.headZ),.018,.021)
        c.lerp(bare,limit(end*.20+Number(poll)*.27*face))
        c.lerp(pale,limit((poll?.72:.37)*caked+.21*Number(poll)*speck+.23*end*caked))
      }
    }
    was.fromArray(base,3*i).lerp(c,level).toArray(base,3*i)
  }
}
