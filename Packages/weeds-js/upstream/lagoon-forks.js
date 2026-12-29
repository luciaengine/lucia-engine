// Three planes of growth open out of a common holdfast. A segment begins
// at its parent's last sample. The compact model keeps the first forks,
// the main fans share their centre lines across the two finer meshes.
const pi=Math.PI
const clamp=x=>Math.max(0,Math.min(1,x))

export function forkShape(kind,b,rng,h,variant,compact){
  const {vec,direction,across,paint,leaf}=h
  const red=kind==='redOgo',height=red?.435:.315
  const phase=2*pi*rng()+.48*variant,base=vec()
  const deep=red?paint(0x78103b,0x972037,.46,leaf):paint(0x292760,0x3e456e,.48,leaf)
  const body=red?paint(0xd41644,0xc34020,.62,leaf):paint(0x5539a3,0x31588c,.56,leaf)
  const warm=red?paint(0xff5353,0xffbb4e,.68,leaf):paint(0x8370d6,0x46c9cc,.59,leaf)
  const tip=red?paint(0xffbd76,0xffdc77,.71,leaf):paint(0x78ecef,0x96edcc,.61,leaf)
  const blend=(a,d,t)=>({kind:leaf,thin:a.thin+(d.thin-a.thin)*t,
    a:a.a.clone().lerp(d.a,t),b:a.b.clone().lerp(d.b,t)})

  function fan(index,level,scale,tilt){
    const phi=phase+index*2.39996+(rng()-.5)*.51
    const facing=direction(phi),side=across(facing)
    const lean=index===0?.025:.23+.12*rng()
    const seedPhase=rng()*pi*2
    const length=height*scale
    const shoot=(origin,angle,depth,sign,span,width,parent)=>{
      const terminal=depth===2||compact&&depth===1
      const curl=(rng()-.5)*.98-sign*(terminal?.53:.157)
      const yaw=(rng()-.5)*.36
      const twist=(rng()-.5)*(red?.79:1.46)
      const end=origin.clone()
      const coarse=compact?2:depth===0?4:depth===1||!red?3:2
      const fine=level===0&&!compact?coarse*2:level===2?(red?4:6):compact||red?coarse:4
      const stem=depth===0
      const tint=depth===2?.676:depth===1?.39:.08
      const flip=sign<0?-1:1
      const start=b.mark()
      // Narrow axes read as rounded tubes through their side normals.
      // Forkweed has a deeper crease and broad, rounded tips instead.
      const local=a=>angle+curl*a+(red?.223:.25)*Math.sin(4.5*a+seedPhase+depth)
      const axis=a=>{
        const v=side.clone().multiplyScalar(Math.sin(local(a)))
        v.y=Math.cos(local(a))
        return v.addScaledVector(facing,lean+yaw*a+.072*Math.sin(5*a+seedPhase)).normalize()
      }
      const columns=compact||level===1?2:3
      let joint
      for(let j=0;j<=fine;j++){
        const t=j/fine
        if(j)end.addScaledVector(axis((j-.5)/fine),span/fine)
        const tangent=axis(t)
        const edge=vec().crossVectors(facing,tangent).normalize()
        const normal=vec().crossVectors(tangent,edge).normalize()
        const roll=twist*t+(red?.204:.58)*Math.sin(seedPhase+3.7*t+depth)
        edge.applyAxisAngle(tangent,roll);normal.applyAxisAngle(tangent,roll)
        const round=terminal?1-(red?.49:.54)*t**8:1
        const shape=red?1-.19*t+(terminal?.21:0)*Math.sin(t*pi):
          (stem?.38+.59*Math.sin(t*1.72):.76+.31*Math.sin(t*pi))*(1+.09*Math.sin(t*6.28+phi))
        let size=width*shape*round
        if(parent&&t<.46){
          // Transport the last section across the fork so each arm starts
          // on the same pair of edges, including through the roll.
          const blend=1-t/.46
          edge.lerp(parent.edge,blend).normalize()
          normal.lerp(parent.normal,blend).normalize()
          size+=(parent.size-size)*blend
        }
        if(j===fine)joint={edge,normal,size}
        const dye=clamp(tint+.28*t)
        const tissue=dye<.54?blend(deep,body,dye/.54):blend(body,warm,(dye-.54)/.46)
        for(let k=0;k<columns;k++){
          const s=2*k/(columns-1)-1
          const v=end.clone().addScaledVector(edge,size*s)
          const ridge=1-s*s
          v.addScaledVector(normal,ridge*size*(red?.47:.19))
          if(terminal&&j===fine)v.addScaledVector(tangent,ridge*size*.59)
          const n=normal.clone().addScaledVector(edge,s*(red?1.56:.53)).addScaledVector(tangent,.32*t).normalize()
          const rim=red?.028:.29
          const mat=blend(tissue,tip,clamp((terminal?.51*t**5:0)+rim*dye*(s===flip?1:.08)))
          const shade=(.61+.44*dye)*(1+.076*ridge-.073*flip*s)
          b.point(v,n,mat,t,s,shade,base,level,-.2,base)
        }
        if(columns===2){
          if(j)b.strip(start+j*2,2,level)
        }else{
          if(j)b.strip(start+j*3,3,2)
          if(level===0&&!(j%2)&&j){
            const k=start+j*3
            b.coarseTriangle(k-6,k-4,k)
            b.coarseTriangle(k,k-4,k+2)
          }
        }
      }
      if(terminal)return
      const fork=(red?.50:.55)+.16*rng()
      for(const wing of [-1,1]){
        const theta=.67*(angle+curl)+wing*fork
        const reach=(compact?.743:depth===0?.32:.4)*length*(.78+.37*rng())
        shoot(end,theta,depth+1,wing,reach,width*(red?.75:.84),joint)
      }
    }
    const width=(red?.0105:.0134)*(.91+.24*rng())*(compact?1.32:1)
    shoot(base,tilt,0,1,length*(red?.286:.28),width)
  }
  fan(0,0,.98,-.21)
  fan(1,0,.87,.27)
  fan(2,compact?0:1,.71,-.58)
  if(compact)return
  fan(3,1,.785,.43)
  fan(4,1,.574,-.63)
  fan(5,2,.613,.68)
  fan(6,2,.82,-.37)
  if(red){
    fan(7,2,.92,.19)
    fan(8,2,.555,-.76)
    fan(9,2,.79,.53)
  }
}
