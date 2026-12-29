// Course joints meet on the slope itself. Curved troughs and lip returns
// are cut in the transverse section, one physical pantile per member.
export function portalRoof(f,chord,portal,section){
  const length=Math.min(section.toStation-section.fromStation-.09,portal.width+.88)
  const eave=portal.depth/2+.18
  const base=section.topY, heel=base+.094, rise=eave*.65
  const at=(s,t,y)=>chord.pos(portal.width/2+s,y,t)
  const span=length/2
  const ledge=length-.14
  const beam=(role,y,w,h,d,mat,col)=>f.beam(role,at(-w/2,0,y),at(w/2,0,y),h,d,col,mat)
  beam('canopy-seat',base+.048,ledge,.112,portal.depth+.116,'stone',0xc6ae90)
  const width=length-.10
  // The gable closes the underside of both falls against rain and daylight.
  const profile=s=>[at(s,-eave+.065,heel),at(s,0,heel+rise),at(s,eave-.065,heel)]
  const a=profile(-width/2),b=profile(width/2)
  const sides=[a.slice().reverse(),b]
  for(let i=0;i<3;i++){
    const j=(i+1)%3
    sides.push([a[i],a[j],b[j],b[i]])
  }
  f.sheet('gable-fill',sides,0x816249,'wood',false)
  const cols=Math.max(5,Math.round(length/.176))
  const rows=Math.max(2,Math.round(eave/.25))
  const cut=f.low?4:8
  const pitch=length/cols
  const colours=[0xb3623f,0xb96b43,0xa65737,0xc3784e,0xaa5432]
  for(const sign of [-1,1])for(let j=0;j<rows;j++)for(let i=0;i<cols;i++){
    const start=-span+pitch*i
    const sample=(u,t,under)=>{
      const x=start+pitch*u
      const wave=(1+Math.cos(Math.PI*2*u))*.018
      const y=heel+rise*(1-t/(eave-.065))+.017+wave-(under?.021:0)
      return at(x,sign*t,y)
    }
    const edge=(u,k,under)=>sample(u,.019+(eave-.019)*(j+k)/rows,under)
    const ring=u=>[edge(u,0,false),edge(u,1,false),edge(u,1,true),edge(u,0,true)]
    const faces=[]
    let prev=ring(0)
    faces.push(prev.slice().reverse())
    for(let n=1;n<=cut;n++){
      const next=ring(n/cut)
      for(let k=0;k<4;k++){
        const l=(k+1)%4
        faces.push([prev[k],prev[l],next[l],next[k]])
      }
      prev=next
    }
    faces.push(prev)
    if(sign<0)for(const face of faces)face.reverse()
    const tile=f.sheet('pan-tile',faces,colours[(i*3+j*7+sign+1)%colours.length],'stone',false)
    Object.assign(tile,{row:j,column:i,side:sign})
  }
  const ridgeY=heel+rise+.042
  const pieces=Math.ceil(length/.42)
  for(let i=0;i<pieces;i++){
    const end=k=>at((length+.04)*(k/pieces-.5),0,ridgeY)
    f.tube('clay-ridge',[end(i),end(i+1)],.067,0x954729,'stone',f.low?8:14)
  }
  const [x,y,z]=at(0,0,ridgeY)
  return {style:'clay',span:length,depth:eave*2,rows,columns:cols,
    ridge:{x,y,z}}
}
