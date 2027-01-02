import {stream} from '../geology.js'
import {createRockNoise} from '../landscaping-field.js'
import {Shell,clamp,lerp,ramp} from './shell.js'
import {crackNetwork,tidy,inset,centroid,area} from './voronoi.js'

// Rain dissolves fluted blades between widened joints. A blade ends in a
// blunt arete: at least `crest` metres thick at every tier.
export const crest=.14

function blade(shell,cell,{top,level,noise,r,rain,root,notch}) {
  const [cx,cz]=centroid(cell),n=cell.length
  // Principal axis of the footprint controls the direction of the ridge.
  let a=0,b=0,c=0
  for(const p of cell){a+=(p.x-cx)**2;b+=(p.y-cz)**2;c+=(p.x-cx)*(p.y-cz)}
  const angle=.5*Math.atan2(2*c,a-b),ux=Math.cos(angle),uz=Math.sin(angle)
  const length=[];let perimeter=0
  for(let k=0;k<n;k++){const p=cell[k],q=cell[(k+1)%n],l=Math.hypot(q.x-p.x,q.y-p.y);length.push(l);perimeter+=l}
  const flutes=Math.max(5,Math.round(perimeter/lerp(.5,.36,rain)))
  const m=level===2?Math.min(flutes+2,Math.max(6,n)):flutes*(level?2:4)
  const phase=r(),soft=.16
  const points=Array.from({length:m},(_,k)=>{
    let d=((k/m+phase)%1)*perimeter,j=0
    while(d>length[j]&&j<n-1){d-=length[j];j++}
    const p=cell[j],q=cell[(j+1)%n],t=d/length[j]
    // Pull corners towards the centre for a rounded footprint.
    const x=lerp(p.x,q.x,t)-cx,z=lerp(p.y,q.y,t)-cz
    const pull=1-soft*(1-Math.min(1,Math.min(t,1-t)*2.6))
    return [x*pull,z*pull]
  })
  // The axis and crest belong to the joint cell, not a resampled ring.
  let L=0,S=0
  for(const p of cell){
    const x=p.x-cx,z=p.y-cz
    L=Math.max(L,Math.abs(x*ux+z*uz));S=Math.max(S,Math.abs(-x*uz+z*ux))
  }
  const summits=1+Math.floor(r()*2.4),shift=r()*6.28,lean=[(r()-.5)*.14*top,(r()-.5)*.14*top]
  const tone=.9+.2*r()
  // Some blocks lose their crown along a cross joint before the flutes
  // converge. Keep the break height and orientation across all tiers.
  const broken=ramp(-.2,.36,noise.fbm2(cx*1.17+shift,cz*.82,2))
  const thin=Math.min(.97,Math.max(crest*.64/S,.29+.39*broken))
  // Cut a broad, tilted crown. If the rim follows an unbounded noise
  // profile, a centimetre of horizontal travel can produce a metre of
  // vertical relief. Limit its fall by both the radius and the height.
  const summit=top*(.952-.171*broken+.038*Math.cos(shift))
  // The first perimeter point survives every reduction. Start the dip
  // there, then interrupt it with a second strike on the other shoulder.
  const [ax,az]=points[0],along0=ax*ux+az*uz,across0=-ax*uz+az*ux
  const slope=.52+.43*rain-.41*broken
  const shoulder=(along,across)=>{
    const u=along/L
    const distance=Math.hypot((along-along0)*(.58+.23*broken),(across-across0)*thin)
    const plane=Math.max(0,along*.64+.48*across-.41*L)
    const wear=.32*Math.sin(u*summits*1.25+shift)
    return Math.min(.292*summit,distance*Math.max(.095,slope+wear)+Math.min(.4*distance,.51*plane))
  }
  const levels=level===0?[-root,.02,.13,.3,.48,.66,.82,.93,1]:level===1?[-root,.05,.32,.66,.9,1]:[-root,.35,.78,1]
  shell.body(()=>{
    const rings=levels.map((s,j)=>points.map(([x,z],k)=>{
      const along=x*ux+z*uz,across=-x*uz+z*ux,h=j?s:0
      // The faces steepen towards the crest and keep a finite top width.
      const w=lerp(1,thin,h**lerp(3.2,2,rain)),l=lerp(1,.6+.22*broken,h**2.2)
      // Solution flutes: concave channels with narrow ribs between them.
      const f=(k*flutes%m)/m
      const channel=level===2?0:Math.sqrt(Math.max(0,1-(2*f-1)**2))
      const depth=channel*(.1+.16*rain)*(.35+.65*ramp(0,.55,h))*(1-.55*ramp(.88,1,h))
      const rough=1+.12*noise.fbm3((cx+x)*1.8,h*top*1.6,(cz+z)*1.8,3)
        -.12*ramp(.55,.98,h)*ramp(-.23,.57,along/L*Math.cos(shift)+across/S*Math.sin(shift))
      // Standing water once cut a notch at the foot of the maze.
      const undercut=1-notch*Math.exp(-(((h*top-.62)/.28)**2))
      const u=along*l*rough*undercut*(1-depth*.55),v=across*w*rough*undercut*(1-depth)
      const side=Math.max(Math.abs(v),h>.9?crest*.5*Math.min(1,Math.abs(across)/(S*.4)):0)*Math.sign(across||1)
      const y=j?h*(summit-h*shoulder(along,across)):-root
      const q=[cx+u*ux-side*uz+lean[0]*h*h,y,cz+u*uz+side*ux+lean[1]*h*h]
      const film=noise.fbm3(q[0]*1.2,q[1]*.5,q[2]*1.2,3)
      // Blue-grey biofilm on open ribs, cream stone in sheltered channels.
      const open=ramp(.1,.85,h)*(1-channel*.5)
      const g=tone*(1.15-.29*open+.46*film)*(.63+.37*ramp(.02,.38,h))
      return shell.vertex(q,[g*(1.05-.05*open),g*(1.01-.01*open),g*(.95+.07*open)],[q[0],y,q[2]])
    }))
    shell.loft(rings)
    const center=(ring,lift,k)=>{
      const s=[0,0,0]
      for(const v of ring)for(let j=0;j<3;j++)s[j]+=shell.positions[3*v+j]/ring.length
      s[1]+=lift
      return shell.vertex(s,[k,k,k])
    }
    shell.fan(rings[0],center(rings[0],-.02,1),false)
    shell.fan(rings.at(-1),shell.vertex([cx+lean[0],summit-shoulder(0,0),cz+lean[1]],[.84,.85,.86]),true)
  })
}

export function tsingy({seed,id,level,form,size:[W,H,D],rain,root}) {
  const shell=new Shell(),r=stream(seed,id,'tsingy/joints'),noise=createRockNoise(Math.floor(r()*1e6)+23)
  const single=form==='blade',corridor=form==='corridor'
  const pitch=single?Math.min(W,D)*.8:lerp(1.3,1,rain),grike=lerp(.045,.15,rain)
  // The passage is a hard boundary for both networks. It stays walkable.
  const half=corridor?.55:0
  const ellipse=(z0,z1)=>{
    const out=[]
    for(let k=0;k<24;k++){
      const a=k/24*2*Math.PI,s=Math.sin(a),z=s*D/2
      // Folding the near arc onto the passage would run the outline back along itself.
      if(z<z0&&s>1e-9||z>z1&&s<-1e-9)continue
      out.push([Math.cos(a)*W/2,clamp(z,z0,z1)])
    }
    return out.filter(([x,z],k)=>{const q=out.at(k-1);return Math.hypot(x-q[0],z-q[1])>1e-6})
  }
  const areas=corridor?[ellipse(half,D),ellipse(-D,-half)]:[ellipse(-D,D)]
  for(const outline of areas) {
    const cells=single?[outline.map(([x,y])=>({x,y,edge:-1}))]:crackNetwork(outline,pitch,r,{relax:1,jitter:.95,stretch:1.42}).cells
    for(const raw of cells) {
      if(raw.length<3)continue
      const cell=inset(tidy(raw,pitch*.14),(p)=>p.edge===-1?0:grike)
      if(!cell)continue
      const [x,z]=centroid(cell)
      const d=Math.hypot(x/(W/2),z/(D/2))
      // Slender remnants collapse first. Height follows the footprint.
      const radius=Math.sqrt(Math.abs(area(cell))/Math.PI)
      const top=Math.min(single?H:radius*8.4,H*(single?1:clamp((1.02-.5*d**2.3)*(.8+.26*r()+.2*noise.fbm2(x*.7,z*.7,2)),.2,1)))
      blade(shell,cell,{top,level,noise,r,rain,root,notch:single?.1:.13+.08*rain})
    }
  }
  if(!shell.parts.length)throw RangeError('tsingy '+form+' size leaves no room for blades')
  return shell
}
