import { signs, stations, clamp, cedar, walnut, ash, xyz } from './frame.js'

// Extrude a cut polygon in an upright frame. The laths end on the inside
// of the rails; their broad sides sit on opposite faces of the panel.
function plank(f,role,points,at,depth,color) {
  const face=sign=>points.map(([x,y])=>at(x,y,sign*depth/2))
  const a=face(-1),b=face(1)
  const sides=a.map((p,i)=>{
    const j=(i+1)%a.length
    return [p,a[j],b[j],b[i]]
  })
  return f.sheet(role,[b,[...a].reverse(),...sides],color,'wood',false)
}

function crop(points,value) {
  const out=[]
  let prev=points.at(-1),u=value(prev)
  for(const p of points) {
    const v=value(p)
    if(u*v<0){
      const t=u/(u-v)
      out.push(prev.map((x,k)=>x+(p[k]-x)*t))
    }
    if(v>=0)out.push(p)
    u=v;prev=p
  }
  return out
}

function lattice(f,o,x0,x1,y0,y1,z,color) {
  if(!(x1>x0&&y1-y0>.09))throw new RangeError('The lattice needs space between the rails.')
  const pitch=o.lattice??.19
  if(!Number.isFinite(pitch)||pitch<.1||pitch>.45)throw new RangeError('Use lattice spacing between 0.1 and 0.45 m.')
  const mid=(x0+x1)/2, h=y1-y0, length=x1-x0
  const depth=.018
  f.plan.guides??=[]
  const guide=(a,b,id)=>f.plan.guides.push({id,radius:.013,points:[a,b].map(p=>xyz(f.world(p)))})
  if(o.trellis==='grid'){
    for(const x of stations(x0,x1,Math.max(2,Math.round(length/pitch))).slice(1,-1)){
      const a=[x,y0,z-depth/2],b=[x,y1,z-depth/2]
      guide(a,b,f.beam('training-lath',a,b,.027,depth,color,'wood',[1,0,0]).id)
    }
    for(const y of stations(y0,y1,Math.max(2,Math.round(h/pitch))).slice(1,-1)){
      const a=[x0,y,z+depth/2],b=[x1,y,z+depth/2]
      guide(a,b,f.beam('training-lath',a,b,.027,depth,color).id)
    }
  }else if(o.trellis==='diamond'){
    const box=[[x0,y0],[x1,y0],[x1,y1],[x0,y1]]
    const step=pitch*Math.SQRT2
    for(const sign of signs)for(let k=-Math.ceil((h+length)/step);k<=(h+length)/step;k++){
      const c=(y0+y1)/2+step*k
      const d=([x,y])=>y-c-sign*(x-mid)
      const sw=.023
      const low=Math.max(x0,mid+(sign>0?y0-c:c-y1))
      const high=Math.min(x1,mid+(sign>0?y1-c:c-y0))
      if(high-low<sw+.015)continue
      const polygon=crop(crop(box,p=>d(p)+sw),p=>sw-d(p))
      const at=(x,y,t)=>[x,y,z+sign*depth/2+t]
      const line=x=>at(x,c+sign*(x-mid),0)
      const lath=plank(f,'training-lath',polygon,at,depth,color)
      guide(line(low),line(high),lath.id)
    }
  }else throw new RangeError('Choose grid or diamond trellis.')
}

export function planterBack(f,o,top,width,color){
  const h=o.trellisHeight??1.32
  if(!Number.isFinite(h)||h<.45||h>2.8)throw new RangeError('Use a trellis height between 0.45 and 2.8 m.')
  const xs=stations(-f.L/2+.065,f.L/2-.065,Math.max(1,Math.ceil((f.L-.13)/1.8)))
  const z=-width/2+.033
  const bottom=top+.086,header=top+h-.12
  for(const x of xs){
    f.box('trellis-post',[x,top+h/2,z],[.079,h,.079],walnut)
    f.box('trellis-cap',[x,top+h+.015,z],[.112,.03,.112],ash)
  }
  for(let i=1;i<xs.length;i++){
    const a=xs[i-1]+.0395,b=xs[i]-.0395
    f.beam('trellis-rail',[a,bottom-.03,z],[b,bottom-.03,z],.06,.058,color)
    f.beam('trellis-rail',[a,header+.036,z],[b,header+.036,z],.072,.058,color)
    if(o.trellis==='diamond'){
      const curve=[]
      const arch=x=>header+.092+Math.min(.086,(b-a)*.054)*Math.sin(Math.PI*(x-a)/(b-a))
      const positions=stations(a,b,f.low?6:14)
      for(let j=1;j<positions.length;j++){
        const l=positions[j-1],r=positions[j],y=header+.072
        curve.push([[l,y],[r,y],[r,arch(r)],[l,arch(l)]])
      }
      const panels=curve.map(p=>[[...p].reverse().map(([x,y])=>[x,y,z-.027]),p.map(([x,y])=>[x,y,z+.027])])
      const faces=panels.flat()
      for(const [back,front] of panels)faces.push([front[2],back[1],back[0],front[3]],
        [front[0],back[3],back[2],front[1]])
      const [u,v]=panels[0],[s,t]=panels.at(-1)
      faces.push([v[3],u[0],u[3],v[0]],[t[1],s[2],s[1],t[2]])
      f.sheet('trellis-crest',faces,color,'wood',false)
    }
    lattice(f,o,a,b,bottom,header,z,color)
  }
}

export function timberArch(f,o){
  const {L}=f, R=clamp(o.width??1.6,.8,4)/2
  const base=f.levels(L,2*R).base
  const rise=Math.min(.48*R,.58), spring=base+Math.max(1.7,clamp(o.height??2.55,1.9,4)-rise-.22)
  const pitch=clamp(o.tieSpacing??.34,.2,.65), post=.11
  const ribs=stations(-L/2,L/2,Math.max(1,Math.ceil(L/1.82)))
  const span=R-post/2
  const profile=z=>spring+rise*Math.max(0,1-(z/span)**2)
  const zs=[-R-post/2,...stations(-span,span,f.low?12:32),R+post/2]
  f.plan.guides=[]
  for(const [index,x] of ribs.entries()){
    for(const sign of signs){
      const z=sign*R,ground=f.ground(x,z)
      f.post('arch-post',x,z,spring,post,cedar)
      f.box('arch-shoe',[x,ground+.093,z],[.146,.186,.146],walnut)
    }
    const cut=z=>{
      const y=profile(z)
      return [[x-.046,y,z],[x+.046,y,z],[x+.046,y+.134,z],[x-.046,y+.134,z]]
    }
    const sections=zs.map(cut)
    const faces=[sections[0].slice().reverse(),sections.at(-1)]
    for(let i=1;i<sections.length;i++)for(let k=0;k<4;k++){
      const a=sections[i-1],b=sections[i],j=(k+1)%4
      faces.push([a[k],a[j],b[j],b[k]])
    }
    const rib=f.sheet('timber-bow',faces,cedar,'wood',false)
    f.plan.guides.push({id:rib.id,radius:.046,points:zs.map(z=>xyz(f.world([x,profile(z)+.067,z])))})
    if(index&&o.trellis!=='none'){
      const a=ribs[index-1]+post/2,b=x-post/2
      for(const sign of signs){
        const z=sign*R, bottom=base+.25, header=spring-.066
        for(const y of [bottom-.033,header+.033])f.beam('trellis-rail',[a,y,z],[b,y,z],.066,.062,walnut)
        lattice(f,{...o,trellis:o.trellis??'grid'},a,b,bottom,header,z,cedar)
      }
    }
  }
  // Sample the actual chord of each rib for the lower edge of the tie.
  const height=z=>{
    const i=zs.findIndex(v=>v>=z)
    const a=zs[i-1],b=zs[i]
    return profile(a)+(profile(b)-profile(a))*(z-a)/(b-a)+.134
  }
  for(const z of stations(-R,R,Math.max(4,Math.ceil(2*R/pitch)))){
    const a=z-.037,b=z+.037
    const cut=[[a,height(a)],[b,height(b)],[b,height(b)+.083],[a,height(a)+.083]]
    plank(f,'arch-purlin',cut,(z,y,t)=>[-t,y,z],L+.37,ash)
  }
  for(const sign of signs){
    const x=sign*L/2
    f.connector(sign<0?'start':'end',[x,f.ground(x,0),0],[sign,0,0],2*R-.146)
  }
  f.plan.width=2*R+.146
}
