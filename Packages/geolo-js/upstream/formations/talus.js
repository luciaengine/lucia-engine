import {stream} from '../geology.js'
import {createRockNoise} from '../landscaping-field.js'
import {Shell,clamp,lerp,ramp} from './shell.js'

// A jointed limestone headwall feeds a fan of frost-shattered debris. The
// headwall and the fine matrix are continuous solids. Loose blocks sit on the
// matrix and keep the same plan and break planes at every detail level.
export function talus({seed,id,level,size:[W,H,D],root,erosion}) {
  const shell=new Shell()
  const plan=stream(seed,id,'talus/plan')
  const noise=createRockNoise(Math.floor(stream(seed,id,'talus/field')()*1e6)+61)
  const phase=plan()*20,lean=(plan()-.5)*.16
  const joints=[]
  for(let x=-W*.57;x<W*.58;x+=W*(.059+.075*plan())) {
    joints.push({x,tilt:(plan()-.5)*.19,width:W*(.012+.027*plan()),
      depth:D*(.025+.055*plan()),lo:plan()*.32,hi:.68+.45*plan()})
  }
  const beds=[-.18,.11,.29,.48,.68,.89,1.14].map((v,k)=>
    v+(k>0&&k<6?(plan()-.5)*.075:0))
  const shade=(g,warm=0)=>[g*(.816+.064*warm),g*(.922+.015*warm),g*(1.105-.09*warm)]
  const skyline=x=>{
    const u=x/(W*.5),edge=ramp(.53,1,Math.abs(u))
    const step=Math.abs(u+.23+.14*lean)
    return H*clamp(.839-.63*edge+.19*noise.fbm2(x*.85+phase,4,3)
      +.11*Math.sin(x*1.14+phase)-.11*u*lean-.22*ramp(.168,.025,step)
      +.056*noise.fbm2(1.91*x,phase,2),.108,1.02)*(1-.49*ramp(.846,.986,Math.abs(u)))
  }
  const crack=(x,y)=>{
    let cut=0
    for(const j of joints) {
      const d=Math.abs(x-j.x-j.tilt*y-.07*noise.fbm2(y*1.1,j.x*.6,2))
      const v=(1-ramp(0,j.width,d))*ramp(j.lo-.12,j.lo,y/H)*(1-ramp(j.hi-.1,j.hi,y/H))
      cut=Math.max(cut,v*j.depth)
    }
    return cut
  }
  const wallFace=(x,y,s,rearZ)=>{
    const strata=(y+.075*x+.11*noise.fbm2(x*.51,phase,2))/H
    let shelf=0,stain=0
    for(let k=1;k<beds.length-1;k++) {
      const d=strata-beds[k]
      shelf+=(k%2?1:-1)*ramp(-.025,.045,d)
      stain=Math.max(stain,(1-ramp(0,.045,Math.abs(d)))*(.55+.45*Math.sin(x*.71+k)**2))
    }
    const cleft=crack(x,y),broad=noise.fbm2(x*.68+phase,y*.72,3)
    const fine=noise.fbm2(x*2.15,y*2.36+phase,2)
    const spur=(1-ramp(.06,.68,s))*ramp(.15,.83,Math.abs(x)/W*2)
    const relief=-D*(.188+.116*s)+D*.079*broad+D*.025*fine
      +D*.044*shelf-cleft+D*.087*spur
    // Keep the rock thick through even the deepest joint at the outer ends.
    const z=Math.max(rearZ+D*.045,relief)
    const g=clamp(.836+.22*broad+.15*fine-.21*stain-.29*cleft/D*8,.4,1.33)
    return {z,color:shade(g,.28+.36*stain)}
  }

  // The face is a height graph in XY. Its backs, returns, and crown close
  // the solid without seams. The same bedding and joint fields cross tiers.
  shell.body(()=>{
    const nx=[80,40,20][level],ny=[37,23,9][level],roofSteps=[7,5,3][level]
    const front=[],back=[],roof=[]
    // Sample the ridge once. In each coarse interval retain the summit
    // and allocate extra stations to the skyline's largest deviations.
    const ridge=Array.from({length:81},(_,k)=>{
      const x=lerp(-W*.49,W*.49,k/80)
      return [x,skyline(x)]
    })
    let highest=0
    for(let i=1;i<ridge.length;i++)if(ridge[i][1]>ridge[highest][1])highest=i
    const keep=[...new Set([0,highest,80])]
    while(keep.length<=nx){
      let error=-1,insert,knot
      for(let j=1;j<keep.length;j++){
        const a=keep[j-1],b=keep[j]
        for(let i=a+1;i<b;i++){
          const delta=Math.abs(ridge[i][1]-lerp(ridge[a][1],ridge[b][1],(i-a)/(b-a)))
          const priority=delta+.29*H*Math.min(i-a,b-i)/80
          if(priority>error){error=priority;insert=j;knot=i}
        }
      }
      keep.splice(insert,0,knot)
    }
    for(let i=0;i<=nx;i++) {
      const [x,top]=ridge[keep[i]]
      const taper=ramp(.66,1,Math.abs(x/(W*.49)))
      const rearZ=-D*(.495-.11*taper)+D*.015*noise.fbm2(x*.7,phase,2)
      const f=[],b=[]
      for(let j=0;j<=ny;j++) {
        const s=j/ny,y=lerp(-root,top,s),face=wallFace(x,y,clamp(y/Math.max(.01,top)),rearZ)
        f.push(shell.vertex([x,y,face.z],face.color))
        const tone=.78+.12*noise.fbm2(x*.6,y*.7,2)
        b.push(shell.vertex([x,y,rearZ],shade(tone,.3)))
      }
      front.push(f);back.push(b)
      const a=shell.positions[3*f[ny]+2],r=[f[ny]]
      for(let k=1;k<roofSteps;k++) {
        const t=k/roofSteps,z=lerp(a,rearZ,t)
        const y=top-H*.023*Math.sin(t*Math.PI)*(.95+noise.fbm2(x*.91,z*.91,3))
        r.push(shell.vertex([x,y,z],shade(.96+.15*noise.fbm2(x*1.5,z*1.5,2),.2)))
      }
      r.push(b[ny]);roof.push(r)
    }
    const quad=(a,b,c,d)=>{shell.face(a,b,c);shell.face(a,c,d)}
    for(let i=0;i<nx;i++) {
      for(let j=0;j<ny;j++) {
        quad(front[i][j],front[i+1][j],front[i+1][j+1],front[i][j+1])
        quad(back[i][j],back[i][j+1],back[i+1][j+1],back[i+1][j])
      }
      for(let k=0;k<roofSteps;k++)quad(roof[i][k],roof[i+1][k],roof[i+1][k+1],roof[i][k+1])
      quad(front[i][0],back[i][0],back[i+1][0],front[i+1][0])
    }
    for(const i of [0,nx]) {
      const rim=[...front[i],...roof[i].slice(1),...back[i].slice(0,-1).reverse()]
      const x=lerp(-W*.49,W*.49,i/nx)
      const y=skyline(x)*.28,taper=ramp(.66,1,Math.abs(x/(W*.49)))
      const rearZ=-D*(.495-.11*taper)+D*.015*noise.fbm2(x*.7,phase,2)
      const p=[x,y,(rearZ+wallFace(x,y,.28,rearZ).z)*.5]
      const center=shell.vertex(p,shade(.84,.3))
      for(let k=0;k<rim.length;k++) {
        const a=rim[k],b=rim[(k+1)%rim.length]
        if(i===0)shell.face(center,a,b)
        else shell.face(center,b,a)
      }
    }
  })

  // Three drainage lines cut the broad apron into overlapping tongues.
  // The surface runs down to ground at the edges and at the distal toe.
  const z0=-D*.374,z1=D*(.361+.137*erosion),span=z1-z0
  const center=t=>W*(lean*.42*Math.sin(Math.PI*t)+.028*Math.sin(5.5*t+phase)*Math.sin(Math.PI*t))
  const width=t=>W*(.83+.17*erosion)*(.127+.343*Math.sqrt(clamp(t)))*(1-.148*ramp(.77,1,t))
    *(1+.045*Math.sin(t*13+phase))
  const toeWarp=(q,t)=>D*.045*ramp(.65,1,t)*Math.cos(q*3.4+phase)
  const fanPoint=(q,t)=>[center(t)+q*width(t),z0+span*t+toeWarp(q,t)]
  const height=(q,t,x,z)=>{
    const edge=1-ramp(.56,1,Math.abs(q)),end=1-ramp(.77,1,t)
    let channels=0
    for(const [offset,drift] of [[-.48,-.21],[.18,.18],[.65,.18]]) {
      const line=offset+drift*t+.065*Math.sin(t*9+phase+offset*7)
      channels=Math.max(channels,Math.exp(-(((q-line)/(.085+.045*t))**2)))
    }
    const bulk=H*(.33+.252*erosion)*(1-t)**1.37
    const rough=H*.025*noise.fbm2(x*1.12+phase,z*1.12,3)
    return Math.max(0,bulk*edge*end*(1-.337*channels)+rough*edge*end)
  }
  const nx=[62,39,17][level],nt=[32,21,8][level],top=[]
  shell.body(()=>{
    const base=[]
    for(let j=0;j<=nt;j++) {
      const t=j/nt,row=[]
      for(let i=0;i<=nx;i++) {
        const q=2*i/nx-1,[x,z]=fanPoint(q,t)
        const y=height(q,t,x,z)-Math.min(.042,root*.25)
        const g=.665+.31*noise.fbm2(x*3.1,z*3.1,2)+.12*noise.fbm2(x*.8,z*.8,2)
        row.push(shell.vertex([x,y,z],shade(g,.72)))
      }
      top.push(row)
    }
    // A bottom matching the outline keeps the entire apron a closed body.
    const border=[...top[0],...top.slice(1).map(row=>row[nx]),
      ...top[nt].slice(0,-1).reverse(),...top.slice(1,-1).reverse().map(row=>row[0])]
    for(const v of border)base.push(shell.vertex([shell.positions[3*v],-root,shell.positions[3*v+2]],shade(.63,.5)))
    for(let j=0;j<nt;j++)for(let i=0;i<nx;i++) {
      const a=top[j][i],b=top[j][i+1],c=top[j+1][i+1],d=top[j+1][i]
      shell.face(a,c,b);shell.face(a,d,c)
    }
    for(let k=0;k<border.length;k++) {
      const l=(k+1)%border.length
      shell.face(border[k],border[l],base[l]);shell.face(border[k],base[l],base[k])
    }
    const p=fanPoint(0,.5),bottom=shell.vertex([p[0],-root,p[1]],shade(.63,.5))
    shell.fan(base,bottom,false)
  })

  // Seat every fragment on the actual triangle in this tier, including
  // coarse, planar facets where the continuous fan would sit higher.
  function seat(q,t,x,z){
    const p=shell.positions,i0=Math.floor((q+1)*nx*.5),j0=Math.floor(t*nt)
    for(let j=Math.max(0,j0-1);j<=Math.min(nt-1,j0+1);j++)for(let i=Math.max(0,i0-1);i<=Math.min(nx-1,i0+1);i++){
      const a=3*top[j][i],c=3*top[j+1][i+1],dx=x-p[a],dz=z-p[a+2]
      const u=p[c]-p[a],v=p[c+2]-p[a+2]
      for(const b of [3*top[j][i+1],3*top[j+1][i]]){
        const s=p[b]-p[a],r=p[b+2]-p[a+2],det=u*r-v*s
        const U=(dx*r-dz*s)/det,V=(dz*u-dx*v)/det
        if(U>=-1e-6&&V>=-1e-6&&U+V<=1.000001)return p[a+1]+U*(p[c+1]-p[a+1])+V*(p[b+1]-p[a+1])
      }
    }
    throw Error('Scree contact fell outside the fan')
  }

  // Rejection sampling gives each fragment room. Fine scree accumulates
  // near the source, while the largest blocks travel farther downslope.
  const blocks=[],scale=Math.min(W/12,D/9),blockPlan=stream(seed,id,'talus/blocks')
  const attempts=2200,target=146
  for(let attempt=0;attempt<attempts&&blocks.length<target;attempt++) {
    const t=.158+.779*blockPlan()**.79,q=(blockPlan()*2-1)*.92
    const [x,z]=fanPoint(q,t)
    const R=scale*(.095+.455*t**1.35)*(.44+.96*blockPlan()**1.52)
    const aspect=.55+.4*blockPlan(),r=R*(.84+.16*aspect)
    if(z< -D*.189+r||Math.abs(q)*width(t)+r>width(t)*.98||t>.94-r/span*.42)continue
    if(blocks.some(b=>(b.x-x)**2+(b.z-z)**2<(b.r+r)**2))continue
    blocks.push({x,z,r,R,aspect,t,q})
  }
  for(let k=0;k<blocks.length;k++) {
    const {x,z,R,aspect,t,q}=blocks[k],r=stream(seed,id,'talus/block/'+k)
    const n=5+Math.floor(r()*3),angle=r()*Math.PI*2,c=Math.cos(angle),s=Math.sin(angle)
    const h=R*(.38+.78*r()),tiltX=(r()-.5)*.51,tiltZ=(r()-.5)*.51
    const tone=.573+.547*r(),warm=.18+.75*r()
    const corners=Array.from({length:n},(_,j)=>{
      const a=(j+(r()-.5)*.39)*2*Math.PI/n,rad=.77+.23*r()
      return [Math.cos(a)*R*rad,Math.sin(a)*R*aspect*rad]
    })
    if(level===2&&corners.length>5) {
      // Remove the least significant corner while retaining the same break
      // plane and overall orientation at a distance.
      let cut=0,least=Infinity
      for(let j=0;j<corners.length;j++) {
        const [a,b]=corners[(j+corners.length-1)%corners.length]
        const [u,v]=corners[j],[c,d]=corners[(j+1)%corners.length]
        const area=Math.abs((u-a)*(d-b)-(v-b)*(c-a))
        if(area<least){least=area;cut=j}
      }
      corners.splice(cut,1)
    }
    const y=seat(q,t,x,z)-.055*R
    const topShift=[(r()-.5)*R*.35,(r()-.5)*R*.35]
    const chip=r()*.22+.09
    const col=(v,j)=>shade(tone*v*(.95+.07*Math.sin(j*2.7+k)),warm)
    const rotate=(u,v)=>[x+c*u-s*v,z+s*u+c*v]
    shell.body(()=>{
      const ring=(scale,elev,light,offset=0)=>corners.map(([u,v],j)=>{
        const [px,pz]=rotate(u*scale+topShift[0]*offset,v*scale+topShift[1]*offset)
        const py=y+(elev===0?-.29*R:h*elev)+u*tiltX+v*tiltZ-.21*(pz-z)
        return shell.vertex([px,py,pz],col(light,j))
      })
      const rings=[ring(.86,0,.68)]
      if(level<2)rings.push(ring(1,.20,.88))
      else rings.push(ring(.98,.39,.91))
      if(level===0)rings.push(ring(.915,.79,1))
      rings.push(ring(1-chip,1,1.08,1))
      shell.loft(rings)
      shell.fan(rings[0],shell.vertex([x,y-.05-.05*R,z],col(.64,0)),false)
      const [tx,tz]=rotate(topShift[0],topShift[1])
      shell.fan(rings.at(-1),shell.vertex([tx,y+h*1.025,tz],col(1.08,0)),true)
    })
  }
  // The finest fraction is only resolved in the two closest tiers. Pack
  // the grains between the big blocks, never on top of a hidden overlap.
  const gravel=stream(seed,id,'talus/chips')
  for(let k=0;k<[770,305,0][level];k++){
    const t=.218+.7*gravel(),q=gravel()*1.76-.88,[x,z]=fanPoint(q,t)
    const R=scale*(.032+gravel()*.084)
    if(z< -D*.204||blocks.some(b=>(b.x-x)**2+(b.z-z)**2<(b.r+.41*R)**2))continue
    const y=seat(q,t,x,z),a=gravel()*Math.PI,c=Math.cos(a),s=Math.sin(a)
    const tone=.445+.58*gravel(),h=R*(.34+.7*gravel())
    shell.body(()=>{
      const ring=[[-1,-.38],[.18,-.73],[.86,.02],[.32,.68],[-.65,.57]].map(([u,v])=>
        shell.vertex([x+R*(c*u-s*v),y-R*.094,z+R*(s*u+c*v)],shade(tone,.51)))
      shell.fan(ring,shell.vertex([x,y-.49*R,z],shade(.42)),false)
      shell.fan(ring,shell.vertex([x+R*.3,y+h,z],shade(tone*1.22)),true)
    })
  }
  return shell
}
