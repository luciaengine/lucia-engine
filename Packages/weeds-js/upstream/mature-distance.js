import {Vector3, Color, Euler, Matrix4, Float32BufferAttribute} from 'three'
import {build,stream} from './branching.js'
import {grain,grainScale,bridge,oakWeather,oakFibre,treeSkin,barkFibre,barkRate,barkOrigin,barkSpan,chartHeight} from './tree-skin.js'
import {projector,viewSpan,viewTexels} from './tree-projection.js'
import {crownLight,sampleShoot} from './crown-light.js'
import {frames,leafyFrame,panicle,seedBall,detailedForm,strandLength} from './mature.js'
import {storeSlopes,oakShootColour,oakRind} from './oak-shoot.js'
import {paintBlades} from './mature-close.js'
import {leafOptics} from './leaf-optics.js'

// Each tile carries bark in its first half and shoot projections below.
export const tile=1024
const V=Vector3
// Leave linear colour headroom for pale lichen on the dark oak swatch.
const barkGain=f=>f.summerOak&&f.skin==='furrows'?2.35:1
// Leave 24 texels between the middle cards and fully opaque bark
// so oblique mip filtering cannot draw a line along a card edge.
// Retain the old 220 texels per span, trimming only empty margins.
const patchX=896,patchSize=208,patchY=i=>640+i*224
// Allow headroom above the bud on custom lengths of the 1.54 m whip.
const patchScale=f=>220/((f.cluster??2.15)*(f.strand?(f.strand+.2)/(1.54+.2):1))
// Blade aspect ratio and overlap change the area lost to filtering.
// Keep the gains for each projection independent of the seasonal palette.
const projection={
  linden:{near:[2.43,2.35,2.94],fill:.90,coverage:.91,far:[.86,.71,1.01],mid:[1.52,1.45,1.58],split:true},
  horseChestnut:{near:[1.33,1.4,1.67],fill:.76,coverage:.721,far:[.63,.58,.55],mid:[.81,.87,.84]},
  plane:{near:[1.55,1.59,1.96],fill:.96,coverage:.87,far:[.73,.67,.91],mid:[1.08,1.08,1.16]},
  oak:{near:[1.88,1.88,2.27],fill:.98,coverage:.875,far:[.9,.75,1.02],mid:[.98,.97,1.03]},
  birch:{near:[1.96,1.94,1.98],fill:1.074,coverage:.945,far:[1.66,1.30,1.85],mid:[1.58,1.52,1.65]},
  beech:{near:[1.91,1.9,2.12],fill:.96,coverage:.88,far:[.83,.64,.82],mid:[1.16,1.12,1.32]}
}

// A strand occupies the height of its tile regardless of internode
// length. Use the same metric scale for baking and drawing the quad.
function sprayScale(f,id){
  return f.strand?147/(.12+strandLength(f,id)):130
}

// Keep the same subset of bare buds for the projected and solid
// shoots. Shorten it uniformly when space is tight at a distance.
export function bareShoots(tree,available=Infinity){
  const total=tree.instances.length
  const count=Math.max(0,Math.min(frames.get(tree).woodForm.strand?Math.ceil(total*.38):total,available))
  const ids=new Uint32Array(count)
  for(let i=0;i<count;i++)ids[i]=Math.floor(i*total/count)
  return ids
}

// Keep the original 18 m bake and cap the correction at the tallest
// calibrated crown. Shoot count grows with area, twig size stays metric.
const crownScale=height=>Math.max(1,Math.min(40,height)/18)

// Allocate by cumulative cohort size to carry rounding into the next
// cohort. Jitter inside disjoint intervals so a regular stride cannot
// repeatedly hit the same tips or the same one of eight twig variants.
function sampleCohorts(total,count,tips,basal,seed,shoots){
  const ids=new Uint32Array(count),random=stream(seed+317)
  const occupied=shoots&&new Set()
  let written=0
  for(let start=0;start<total;start+=tips){
    const end=Math.min(start+tips,total)
    let first=start
    // Keep basal shoots together for the detailed shoot pool.
    if(start===tips)for(let i=0;i<basal;i++)ids[written++]=first++
    const fixed=start?basal:0
    const n=fixed+Math.round((end-fixed)*(count-basal)/(total-basal))-written
    for(let i=0;i<n;i++){
      const lo=Math.floor(i*(end-first)/n),hi=Math.floor((i+1)*(end-first)/n)
      let k=lo+Math.floor(random()*(hi-lo))
      if(occupied){
        // Keep a fan on sparse forks before stacking another on the
        // same half-metre of wood. Stay within this cohort's stratum.
        for(let attempts=hi-lo;attempts>0;attempts--){
          const [,x,y,z]=shoots[first+k]
          const cell=Math.floor(2*x)+2048*(Math.floor(2*y)+2048*Math.floor(2*z))
          if(!occupied.has(cell)){occupied.add(cell);break}
          k=k+1===hi?lo:k+1
        }
      }
      ids[written++]=first+k
    }
  }
  return ids
}

// Sample the solid bark before unwrapping its middle mesh. The broad
// crown normal would otherwise tilt the whole foot away from the sky.
function projectBark(project,{points,faces,normals,coords,colors},form,size,pixels,relief,stride,ox,oy){
  const half=Math.PI*form.girth*form.height
  const p=new V(),from=new V(),to=new V(),side=new V(),coat=new Color(),mix=new Color()
  // Average the local bark and cavity in the same wrapped chart as the shader.
  // Deep corky fissures also shade each other, which a far view cannot resolve.
  const open=form.stem.cork?.83:.92
  const pigments=colors.map((base,i)=>{
    const [u,v]=coords[i]
    const x=Math.round(512+504*(u/half-2*Math.floor(.5+u/(2*half))))
    const y=Math.round(8+(chartHeight(v,form.skin)+barkOrigin)*barkRate)
    let r=0,g=0,b=0
    for(let j=-4;j<=4;j+=4)for(let k=-4;k<=4;k+=4){
      const offset=4*((oy+y+j)*stride+ox+x+k)
      const ao=relief[offset+3]/255
      r+=pixels[offset]*ao;g+=pixels[offset+1]*ao;b+=pixels[offset+2]*ao
    }
    return new Color(r,g,b).multiply(base).multiplyScalar(open*barkGain(form)/(9*255))
  })
  // Sub-texel spacing fills oblique triangles even at the root flare.
  for(let i=0;i<faces.length;i+=3){
    const A=faces[i],B=faces[i+1],C=faces[i+2]
    const a=points[A],b=points[B],c=points[C]
    if(Math.max(a.y,b.y,c.y)<0)continue
    const edge=Math.max(a.distanceTo(b),b.distanceTo(c),c.distanceTo(a))
    // At the shallow root flare a large footprint also catches the
    // broader section below. Sample that part at a fraction of a texel.
    const heel=form.stem.cork&&Math.min(a.y,b.y,c.y)<1.17*form.stem.R
    const steps=Math.max(1,Math.min(heel?144:48,Math.ceil(edge*(heel?900:384)/size)))
    for(let j=0;j<=steps;j++){
      from.lerpVectors(a,c,j/steps)
      to.lerpVectors(b,c,j/steps)
      const n=steps-j
      for(let k=0;k<=n;k++){
        p.lerpVectors(from,to,k/(n||1))
        if(p.y<0)continue
        const u=(n-k)/steps,v=k/steps,w=j/steps
        side.copy(normals[A]).multiplyScalar(u).addScaledVector(normals[B],v).addScaledVector(normals[C],w).normalize()
        coat.copy(pigments[A]).multiplyScalar(u)
        coat.add(mix.copy(pigments[B]).multiplyScalar(v))
        coat.add(mix.copy(pigments[C]).multiplyScalar(w))
        project(p,heel?.315:.61,coat,1,undefined,side)
      }
    }
  }
}

function bake(tree,frame,pixels,stride,ox,oy,maps,light,{fill,coverage,far},middle){
  const {nodes,woodForm}=frame, size=tree.height*viewSpan
  const depth=new Float32Array(tile*tile).fill(-Infinity)
  function spot(x,y,z,r,c,opacity=1,feather=0){
    // Integrate a one-texel edge for small middle-distance blades.
    // The fractional fringe contributes to the coarser mip levels.
    r+=feather*.5
    for(let j=Math.round(y-r);j<=y+r;j++)for(let i=Math.round(x-r);i<=x+r;i++){
      if(i<0||j<0||i>=tile||j>=tile||(i-x)**2+(j-y)**2>r*r)continue
      const k=j*tile+i
      if(depth[k]>z)continue
      depth[k]=z
      const o=((oy+j)*stride+ox+i)*4
      pixels[o]=Math.min(255,c.r*255);pixels[o+1]=Math.min(255,c.g*255)
      pixels[o+2]=Math.min(255,c.b*255);const area=feather?Math.min(1,(r-Math.hypot(i-x,j-y))/feather):1
      pixels[o+3]=Math.round(opacity*area*255)
    }
  }
  const white=new Color(),brown=new Color(woodForm.bark)
  spot(1000,998,1,6,white)
  // Tangent slope XY, normalized height and cavity. Bake signed
  // differences in metres before filtering the finished texture.
  const sample=new Color(),plate=new Color(),jitter=stream(87),heights=new Float32Array(1024*512)
  const circumference=woodForm.girth*tree.height*2*Math.PI
  const furrow=woodForm.skin==='furrows',gain=barkGain(woodForm)
  for(let y=0;y<512;y++)for(let x=0;x<1024;x++){
    const u=((x-8)/1008-.5)*circumference,v=(y-8)/barkRate-barkOrigin
    let h=grain(woodForm,u,v,sample.set(0xffffff))
    if(woodForm.summerOak&&furrow)h=oakWeather(woodForm,u,v,h,sample)
    const j=4*((oy+y)*stride+ox+x)
    heights[y*1024+x]=h
    const light=((furrow?183:woodForm.skin==='diamonds'?225:201)+24*(jitter()-.5))/gain
    const weather=woodForm.summerOak?0:Math.max(0,-Math.cos(2*Math.PI*u/circumference))*(woodForm.moss??1)
    const patch=furrow&&weather?barkFibre(u*.14,v*.35)+.3*barkFibre(u,v):0
    const lichen=weather*Math.min(1,Math.max(0,(patch-.84)*11))*sample.g
    const moss=weather*Math.min(1,Math.max(0,.91-v*.84))*Math.min(1,Math.max(0,(patch-.51)*5))
    pixels[j]=Math.min(255,light*sample.r*(1-.37*moss)+41*lichen)
    pixels[j+1]=Math.min(255,light*sample.g*(1+.095*moss)+61*lichen)
    pixels[j+2]=Math.min(255,light*sample.b*(1-.46*moss)+47*lichen)
    if(woodForm.skin==='plates'){
      pixels[j]=Math.min(255,255*sample.r)
      pixels[j+1]=Math.min(255,255*sample.g)
      pixels[j+2]=Math.min(255,255*sample.b)
    }
    pixels[j+3]=255
  }
  const relief=maps.relief
  for(let y=1;y<511;y++)for(let x=1;x<1023;x++){
    const k=y*1024+x,j=4*((oy+y)*stride+ox+x)
    const dx=(heights[k-1]-heights[k+1])*504/circumference
    const dy=(heights[k-1024]-heights[k+1024])*barkRate*.5
    const inv=125/Math.hypot(dx,dy,1)
    relief[j]=128+dx*inv;relief[j+1]=128+dy*inv
    relief[j+2]=Math.min(255,Math.max(0,128+heights[k]*2500))
    // Short and long horizons distinguish a narrow cut from a
    // uniformly low patch. Only higher neighbours obstruct the sky.
    let obstruction=0
    for(const step of [2,6]){
      if(x<step||y<step||x>=1024-step||y>=512-step)continue
      for(const dir of [-1,1]){
        obstruction+=Math.atan2(Math.max(0,heights[k+dir*step]-heights[k]),step*circumference/1008)
        obstruction+=Math.atan2(Math.max(0,heights[k+dir*step*1024]-heights[k]),step/barkRate)
      }
    }
    relief[j+3]=Math.round(250*Math.exp(-(woodForm.summerOak&&furrow?.244:.073)*obstruction))
  }
  // A small mirrored swatch supplies millimetre detail as the large
  // plates approach their texel limit. It shares the main colour atlas.
  // One millimetre per texel. The same signed height drives both
  // slopes and the cavity term. Keep a border for central differences.
  const fibre=new Float32Array(768*124)
  for(let y=0;y<124;y++)for(let x=0;x<768;x++){
    const u=x*.001,v=y*.001
    if(woodForm.summerOak&&furrow){
      fibre[y*768+x]=oakFibre(u,v)+.00024*(jitter()-.5)
      continue
    }
    const grain=barkFibre(u,v)
    const split=barkFibre(v*1.72,u*.54)
    const check=Math.max(0,1-26*Math.abs(split-.44))*Math.max(0,.8-grain)
    const weave=.0046*(grain-.5)+.0019*(barkFibre(3*u,2*v)-.5)+.00082*(jitter()-.5)-.003*check
    // Fine creases cross the face of smooth bark. Sheet-like birch
    // has less vertical fibre between the ledges and lenticels.
    if(woodForm.skin==='smooth'||woodForm.skin==='diamonds'){
      const ripple=barkFibre(v+.0024*(grain-.5),u*.57)
      fibre[y*768+x]=woodForm.skin==='smooth'?weave*.31+.0054*(ripple-.5):weave*.44+.0022*(ripple-.5)
    }else fibre[y*768+x]=weave
  }
  for(let y=1;y<123;y++)for(let x=1;x<767;x++){
    const k=y*768+x,j=4*((oy+y+900)*stride+ox+x)
    const dx=(fibre[k-1]-fibre[k+1])*500,dy=(fibre[k-768]-fibre[k+768])*500
    const inv=127/Math.hypot(dx,dy,1)
    const pit=Math.max(0,(fibre[k-1]+fibre[k+1]+fibre[k-768]+fibre[k+768])*.25-fibre[k])
    relief[j]=128+inv*dx;relief[j+1]=128+inv*dy
    relief[j+2]=Math.min(255,Math.max(0,128+fibre[k]*50000))
    relief[j+3]=Math.round(255*Math.exp(-860*pit))
  }
  // Paint individual blade outlines at projected shoot positions. A
  // minimum projected width keeps an edge-on blade from becoming a line.
  const growth=crownScale(tree.height)
  const whips=tree.leafCount&&woodForm.strand
  let middleSheet=false
  const {outline,leaf}=woodForm,mid=Math.floor(outline.length/2)
  const bladeLight=dy=>.8+.27*dy*dy
  // Along the oak cards keep the blade's slope and optical thickness.
  // Empty texels are zero, so a minified slope relaxes towards the shoot.
  const slopes=woodForm.summerOak?new Uint8Array(tile*464*4):null
  const incline=new V(),acrossBlade=new V()
  function blade(X,Y,offset,angle,l,w,tint,centred=0,bow=0,dz=0){
    // Evaluate the outline at the texel centre. A circular brush
    // dilates the pointed tip and merges adjacent blades.
    const extent=Math.ceil(Math.hypot(w+Math.abs(bow),l*.5))
    const {x:cx,y:cy,z}=offset,dx=Math.cos(angle),dy=Math.sin(angle)
    for(let v=Math.floor(cy)-extent;v<=cy+extent;v++)for(let u=Math.floor(cx)-extent;u<=cx+extent;u++){
      if(centred?Math.max(Math.abs(u),Math.abs(v))>=centred:Math.abs(u)>=82||v<=-10||v>=159)continue
      const t=((u-cx)*dx+(v-cy)*dy)/l+.5
      if(t<=0||t>=1)continue
      const q=t*(outline.length-1),m=Math.floor(q)
      const f=q-m,blend=slopes?f*f*(3-2*f):f
      const width=w*(outline[m]+(outline[m+1]-outline[m])*blend)
      const curve=4*t*(1-t)*bow
      const across=(v-cy)*dx-(u-cx)*dy-curve,lateral=Math.abs(across)
      const alpha=Math.min(1,width+(centred?.52:.77)-lateral)
      if(alpha<=0)continue
      const rib=Math.max(0,1-lateral*1.75)*(1-t*.58)
      const front=z+dz*(t-.5)
      if(depth[(Y+v)*tile+X+u]>front)continue
      if(slopes){
        const fold=Math.max(-1,Math.min(1,across/w))
        plate.copy(tint).multiplyScalar(.81+.24*t+.24*rib+.14*fold-.21*fold*fold)
      }else plate.copy(tint).multiplyScalar(.91+.72*rib)
      spot(X+u,Y+v,front,0,plate,alpha)
      if(slopes){
        const o=4*((Y+v-512)*tile+X+u)
        const curl=Math.max(-.48,Math.min(.48,(across/w)*.51)),rise=.54*(t-.5)
        slopes[o]=Math.max(0,Math.min(255,128+86*(incline.x+dy*curl+dx*rise)))
        slopes[o+1]=Math.max(0,Math.min(255,128+86*(incline.y-dx*curl+dy*rise)))
        slopes[o+2]=Math.min(255,Math.round(52+104*incline.z+93*rib))
        slopes[o+3]=255
        continue
      }
      if(centred||middleSheet)continue
      // Interpolating a signed distance lets the midrib be thinner than
      // a texel on the other species.
      const o=4*((oy+Y+v)*stride+ox+X+u)
      relief[o]=Math.min(255,Math.max(0,128+across*16))
      relief[o+1]=Math.round(255*t)
      relief[o+2]=Math.min(255,Math.round(96+64*(width-lateral)))
      relief[o+3]=255
    }
  }
  function paintShoot(i,group,turn,side=0,layer,mate){
    const paired=tree.leafCount&&woodForm.arms
    const t=tree.twigs[mate?mate.id:paired?i-i%2:i]
    const pose=mate?.turn??layer?.turn
    const unit=layer?layer.unit:turn?patchScale(woodForm):sprayScale(woodForm,i)
    const X=layer?layer.base:turn?patchX:i%4*192+96
    const Y=layer?layer.root:turn?patchY(group)-patchSize*.5+20:532+Math.floor(i/4)*192
    const a=new V(),b=new V(),c=new V(),tint=new Color()
    // Leave daylight between successive flushes. A short group at the
    // shoulder gives way to scattered buds and a single terminal leaf.
    const stockColour=new Color()
    const buds=turn?new Uint8Array(t.blades.length):null
    if(turn){
      const habit=stream(frame.seed+781*i+1231*group+Math.round(137*side))
      let density=0
      for(let j=0;j<buds.length-3;j++){
        if(j%3===0)density=habit.range(.05,.81)
        const chance=middleSheet?(.24+.64*density)*(1.08-.016*j):density*(1.22-.025*j)
        buds[j]=habit()<chance
      }
      buds[buds.length-1]=1
    }
    function fan(p){
      p.applyEuler(turn)
      const t=p.y/woodForm.strand
      p.x+=side*(1-Math.exp(-5*t))*woodForm.strand
    }
    if(!tree.leafCount||woodForm.candles||detailedForm(woodForm)){
      // Integrate tapered strokes into a coverage mask. Keep white
      // pigment outside the strokes to avoid black bilinear fringes.
      if(!tree.leafCount)for(let y=Y-16;y<Y+168;y++)for(let x=X-92;x<X+92;x++){
        const o=4*((oy+y)*stride+ox+x)
        pixels[o]=pixels[o+1]=pixels[o+2]=255
      }
      for(let j=0;j<t.woodIndices/18;j++){
        // In leaf only the leader and petioles of a hanging whip
        // carry blades. Bare laterals belong to the winter silhouette.
        if(whips&&j>=32&&j<50)continue
        if(turn&&j>=50&&!buds[j-50])continue
        // Rods are indexed together, but blades separate their vertices.
        const start=3*t.index[18*j]
        a.fromArray(t.position,start)
        b.fromArray(t.position,start+3)
        let stock
        if(slopes){
          // Project the centre and actual radius of the triangular rod.
          // Using its first corner alone can detach a short petiole.
          stock=c.fromArray(t.position,start+6).distanceTo(a)*unit/Math.sqrt(3)
          oakShootColour(stock/unit,stockColour)
          a.add(c).add(c.fromArray(t.position,start+12)).multiplyScalar(1/3)
          b.add(c.fromArray(t.position,start+9)).add(c.fromArray(t.position,start+15)).multiplyScalar(1/3)
        }
        if(turn){fan(a);fan(b)}
        if(pose){a.applyEuler(pose);b.applyEuler(pose)}
        const vertical=tree.leafCount&&!woodForm.strand&&!layer?123:unit
        const x=X+a.x*unit,y=Y+a.y*vertical,dx=(b.x-a.x)*unit,dy=(b.y-a.y)*vertical
        const norm=dx*dx+dy*dy||1,r=woodForm.strand?(j<32?.92-.013*j:.43):j<6?1-.075*j:.54
        const radius=slopes?Math.max(.22,stock+.083):turn?r*(middleSheet?.89:.37):layer?r*.72:r
        const opacity=turn?(middleSheet?.95:.70)-(middleSheet?.011:.013)*Math.min(31,j):1
        for(let v=Math.floor(y+Math.min(0,dy)-2);v<=y+Math.max(0,dy)+2;v++){
          for(let u=Math.floor(x+Math.min(0,dx)-2);u<=x+Math.max(0,dx)+2;u++){
            const along=Math.max(0,Math.min(1,((u-x)*dx+(v-y)*dy)/norm))
            const distance=Math.hypot(u-x-along*dx,v-y-along*dy)
            const node=slopes?Math.max(0,7*along-6):0
            const alpha=Math.min(1,.5+radius*(1-.18*along+.32*node)-distance)*opacity
            const o=4*((oy+v)*stride+ox+u)+3
            if(alpha<=0)continue
            if(layer?Math.max(Math.abs(u-X),Math.abs(v-Y))>=unit*1.14:Math.abs(u-X)>87||v<Y-13||v>Y+164)continue
            if(slopes){
              const index=v*tile+u,z=a.z+(b.z-a.z)*along
              if(z<depth[index])continue
              depth[index]=z
              const shade=1+.09*Math.sin(j+11*along)-.16*distance-.23*node
              // Account for the green vertex tint of the spray.
              pixels[o-3]=Math.min(255,Math.round(1180*stockColour.r*shade))
              pixels[o-2]=Math.min(255,Math.round(703*stockColour.g*shade))
              pixels[o-1]=Math.min(255,Math.round(1900*stockColour.b*shade))
              const k=4*(index-512*tile)
              slopes[k]=slopes[k+1]=128
              slopes[k+2]=slopes[k+3]=255
            }else if((turn||layer)&&pixels[o])continue
            pixels[o]=Math.max(pixels[o],Math.round(255*alpha))
            if(tree.leafCount&&!slopes){
              pixels[o-3]=126;pixels[o-2]=81;pixels[o-1]=48
            }
          }
        }
      }
    }
    // Divide large sprays between two azimuths. Keep whole blades
    // separate instead of flattening all six arms onto one plane.
    for(const [bud,k] of t.blades.entries()){
      if(paired&&Math.floor(bud*.61803398875*2)%2!==i%2)continue
      if(turn&&!buds[bud])continue
      a.fromArray(t.position,3*(k-mid*3))
      b.fromArray(t.position,3*(k+3*(outline.length-1-mid)))
      c.fromArray(t.position,3*k)
      // A subpixel margin on the smallest blades keeps the youngest
      // leaves from disappearing when the projection is filtered.
      const chord=b.distanceTo(a)*unit
      const l=turn?chord+.27*Math.max(0,4.35-chord):chord,w=l*leaf[2]*(woodForm.summerOak?.435:.405)
      if(turn){a.applyEuler(turn);b.applyEuler(turn);fan(c)}
      if(pose){a.applyEuler(pose);b.applyEuler(pose);c.applyEuler(pose)}
      if(paired&&i%2)for(const p of [a,b,c])p.set(-p.z,p.y,p.x)
      const angle=Math.atan2(b.y-a.y,b.x-a.x)
      const dy=Math.sin(angle)
      if(woodForm.summerOak){
        const dx=Math.cos(angle),dz=b.z-a.z,height=layer?unit:123
        // Anchor the silhouette at the petiole. Shorten an oblique blade
        // and keep its curved midrib and depth through the other blades.
        const projected=Math.hypot((b.x-a.x)*unit,(b.y-a.y)*height)
        const span=Math.max(.56*l,.26*l+.74*projected)
        const bend=dx*(c.y-a.y)*height-dy*(c.x-a.x)*unit
        c.x=a.x*unit+.5*span*dx
        c.y=a.y*height+.5*span*dy
        c.z=a.z+.5*dz
        acrossBlade.fromArray(t.position,3*(k+2)).sub(incline.fromArray(t.position,3*(k+1)))
        if(pose)acrossBlade.applyEuler(pose)
        incline.crossVectors(acrossBlade,b.sub(a)).normalize()
        if(incline.z<0)incline.negate()
        const breadth=w*(1.07+.22*incline.z)
        incline.z=1-bud%8/7
        tint.fromArray(t.color,3*k).multiplyScalar(bladeLight(dy))
        blade(X,Y,c,angle,span,breadth,tint,layer?unit*1.14:0,bend,dz)
        continue
      }
      tint.fromArray(t.color,3*k).multiplyScalar(turn ? .76+.48*dy*dy:.47+1.94*dy*dy)
      c.x*=unit;c.y*=woodForm.strand||layer?unit:123
      blade(X,Y,c,angle,l,w,tint,layer?unit*1.14:0)
    }
  }
  // A second lateral shares the socket and the otherwise empty space
  // between terminal clusters. Resolve both into the same depth, pigment
  // and slope charts, without adding another alpha-tested draw surface.
  const mates=slopes&&tree.twigs.map((_,i)=>{
    const turn=new Euler(.64+.14*Math.cos(i),.41*Math.sin(2.38*i+1.71),0)
    return {id:(i+3)%tree.twigs.length,turn,matrix:new Matrix4().makeRotationFromEuler(turn)}
  })
  for(const i of tree.twigs.keys()){
    paintShoot(i)
    if(mates)paintShoot(i,0,null,0,null,mates[i])
  }
  function paintWhips(){
    // The near mip chain also includes the two original patches. Use
    // fewer, connected whips for the middle sheets, with stronger stems.
    const groups=middleSheet?[[3,5,2,7,4,6,1],[2,4,1,6,3,5]]:
      [[3,5,2,7,4,3,6,1],[2,4,1,3,5,2,1]]
    const density=middleSheet?1+.47*(growth-1):growth>1?Math.max(1.75,growth):1
    const sweep=stream(frame.seed+2307)
    for(const [group,ids] of groups.entries()){
      const count=Math.round(ids.length*density)
      for(let j=0;j<count;j++){
        const spread=j/(count-1)-.5
        const side=middleSheet?spread*.65+sweep.range(-.031,.031):spread*.62+sweep.range(-.048,.048)
        const yaw=sweep.range(-3,3),roll=middleSheet?sweep.range(-.08,.12):sweep.range(-.2,.22)
        paintShoot(ids[j%ids.length],group,new Euler(0,yaw,roll,'ZYX'),side)
      }
    }
  }
  if(whips)paintWhips()
  if(tree.leafCount)paintBlades(pixels,stride,ox,oy,woodForm,relief)
  const mat=new Matrix4(),p=new V(),col=new Color(),s=508/size
  const scatter=tree.leafCount?(whips?1:.96):0
  const {project,finish}=projector(size,maps.far,maps.depth,stride,ox,oy,scatter)
  const pivot=new V(),from=new V(),to=new V(),expanded=new V()
  // Pendulous shoots already span long gaps. A full spread would
  // close the open veil. Compound leaflets overlap at the same bud,
  // losing less area as the projected centres move apart.
  const stretch=whips?Math.sqrt(growth):growth
  const overlap=woodForm.fingers>1?1+.36/growth**.72:1
  const opacity=(woodForm.coverage??1)*coverage*overlap*(slopes?1+.095/growth:1)
  projectBark(project,middle,woodForm,size,pixels,relief,stride,ox,oy)
  const side=new V(),coat=new Color()
  const twig=new Color(0x5b4632)
  if(woodForm.plateTint)twig.multiply(woodForm.plateTint)
  for(let j=woodForm.stem.next;j<nodes.length;j++){
    const node=nodes[j]
    if(node.root||node.rootBranch||middle.grown.has(j))continue
    const a=nodes[node.parent],n=Math.max(1,Math.ceil(a.p.distanceTo(node.p)*s))
    const bark=node.radius<.055?twig:brown
    for(let i=0;i<=n;i++){
      const radius=node.radius+(Math.min(a.radius,node.radius*1.35)-node.radius)*(1-i/n)
      project(p.lerpVectors(a.p,node.p,i/n),Math.max(.45,radius*viewTexels/size),bark)
    }
  }
  for(const {p:bud,length} of frame.flowers){
    col.set(0xfff8de)
    for(let i=0;i<4;i++)project(p.copy(bud).setY(bud.y+length*i/4),.84-i*.1,col)
  }
  // Scattered groups within a projection have their own light and air
  // gaps. Positions are relative to the bud, in metres in the sheet.
  const shaped=woodForm.profile==='beech'||woodForm.profile==='linden'
  const groups=[],random=stream(627)
  for(let i=0;i<2;i++){
    const patch=[]
    for(let j=-3;j<=3;j++)for(let k=-3;k<=3;k++){
      const x=j*.323+random.range(-.09,.09),y=k*.323+random.range(-.09,.09)
      if(Math.hypot(x,y)<.97)patch.push([x,y,random.range(.12,.176),random.range(.52,1.3)])
    }
    groups.push(patch)
  }
  const farTint=new Color(...(woodForm.farTint??[1,1,1])).multiply(new Color(...far))
  // The flat projection lacks summer oak's directional shoot visibility.
  // Match its average shade now that sheltered shoots get no direct sun.
  if(woodForm.summerOak)farTint.multiplyScalar(leafOptics.oak.summerProjection)
  // A distant canopy has no individual front or back faces. Average
  // both sides in open sky and let filtered light reach the interior.
  const exposed=new Color().fromArray(tree.surface.back).lerp(new Color(1,1,1),.5)
  const sheltered=new Color().fromArray(tree.surface.through).multiplyScalar(1/Math.PI)
  // Combine the actual blade orientation with the crown envelope. A
  // shared shoot normal would turn the whole spray into a single flake.
  const axes=tree.twigs.map(t=>t.blades.map(k=>{
    from.fromArray(t.position,3*(k+1))
    to.fromArray(t.position,3*(k+2)).sub(from)
    from.fromArray(t.position,3*(k-3))
    p.fromArray(t.position,3*(k+3)).sub(from)
    return new V().crossVectors(to,p).normalize()
  }))
  // Match the contrast of the painted sprays, allowing for the
  // foreshortening of a 3D blade when projected onto the sheet.
  const bladeLights=woodForm.summerOak&&tree.twigs.map(t=>t.blades.map(k=>{
    from.fromArray(t.position,3*(k-mid*3))
    to.fromArray(t.position,3*(k+3*(outline.length-1-mid))).sub(from)
    return 1.28*bladeLight(to.normalize().y)
  }))
  function projectShoot(id,x,y,z,expand,cushion){
    const t=tree.twigs[id]
    if(!tree.leafCount){
      // Cover the line between buds even when two projected endpoints
      // fall on opposite sides of a texel boundary.
      for(let j=0;j<t.woodIndices/18;j++){
        from.fromArray(t.position,j*18).applyMatrix4(mat)
        to.fromArray(t.position,j*18+3).applyMatrix4(mat)
        const steps=Math.max(1,Math.ceil(from.distanceTo(to)*s))
        for(let l=0;l<=steps;l++)project(p.lerpVectors(from,to,l/steps),.64,brown,.29)
      }
    }
    let bladeIndex=0
    for(const k of t.blades){
      p.fromArray(t.position,3*k).applyMatrix4(mat)
      pivot.set(x,y,z)
      const point=expand?expanded.copy(p).sub(pivot).multiplyScalar(stretch).add(pivot):p
      coat.fromArray(t.color,3*k).multiply(col)
      if(bladeLights)coat.multiplyScalar(bladeLights[id][bladeIndex])
      side.copy(axes[id][bladeIndex++]).transformDirection(mat)
      // Beech blades share a plane, so the profile of the layer dominates.
      if(woodForm.tiers)side.multiplyScalar(.26)
      project(point,Math.max(.39,woodForm.leaf[1]*.28*s),coat,opacity,pivot,side)
      // Project two actual clusters, preserving their gaps between shoots.
      if(cushion<2&&!whips&&!woodForm.summerOak){
        const dx=p.x-x,dy=p.y-y,scale=patchScale(woodForm)
        if(Math.max(Math.abs(dx),Math.abs(dy))*scale>100)continue
        for(const [gx,gy,r,light] of groups[cushion]){
          if((dx-gx)**2+(dy-gy)**2>r*r)continue
          white.fromArray(t.color,3*k).multiplyScalar(light)
          if(shaped){
            // Preserve the length and bearing of each blade. A folded
            // projection covers less area across the rib than face on.
            if(random()>fill*fill*.84)break
            from.fromArray(t.position,3*(k-mid*3))
            to.fromArray(t.position,3*(k+3*(outline.length-1-mid))).sub(from)
            // Heart-shaped blades also tip out of the plane along
            // their midrib. Match the mean projected length up close.
            const length=to.length()*scale*(woodForm.profile==='linden'?.9:1)
            to.transformDirection(mat)
            blade(patchX,patchY(cushion),pivot.set(dx*scale,dy*scale,p.z-z),
              Math.atan2(to.y,to.x),length,length*leaf[2]*.31,white,patchSize*.5)
          }else spot(patchX+dx*scale,patchY(cushion)+dy*scale,p.z-z,Math.min(3.2,woodForm.leaf[1]*28)*fill,white,1,1)
          break
        }
      }
    }
  }
  let shoot=0
  for(const [variant,x,y,z,yaw,pitch,R,G,B] of frame.instances){
    mat.makeRotationFromEuler(new Euler(pitch,yaw,0,'YXZ')).setPosition(x,y,z)
    col.copy(sheltered).lerp(exposed,light[shoot]).multiply(farTint).multiplyScalar(.78)
    col.setRGB(col.r*R,col.g*G,col.b*B)
    // Keep a representative sample even when extra laterals divide
    // the same leaf mass among a larger number of tips.
    const expand=stretch>1&&(shoot<frame.tips.length||shoot>=frame.tips.length+frame.basal)
    const cushion=shoot++%Math.min(frame.tips.length,211)
    projectShoot(variant,x,y,z,expand,cushion)
    if(mates){
      const {matrix,id}=mates[variant]
      mat.multiply(matrix)
      projectShoot(id,x,y,z,expand,cushion)
    }
  }
  finish()
  if(slopes){
    integrateSprays(pixels,depth,stride,ox,oy)
    storeSlopes(slopes,relief,stride,ox,oy,false)
    slopes.fill(0)
  }
  if(maps.middle){
    maps.middle.set(pixels)
    if(!whips&&!slopes&&!(tree.leafCount&&woodForm.tiers))return size
    middleSheet=true
    pixels=maps.middle
    depth.fill(-Infinity)
    // Keep the solid wood swatch at (1000,998) clear of both layouts.
    const start=whips?768:0
    for(let y=512;y<976;y++)pixels.fill(0,4*((oy+y)*stride+ox+start),4*((oy+y)*stride+ox+tile))
    if(whips)paintWhips()
    else{
      // Each fan starts at a single point on a drawn bough. Project the
      // original twigs into this plane, preserving their metric scale.
      const fan=stream(frame.seed+2561)
      for(let i=0;i<4;i++){
        const small=i>=2
        const base=small?patchX:i*384+192,root=small?patchY(i%2):704
        const count=slopes?(small?6:10):(small?5:7)
        const unit=small?88:119
        for(let j=0;j<count;j++){
          const angle=slopes?fan.range(-.34,.34)+(j-(count-1)/2)*4.45/count:
            fan.range(-.28,.28)+j*1.86*Math.PI/count+.29*i
          const turn=new Euler(fan.range(-.4,.4),0,angle,'ZXY')
          paintShoot((i+j)%8,0,null,0,{base,root,unit,turn})
        }
      }
    }
    if(slopes){
      storeSlopes(slopes,relief,stride,ox,oy,true)
      integrateSprays(pixels,depth,stride,ox,oy)
    }
  }
  return size
}

// The leaves obscure most secondary forks. Continue the solid boughs along
// their strongest shoots with two triangles per bend. Prefer thicker limbs
// if there are more leaders than the middle mesh can carry.
function branchStrips(nodes,grown,write,index){
  const axis=new V(),across=new V(),out=new V(),previous=new V()
  function next(node){
    let best
    for(const k of node.kids){
      const child=nodes[k]
      if(child.reach&&!child.spent&&(!best||child.radius>best.radius))best=child
    }
    return best
  }
  const starts=nodes.filter((node,i)=>grown.has(node.parent)&&!grown.has(i)&&
    !node.root&&!node.rootBranch&&!node.spent&&node.reach)
  starts.sort((a,b)=>b.radius-a.radius)
  let remaining=400
  for(const node of starts){
    let first=nodes[node.parent],last=node,start=-1
    while(last&&remaining){
      last=next(last)??last
      const child=next(last)
      axis.subVectors(child?.p??last.p,first.p).normalize()
      if(start<0){
        if(Math.abs(axis.y)>.82)previous.set(-first.p.z,0,first.p.x)
        else previous.set(0,1,0)
      }
      // Transport the last section to avoid a twist where the limb turns upright.
      across.copy(previous).addScaledVector(axis,-axis.dot(previous))
      if(across.lengthSq()<1e-8)across.set(0,0,1).cross(axis)
      if(across.lengthSq()<1e-8)across.set(1,0,0)
      previous.copy(across.normalize())
      out.crossVectors(axis,across)
      if(start<0)start=write(first.p,across,out,Math.min(first.radius,node.radius*1.22))
      const end=write(last.p,across,out,child?last.radius:last.radius*.18)
      index.push(start,end,start+1,start+1,end,end+1)
      start=end
      remaining--
      first=last;last=child
    }
  }
}

// Collapse runs between forks instead of dropping the leaders that
// carry buds. Reserve 1,600 cards even on unusually ramified trees.
function fanBranches(nodes,grown,write,index,oak){
  let axes=[]
  const across=new V(),out=new V()
  const limit=2800-index.length/3
  const kept=new Set(grown)
  const live=n=>n.reach&&!n.spent&&!n.root&&!n.rootBranch
  for(const [i,n] of nodes.entries()){
    if(grown.has(i)||!live(n))continue
    const children=n.kids.filter(k=>live(nodes[k]))
    if(children.length===1)continue
    let j=n.parent
    while(j>=0&&!kept.has(j))j=nodes[j].parent
    if(j<0)continue
    kept.add(i)
    const a=nodes[j],dir=n.p.clone().sub(a.p)
    const length=dir.length()
    if(!length)continue
    axes.push({a:a.p,b:n.p,dir:dir.divideScalar(length),length,
      width:Math.min(a.radius,n.radius*1.35),end:children.length?n.radius:0})
  }
  // Keep the full width through an oak fork. If necessary retire short
  // outer spurs where the spray itself can carry the last internode.
  if(oak){
    const stems=new Map(axes.map(axis=>[axis.b,axis]))
    for(const axis of axes){
      axis.parent=stems.get(axis.a)
      if(axis.parent)axis.parent.forks=(axis.parent.forks??0)+1
    }
    const area=axis=>axis.width*axis.length
    const cap=limit-Math.floor(limit*.068)
    let cost=axes.length+axes.filter(a=>a.forks).length
    while(cost>cap&&axes.length){
      const tips=axes.filter(a=>!a.forks).sort((a,b)=>area(a)-area(b))
      for(const tip of tips){
        if(cost<=cap)break
        tip.cut=true;cost--
        if(tip.parent&&!--tip.parent.forks)cost--
      }
      axes=axes.filter(a=>!a.cut)
    }
    for(const arm of axes){
      const parent=arm.parent
      if(!parent)continue
      const score=arm.width*(1+.66*arm.dir.dot(parent.dir))
      if(score>(parent.best??0)){parent.main=arm;parent.best=score}
    }
    // A ribbon can disappear edge-on. Give the broadest limbs a
    // second plane, carrying both planes through the bend.
    const broad=axes.filter(q=>q.main).sort((a,b)=>area(b)-area(a))
    for(let i=0;i<Math.min(broad.length,Math.floor((limit-cost)/2));i++)broad[i].cross=true
    const last=(limit-cost)%2?axes.find(q=>!q.main):null
    const tangent=new V(),tip=new V(),other=new V()
    for(const arm of axes){
      const {a,b,dir,width,end,length,parent,main}=arm
      const follows=parent?.main===arm
      if(follows)across.copy(parent.across)
      else{
        across.set(0,1,0).addScaledVector(dir,-dir.y)
        if(across.lengthSq()<.05)across.set(0,0,1).cross(dir)
        across.normalize()
      }
      out.crossVectors(dir,across).normalize()
      tangent.copy(dir)
      if(main)tangent.add(main.dir).normalize()
      other.crossVectors(tangent,across).normalize()
      tip.crossVectors(other,tangent)
      arm.across=tip.clone()
      // On a twisted strip the chord between the two centres misses
      // both triangles. Route the bud line over their shared diagonal.
      const radius=main?end:arm===last?.004:0
      if(radius)arm.shift=across.clone().multiplyScalar(follows?parent.end:width).addScaledVector(tip,-radius)
      for(let j=0;j<=(arm.cross?1:0);j++){
        const side=j?'second':'first'
        const root=follows?parent[side]:undefined
        const base=root??(j?write(a,out,across.negate(),width,a,0):write(a,across,out,width,a,0))
        const top=j?write(b,other,tip.negate(),end,a,length):write(b,tip,other,radius,a,length)
        arm[side]=top
        index.push(base,top,base+1)
        if(radius)index.push(base+1,top,top+1)
      }
    }
  }else{
    if(axes.length>limit)axes.length=limit
    const room=limit-axes.length,forks=axes.filter(q=>q.end)
    // Pair the last odd tip so that the remaining triangles fit whole fans.
    if((axes.length-forks.length)%2)forks.push(axes.find(q=>!q.end))
    for(let i=0;i<Math.min(room,forks.length);i++)forks[i].faces=1
    for(const {a,b,dir,width,end,length,faces} of axes){
      across.set(0,1,0).addScaledVector(dir,-dir.y)
      if(across.lengthSq()<.05)across.set(0,0,1).cross(dir)
      across.normalize()
      out.crossVectors(dir,across)
      const start=write(a,across,out,width,a,0)
      const tip=write(b,across,out,faces?end||.004:0,a,length)
      index.push(start,tip,start+1)
      if(faces)index.push(start+1,tip,tip+1)
    }
  }
  const offset=new V(),closest=new V()
  return bud=>{
    let best=Infinity
    for(const {a,dir,length,shift} of axes){
      offset.subVectors(bud,a)
      const t=Math.max(0,Math.min(length,offset.dot(dir)))
      const d=offset.addScaledVector(dir,-t).lengthSq()
      if(d<best){
        best=d
        closest.copy(a).addScaledVector(dir,t)
        if(shift)closest.addScaledVector(shift,Math.min(t,length-t)/length)
      }
    }
    return closest
  }
}

// Reserve every spray before spending spare near triangles on the
// smaller boughs. Each leader shares rings all the way to its last bud.
function planSections(frame,grown,index,chart){
  const {nodes,instances}=frame
  const arms=[],leader=new Map()
  let spare=(60000-index.length/3)/2-instances.length
  for(const [i,b] of nodes.entries()){
    if(grown.has(i)||b.reach===undefined||b.spent)continue
    const base=nodes[b.parent]
    const path=chart.get(base.p)??{u:Math.atan2(base.p.z,base.p.x)*frame.woodForm.stem.R,v:base.p.y}
    const length=base.p.distanceTo(b.p)
    chart.set(b.p,{u:path.u,v:path.v+length*grainScale(b.radius)})
    spare-=2
    let arm=leader.get(i)
    if(!arm){
      arm={steps:[],score:b.radius/(.8+base.p.y),sides:2}
      arms.push(arm)
    }
    arm.steps.push(i)
    let main
    for(const k of b.kids)if(!nodes[k].spent&&(main===undefined||nodes[k].radius>nodes[main].radius))main=k
    if(main!==undefined)leader.set(main,arm)
  }
  if(spare<=0)return
  arms.sort((a,b)=>b.score-a.score)
  const turns=new Set(),caps=new Set()
  // Pairs of triangles in one limb. A free limb closes its root with a
  // fan inside the parent and runs out in a point. The skin's old cap
  // already pays for both ends of a limb that continues the skin.
  function price({steps,sides,entry,shoulder,collar,bud,kinks}){
    if(sides<3)return 2*steps.length
    const rows=steps.length*(1+(kinks??0))+(shoulder?1:0)+(collar?2:0)-(entry||bud?0:1)
    return sides*rows+(entry?0:sides-1)
  }
  function spend(arm,change,reserve=0){
    const extra=price({...arm,...change})-price(arm)
    if(spare-extra<reserve)return false
    spare-=extra
    return Object.assign(arm,change)
  }
  // Give the limbs a closed section first. Spend the remaining pairs
  // on the roundness and bends of the thickest, lowest branches.
  for(const arm of arms){
    const i=arm.steps[0],entry=chart.get(nodes[nodes[i].parent].p)
    const joined=entry?.next===i?{entry}:{}
    if(!spend(arm,{sides:3,...joined})||!arm.entry)continue
    caps.add(entry.cap)
    spend(arm,{sides:4})
  }
  // The lowest twigs come within reach of the lens. They swell where
  // they leave the bough, bend at a node and end in a bud.
  const low=arms.filter(a=>a.sides>2&&!a.entry).sort((a,b)=>nodes[a.steps[0]].p.y-nodes[b.steps[0]].p.y)
  const reserve=Math.floor(spare*.3)
  for(const arm of low)if(!spend(arm,{sides:4,collar:true,bud:true,kinks:1},reserve))break
  for(const arm of arms){
    if(arm.sides<3)continue
    if(arm.entry?.cut)spend(arm,{shoulder:true})
    const target=Math.min(6,3+Math.floor(arm.score*168))
    while(arm.sides<target&&spend(arm,{sides:arm.sides+1}));
    for(let j=1;j<arm.steps.length&&spare>=arm.sides;j++){
      const a=nodes[arm.steps[j-1]],b=nodes[arm.steps[j]]
      if(a.radius<.052||a.dir.dot(b.dir)>.91)continue
      turns.add(a)
      spare-=arm.sides
    }
  }
  // A spur standing alone on an old scaffold can be exposed from
  // socket to tip. Reassign only short twig rings, never a limb's
  // allowance: three sheltered spurs give up 12 pairs each, exactly
  // paying for two more bends and eight sides on the exposed one.
  const spurs=low.filter(a=>a.collar&&a.steps.length===1&&a.sides===4&&nodes[a.steps[0]].radius<.06)
  for(let j=0;j+3<spurs.length;j++){
    const arm=spurs[j],n=nodes[arm.steps[0]]
    if(nodes[n.parent].radius<3*n.radius)continue
    for(let i=0;i<3;i++)spend(spurs.pop(),{collar:false,kinks:0})
    spend(arm,{sides:8,kinks:3})
  }
  return {arms,turns,caps}
}

// A full-width ring and a lighter one can have different numbers of
// vertices. Match the grain on the two cheeks and wrap across the cut
// before interpolation, just as on the parent branch.
function alignSection({points,coords},{rim,centre,u},sides,width,wrap,repeat,x){
  const n=rim.length
  const split=rim.some(k=>Math.abs(coords[k][0]-u)>.5*wrap)
  const arc=split&&u<0?u+wrap:u
  const offset=rim.map(k=>{
    const d=coords[k][0]-u
    return (d-Math.round(d/wrap)*wrap)/width
  })
  function sample(t){
    const k=Math.floor(t)
    return offset[k%n]+(t-k)*(offset[(k+1)%n]-offset[k%n])
  }
  // The chart turns back on the upper side. Avoid a phase that samples
  // the same fibre twice and stretches it over a whole face.
  let at=0,best=-1
  for(let i=0;i<n;i++){
    let previous=offset[i],min=Infinity
    for(let j=1;j<=sides;j++){
      const next=sample(i+n*j/sides)
      min=Math.min(min,Math.abs(next-previous))
      previous=next
    }
    if(min>best){at=i;best=min}
  }
  x.subVectors(points[rim[at]],centre).normalize()
  const offsets=Array.from({length:sides},(_,j)=>sample(at+n*j/sides))
  const loop=rim.map((_,j)=>{
    const k=rim[(at+j)%n]
    return split&&coords[k][0]<0?repeat(k):k
  })
  return {arc,offsets,loop}
}

function oakSections(frame,skin,index,chart,repeat,emit){
  const plan=planSections(frame,skin.grown,index,chart)
  if(!plan)return
  const {arms,turns,caps}=plan,{nodes}=frame
  // The old cap pays for the stitch and the cap at the true tip.
  // Removing faces here retains vertex numbers on both sides of UV cuts.
  if(caps.size){
    const {faces}=skin
    let write=0
    for(let i=0;i<faces.length;i+=3){
      if(caps.has(faces[i])||caps.has(faces[i+1])||caps.has(faces[i+2]))continue
      for(let j=0;j<3;j++)index[write++]=index[i+j]
    }
    index.length=write
  }
  const x=new V(),y=new V(),axis=new V(),point=new V(),normal=new V(),from=new V()
  const wrap=2*Math.PI*frame.woodForm.stem.R,joined=new Set(skin.grown)
  for(const {steps,sides,entry,shoulder,collar,bud,kinks} of arms){
    if(sides===2)continue
    const tip=nodes[steps[0]],base=nodes[tip.parent]
    x.set(-tip.dir.z,0,tip.dir.x)
    const match=entry&&alignSection(skin,entry,sides,base.radius*grainScale(base.radius),wrap,repeat,x)
    const arc=match?.arc??chart.get(tip.p).u
    let last=match?.loop
    const spur=kinks===3
    let neckAt=0
    function ring(centre,dir,r,v,dormant,shade,flare=0){
      x.addScaledVector(dir,-dir.dot(x))
      if(x.lengthSq()<1e-6)x.set(0,0,1).cross(dir)
      x.normalize();y.crossVectors(dir,x)
      let start
      for(let j=0;j<(entry?sides:sides+1);j++){
        // Both ends of the open chart meet in exactly the same point.
        const a=2*Math.PI*(j%sides)/sides
        normal.copy(x).multiplyScalar(Math.cos(a)).addScaledVector(y,Math.sin(a))
        const rib=.058*Math.sin(2*a+.94*v)+.031*Math.cos(3*a-.43*v)
        point.copy(centre).addScaledVector(normal,r*(1+rib*(spur?.37:1)))
        if(flare)normal.addScaledVector(dir,flare).normalize()
        const u=arc+(match?match.offsets[j]:2*Math.PI*j/sides-Math.PI)*r*grainScale(r)
        // Measure the first years of cork in metres, not in stretched
        // plate-bark coordinates. Avoid pinching the seams at the tip.
        const k=emit(point,normal,u,v,dormant,shade*(1+rib*(spur?.34:1)),r)
        if(spur&&skin.shoulders)skin.shoulders[k]=[.084*j/sides,centre.distanceTo(base.p),0]
        if(!j)start=k
        if(!entry&&j&&last!==undefined){
          const lo=last+j
          index.push(lo-1,lo,k-1,k-1,lo,k)
        }
      }
      if(entry){
        const loop=Array.from({length:sides},(_,j)=>start+j)
        bridge(last,loop,index)
        last=loop
      }else last=start
    }
    if(shoulder){
      const {cut,v}=entry
      axis.copy(tip.dir).lerp(base.dir,.21).normalize()
      ring(base.p.clone().addScaledVector(tip.dir,cut),axis,base.radius,v+cut*grainScale(base.radius),tip.dormant,1)
    }else if(!entry){
      // Start inside the carrying section, including the small setback
      // at a crook. Extending an offshoot backwards pierces the far wall.
      const support=chart.get(base.p)
      // A parent of three sides is only half as deep at its flats. The
      // detailed skin narrows towards its cap, so root further back there.
      const tapers=support?.cap===undefined&&joined.has(tip.parent)&&!base.kids.some(k=>joined.has(k))
      const deep=base.radius*(tapers?.3:.45)
      const wide=Math.min(collar?base.radius*.8:deep,tip.radius*(collar?1.5:1.23))
      const start=support?.v??base.p.y,scale=grainScale(tip.radius)
      from.copy(support?.centre??base.p)
      if(tapers)from.addScaledVector(base.dir,-1.2*base.radius)
      ring(from,tip.dir,Math.min(wide,deep),start,tip.dormant,.74)
      for(let j=2;j<sides;j++)index.push(last,last+j,last+j-1)
      if(collar){
        // The rind of the bough rolls up against the twig. Find where
        // the axis leaves the parent and settle the swelling there.
        const span=from.distanceTo(tip.p),across=Math.sqrt(Math.max(.09,1-tip.dir.dot(base.dir)**2))
        const at=Math.min(.42*span,base.radius/across)
        const end=steps.length>1?tip.radius:tip.dormant?.0019:.0064,neck=Math.min(.6*span,at+1.9*tip.radius)
        neckAt=neck/span
        const width=tip.radius*1.1+(end-tip.radius*1.1)*neckAt
        ring(from.clone().lerp(tip.p,at/span),tip.dir,wide,start+at*scale,tip.dormant,.6,spur?.72:0)
        ring(from.clone().lerp(tip.p,neckAt),tip.dir,width,start+neck*scale,tip.dormant,.94)
      }
    }
    for(let j=0;j<steps.length;j++){
      const b=nodes[steps[j]],next=nodes[steps[j+1]]
      skin.grown.add(steps[j])
      axis.copy(b.dir)
      if(next)axis.add(next.dir).normalize()
      const parent=nodes[b.parent],span=parent.p.distanceTo(b.p)
      const v=chart.get(b.p).v
      if(spur){
        const end=b.dormant?.0019:.0064
        for(const [q,side] of [[.27,1],[.62,-1],[.85,.6]]){
          const t=neckAt+(1-neckAt)*q
          const r=b.radius*1.1*(1-t)+end*t
          const centre=parent.p.clone().lerp(b.p,t).addScaledVector(x,side*Math.min(.39*r,.011*span))
          ring(centre,b.dir,r,v-(1-t)*span*grainScale(b.radius),b.dormant,.92)
        }
      }else if(kinks){
        // Alternate buds pull the axis to and fro. Stay inside the
        // radius, so a shoot on the straight axis keeps its footing.
        const t=.58+.17*Math.sin(5.3*steps[j]),end=next?b.radius:b.dormant?.0019:.0064
        const r=(j?parent.radius:b.radius*1.1)*(1-t)+end*t,side=Math.sin(2.4*steps[j]+1.7*j)<0?-1:1
        const centre=from.copy(parent.p).lerp(b.p,t).addScaledVector(x,side*Math.min(.7*r,.02*span)).clone()
        ring(centre,b.dir,r*1.07,v-(1-t)*span*grainScale(b.radius),b.dormant,.9)
      }
      if(turns.has(b)){
        const cut=Math.min(.91*b.radius,.29*span,.29*b.p.distanceTo(next.p))
        ring(b.p.clone().addScaledVector(b.dir,-cut),axis.lerp(b.dir,.53).normalize(),b.radius,v-cut*grainScale(b.radius),b.dormant,1)
        ring(b.p.clone().addScaledVector(next.dir,cut),axis.copy(next.dir).lerp(b.dir,.21).normalize(),b.radius,v+cut*grainScale(b.radius),b.dormant,1)
      }else if(next||entry||bud){
        const r=next?b.radius*(b.kids.length>1?1.09:1):b.dormant?.0019:.0064
        ring(b.p,axis,r,v,b.dormant,next?1:1.13)
      }
    }
    // Close every limb in a point, either on the last bud itself or
    // with a short terminal bud in front of the full section.
    const end=nodes[steps.at(-1)],radius=end.dormant?.0019:.0064
    const length=entry||bud?1.9*radius:0
    const k=emit(point.copy(end.p).addScaledVector(end.dir,length),end.dir,arc,chart.get(end.p).v+length,end.dormant,.8,radius)
    for(let j=0;j<sides;j++){
      if(entry)index.push(last[j],last[(j+1)%sides],k)
      else index.push(last+j,last+j+1,k)
    }
  }
}

// Trim only empty margins, preserving the original pivot, texel scale
// and several filter taps of clearance. The eight sprays are asymmetric.
function sprayBounds(pixels,stride,x,y,size,fan=false){
  let left=size/2,right=left,top=fan?left:14,bottom=top
  for(let j=0;j<size;j++)for(let k=0;k<size;k++){
    if(!pixels[4*((y+j)*stride+x+k)+3])continue
    left=Math.min(k,left);right=Math.max(k+1,right)
    bottom=Math.min(j,bottom);top=Math.max(j+1,top)
  }
  if(fan){
    // Fans are centred on the wood. Retain the same centre and an
    // extra mip of padding for the middle-distance handover.
    const u=Math.max(0,Math.min(left,size-right)-14)/size
    const v=Math.max(0,Math.min(bottom,size-top)-14)/size
    return {left:u,right:1-u,bottom:v,top:1-v}
  }
  return {left:Math.max(0,left-4)/size,right:Math.min(size,right+4)/size,
    bottom:Math.max(0,bottom-4)/size,top:Math.min(size,top+4)/size}
}

export function matureLevels(tree,pixels,stride,ox,oy,maps){
  const frame={...leafyFrame(tree)}
  const {nodes,woodForm,tips}=frame,visibility=crownLight(tree,woodForm,frame.instances)
  const light=frame.instances.map(instance=>Math.min(1,2.4*sampleShoot(visibility,instance)))
  const sun=visibility.sun&&frame.instances.map(instance=>{
    const rays=visibility.sun.map(sample=>sampleShoot(sample,instance))
    const sky=sampleShoot(visibility,instance)
    const thickness=.96-.32*sky+.08*Math.sin(instance[1]*9+instance[3]*7)
    return {rays,sky,thickness}
  })
  // The resting tint predates the loaded pose. Temper it with the actual
  // sky above the flush and a little cohort variation. All three levels
  // (and the promoted blades) inherit this colour from the same socket.
  if(sun&&woodForm.dense)frame.instances=frame.instances.map((row,i)=>{
    const [id,x,y,z,yaw,pitch,r,g,b]=row
    const light=Math.max(0,Math.min(1,2.75*sun[i].sky+.55*y/tree.height-.87))
    const warm=light*light*(3-2*light),flush=.09*Math.sin(x*7+y*3+z*5+id)
    return [id,x,y,z,yaw,pitch,r*(.48+.78*warm+flush),g*(.76+.51*warm+.53*flush),b*(1.78-.68*warm-flush)]
  })
  const profile=projection[woodForm.profile]??projection.linden
  const gain=new Color(...profile.near)
  if(woodForm.summerOak)gain.multiply(new Color(.975,1.015,.92))
  // Keep the full bare framework in winter. Wide branching crowns have
  // more leaders to continue, so simplify their hidden collars earlier.
  const woodLimit=tree.leafCount?(woodForm.tiers||woodForm.mantle?60:72):undefined
  const boughs=treeSkin(nodes,woodForm,1,2,woodLimit)
  let nearScale=1
  const size=bake(tree,frame,pixels,stride,ox,oy,maps,light,profile,boughs)
  const bounds=woodForm.summerOak?tree.twigs.map((_,i)=>
    sprayBounds(pixels,stride,ox+192*(i%4)+6,oy+518+Math.floor(i/4)*192,180)):null
  // The far bake keeps its original boughs. Trade hidden collars for
  // the terminal branches that support the projected fans.
  const oak=woodForm.summerOak&&!!maps.middle
  const fansAt=oak?[0,1].map(i=>sprayBounds(maps.middle,stride,ox+16+384*i,oy+528,352,true)):null
  const layered=oak||tree.leafCount&&woodForm.tiers&&!woodForm.strand
  const middle=layered?treeSkin(nodes,woodForm,1,2,oak?36:24):boughs
  return [0,1,2].map(level=>{
    const pos=[],nor=[],uv=[],col=[],index=[],loose=[],horizon=[]
    let sky=1
    const vertex=(p,n,c,u,v,w)=>{
      pos.push(p.x,p.y,p.z);nor.push(n.x,n.y,n.z);col.push(c.r,c.g,c.b)
      uv.push((ox+u)/stride,(oy+v)/stride);loose.push(w);horizon.push(sky)
      return loose.length-1
    }
    const p=new V(),n=new V(),c=new Color(),mat=new Matrix4(),turn=new Matrix4()
    let barkCount=0,coords,attach,shoulders
    if(level<2){
      const skin=level?middle:treeSkin(nodes,woodForm,0)
      coords=skin.coords
      shoulders=skin.shoulders
      if(skin.chart)for(let i=0;i<coords.length;i++)coords[i][3]=skin.radii[i]
      const half=Math.PI*woodForm.girth*tree.height
      function bark(j,u){
        const point=skin.points[j],v=coords[j][1]
        sky=Math.min(1,(woodForm.summerOak?1.67:2.25)*visibility(point.x,point.y,point.z))
        c.copy(skin.colors[j])
        return vertex(point,skin.normals[j],c,512+504*u/half,
          8+(v+barkOrigin)*barkRate,0)
      }
      for(let j=0;j<skin.points.length;j++){
        skin.colors[j].multiplyScalar(1.01*barkGain(woodForm))
        bark(j,coords[j][0])
      }
      // Unwrap across the angular cut before interpolation. Only the
      // texture lookup wraps back into the tile, never its derivatives.
      const copies=new Map()
      function repeat(j){
        if(!copies.has(j)){
          const [u,v,h]=coords[j]
          copies.set(j,bark(j,u+2*half))
          if(shoulders)shoulders[coords.length]=shoulders[j]
          coords.push([u+2*half,v,h,coords[j][3]])
        }
        return copies.get(j)
      }
      for(let i=0;i<skin.faces.length;i+=3){
        const tri=skin.faces.slice(i,i+3),arc=tri.map(j=>coords[j][0])
        const split=Math.max(...arc)-Math.min(...arc)>half
        for(const j of tri){
          index.push(split&&coords[j][0]<0?repeat(j):j)
        }
      }
      sky=1
      barkCount=coords.length
      if(level&&tree.leafCount){
        c.set(woodForm.bark)
        if(layered)c.multiplyScalar(oak?.86*barkGain(woodForm):.36)
        const branches=layered?fanBranches:branchStrips
        // Carry the metric bark chart through each fork. A vertical
        // projection would smear the grain on the lowest, level boughs.
        const chart=oak?skin.chart??new Map():null
        attach=branches(nodes,skin.grown,(centre,across,out,width,from,length)=>{
          const start=loose.length
          sky=Math.min(1,1.8*visibility(centre.x,centre.y,centre.z))
          let u,v
          if(chart){
            const parent=chart.get(from)
            u=parent?.u??Math.atan2(from.z,from.x)*half/Math.PI
            v=(parent?.v??from.y)+length*grainScale(width)
            chart.set(centre,{u,v})
          }
          for(const sign of [-1,1]){
            n.copy(across).multiplyScalar(sign).addScaledVector(out,.55).normalize()
            p.copy(centre).addScaledVector(across,width*sign)
            if(chart){
              const arc=u+1.24*sign*width*grainScale(width)
              coords.push([arc,v,0,width])
              vertex(p,n,c,512+504*arc/half,8+(v+barkOrigin)*barkRate,0)
            }else vertex(p,n,c,1000,998,0)
          }
          return start
        },index,oak)
        barkCount=coords.length
      }else if(!level&&skin.grown){
        const chart=woodForm.summerOak?skin.chart??new Map():null
        if(chart){
          const old=new Color(woodForm.bark),dry=new Color(0x88765c)
          oakSections(frame,skin,index,chart,repeat,(point,normal,u,v,dormant,shade,radius)=>{
            coords.push([u,v,0,radius])
            sky=Math.min(1,1.67*visibility(point.x,point.y,point.z))
            c.copy(old).lerp(dry,dormant?.79:.09).multiplyScalar(barkGain(woodForm)*shade)
            return vertex(point,normal,c,512+504*u/half,8+(v+barkOrigin)*barkRate,0)
          })
          barkCount=coords.length
        }
        // Keep the remaining axes visible even when seen edge-on.
        c.set(woodForm.bark)
        if(chart)c.multiplyScalar(barkGain(woodForm))
        const spent=chart?c.clone().lerp(new Color(0x88765c).multiplyScalar(barkGain(woodForm)),.79):null
        for(const [i,b] of nodes.entries()){
          if(skin.grown.has(i)||b.reach===undefined||b.spent)continue
          const a=nodes[b.parent]
          const u=new V(-b.dir.z,0,b.dir.x)
          if(u.lengthSq()<1e-8)u.set(1,0,0)
          u.normalize()
          const v=u.clone().cross(b.dir)
          const timber=b.dormant?spent:c
          const path=chart?.get(b.p)
          const wide=Math.min(a.radius,b.radius*1.23),thin=b.kids.length?b.radius:b.dormant?.0019:.006
          sky=visibility(b.p.x,b.p.y,b.p.z)
          for(const axis of [u,v]){
            const j=loose.length
            for(const sign of [-1,1]){
              n.copy(axis).multiplyScalar(sign)
              if(path){
                const start=chart.get(a.p)?.v??a.p.y
                const root=path.u+1.24*wide*sign*grainScale(wide)
                const tip=path.u+1.24*thin*sign*grainScale(thin)
                coords.push([root,start,0,wide],[tip,path.v,0,thin])
                vertex(p.copy(a.p).addScaledVector(n,wide),n,timber,512+504*root/half,8+(start+barkOrigin)*barkRate,0)
                vertex(p.copy(b.p).addScaledVector(n,thin),n,timber,512+504*tip/half,8+(path.v+barkOrigin)*barkRate,0)
              }else{
                vertex(p.copy(a.p).addScaledVector(n,wide),n,timber,1000,998,0)
                vertex(p.copy(b.p).addScaledVector(n,thin),n,timber,1000,998,0)
              }
            }
            index.push(j,j+1,j+2,j+2,j+1,j+3)
          }
        }
        if(chart)barkCount=coords.length
      }
    }

    if(level<2&&frame.flowers.length){
      const whorls=level?1:3
      const available=(level?4400:45000)-index.length/3
      const count=Math.min(frame.flowers.length,Math.floor(available/(5*whorls)))
      for(let i=0;i<count;i++){
        const flower=frame.flowers[Math.floor(i*frame.flowers.length/count)]
        panicle(flower,whorls,(p,n,c)=>index.push(vertex(p,n,c,1000,998,0)))
      }
    }
    if(!level)for(const head of frame.fruit){
      if(index.length/3+14>45000)break
      sky=visibility(head.p.x,head.p.y,head.p.z)
      seedBall(head,5,(p,n,c)=>index.push(vertex(p,n,c,1000,998,0)))
    }
    const leafStart=loose.length,sprayStart=index.length
    let sprays=0,ids,cardScale=1
    if(!tree.leafCount&&level<2){
      c.set(0x51331f)
      if(woodForm.plateTint)c.multiply(woodForm.plateTint)
      ids=bareShoots(tree,Math.floor(((level?6000:60000)-index.length/3)/2))
      sprays=ids.length
      for(const bud of ids){
        const [id,x,y,z,yaw,pitch]=frame.instances[bud]
        mat.makeRotationFromEuler(new Euler(pitch,yaw,0,'YXZ')).setPosition(x,y,z)
        const span=woodForm.strand?180/sprayScale(woodForm,id):1.38
        sheet(x,y,z,span,span,id%4*192+6,518+Math.floor(id/4)*192,180,180,false)
      }
    }
    function sheet(x,y,z,w,h,u,v,du,dv,fold,bend=fold?.105:0,offset,crop){
      const steps=fold?2:1,base=loose.length
      const pivot=offset??(level===2?0:level&&tree.leafCount?.5:woodForm.strand||woodForm.candles?14/180:.104)
      for(let i=0;i<=steps;i++)for(let j=0;j<=1;j++){
        const t=crop?(i?crop.right:crop.left):i/steps,rise=crop?(j?crop.top:crop.bottom):j
        p.set((t-.5)*w,(rise-pivot)*h,fold?(i===1?bend:0):bend*(t-.5)*rise).multiplyScalar(cardScale).applyMatrix4(mat)
        // Preserve the shoot's pitch and azimuth under the radial bias.
        n.set(0,0,1).transformDirection(mat)
        n.set(n.x+x*.068,n.y+.29+(y-tree.height*.51)*.05,n.z+z*.068).normalize()
        if(level===2)n.set(0,.84,.54)
        vertex(p,n,c,u+du*t,v+dv*rise,level===2||!tree.leafCount?0:j)
      }
      for(let i=0;i<steps;i++){
        const k=base+i*2
        index.push(k,k+2,k+1,k+1,k+2,k+3)
      }
    }
    if(level===2){
      for(let i=0;i<2;i++){
        mat.makeRotationY(-i*Math.PI/2)
        sheet(0,0,0,size,size,2+i*512,2,508,508,false)
      }
    }else if(tree.leafCount){
      const fans=level&&layered
      const hanging=level&&woodForm.strand
      const variation=stream(fans||hanging?frame.seed+261:261),rotation=new Euler()
      const middleTint=new Color(...(woodForm.middleTint??[1,1,1]))
      middleTint.multiply(new Color(...profile.mid))
      if(woodForm.summerOak)middleTint.multiplyScalar(.99)
      const span=patchSize/patchScale(woodForm)
      const available=Math.floor(((level?6000:60000)-index.length/3)/2)
      const single=woodForm.mantle&&!woodForm.arms&&!level
      const limit=level||single?available:Math.floor(available/2)
      const count=Math.min(limit,level?Math.floor(tips.length*(woodForm.layers??4)):frame.instances.length)
      sprays=count
      const total=frame.instances.length,kept=frame.basal
      const growth=crownScale(tree.height)
      // Keep at least one fan on each outer tip before distributing
      // the remaining sheets across the shoot cohorts.
      const heads=fans&&!oak&&count>tips.length?tips.length:0
      if((growth>1||level)&&count<total&&count>kept)ids=sampleCohorts(total,count,tips.length,kept,frame.seed,level&&oak?frame.instances:null)
      if(!level&&ids)nearScale=Math.min(growth,Math.sqrt((total-kept)/(count-kept)))
      const patchGrowth=growth**(2/3)
      if(hanging)middleTint.multiplyScalar(.90+.09*(growth-1))
      const whipGrowth=.94*growth**.72
      const width=profile.split?1.26:woodForm.arms?1.39:1.46
      const height=profile.split?1:woodForm.candles?1.32:1.46
      // A plane shoot uses two near cards. Oak has one, partly covered
      // by the denser interior patches. A compound chestnut shoot has
      // overlapping leaflets. Match their area before enlarging any cell.
      const perBud=woodForm.candles?1.25:woodForm.arms?2:woodForm.mantle?.82:0
      const packed=perBud*total/(nearScale*nearScale*Math.max(1,count))
      // Packed sprays would widen tufts on narrow crowns where more of
      // the original shoots overlap. Compensate in the middle level.
      const fit=frame.span===undefined?1:Math.min(1.035,.697+.287*frame.span+.11*(growth-1))
      let terminal=0
      for(let i=0;i<count;i++){
        const tip=terminal<heads&&i===Math.ceil(terminal*count/heads)
        const bud=tip?terminal++:ids?.[i]??i,source=bud%total
        const [id,x,y,z,yaw,pitch,R,G,B]=frame.instances[source]
        const atFoot=bud>=tips.length&&bud<tips.length+kept
        sky=light[source]
        if(level){
          c.setRGB(R,G,B).multiplyScalar(1.06).multiply(middleTint)
          const group=(i+Math.floor(i/tips.length))%2
          if(atFoot){
            // The shoots emerging from a burr stay at their real size.
            cardScale=1
            mat.makeRotationFromEuler(rotation.set(pitch,yaw,0,'YXZ')).setPosition(x,y,z)
            sheet(x,y,z,180/130,180/123,id%4*192+6,518+Math.floor(id/4)*192,180,180,false,0,14/180)
          }else if(fans){
            if(tip)p.lerpVectors(tips[bud].p,nodes[tips[bud].parent].p,.47)
            else p.set(x,y,z)
            const centre=attach(p)
            rotation.set(pitch+variation.range(-.13,.13),yaw,variation.range(-.17,.17),'YXZ')
            mat.makeRotationFromEuler(rotation).multiply(turn.makeRotationY(variation.range(-.53,.53))).setPosition(centre)
            c.multiply(gain).multiplyScalar(oak?.985:.93)
            cardScale=nearScale*frame.clusterScale*variation.range(.91,1.08)*(oak?fit:1)
            if(i%5===0){
              sheet(centre.x,centre.y,centre.z,2.1,2.1,patchX-patchSize*.5,patchY(group)-patchSize*.5,patchSize,patchSize,false)
            }else{
              sheet(centre.x,centre.y,centre.z,2.86,oak?2.86:2.04,16+384*group,528,352,352,false,0,.5,fansAt?.[group])
            }
          }else if(hanging){
            const up=pitch<Math.PI*.5
            const upright=frame.rising?!!frame.rising[source]:up
            const slope=upright===up?pitch:Math.PI-pitch
            const lean=upright?slope+.37:2.64+.57*(slope-2.33)+variation.range(-.21,.26)
            rotation.set(lean,yaw+variation.range(-.58,.58),variation.range(-.18,.18),'YXZ')
            mat.makeRotationFromEuler(rotation).setPosition(x,y,z)
            cardScale=whipGrowth
            sheet(x,y,z,span*variation.range(.72,.97),span*variation.range(1.02,1.28),
              patchX-patchSize*.5,patchY(upright?1:group)-patchSize*.5,patchSize,patchSize,false,
              variation.range(-.57,.57),20/patchSize)
          }else{
            const core=!woodForm.candles&&!woodForm.summerOak&&variation()<.07
            const roll=variation.range(-.67,.67)
            rotation.set(pitch+variation.range(-.13,.13),yaw,0,'YXZ')
            mat.makeRotationFromEuler(rotation).multiply(turn.makeRotationY(roll)).setPosition(x,y,z)
            if(core){
              cardScale=patchGrowth*fit
              const d=span*(profile.split?.98:.64)
              sheet(x,y,z,d*variation.range(.91,1.07),d*variation.range(.9,1.08),
                patchX-patchSize*.5,patchY(group)-patchSize*.5,patchSize,patchSize,false,variation.range(-.32,.32),.42)
            }else{
              // The eight near sprays occupy adjacent 192 px cells. Pack
              // one, two or four onto a card, keeping their metric scale
              // and 16 px of clearance to the bark at the first coarse mip.
              const fraction=(i*.61803398875+.5)%1
              const pair=!perBud||fraction<packed-1
              const stack=perBud?fraction<(packed-2)*.5:i%3!==0
              const row=stack?0:id>>2,slot=pair?Math.min(id%4,2):id%4
              const scale=variation.range(.86,1.07)*fit
              c.setRGB(R,G,B).multiplyScalar(profile.split?.70:1.04).multiply(gain).multiply(middleTint)
              cardScale=nearScale*frame.clusterScale
              sheet(x,y,z,width*scale*(pair?2:1),height*scale*(stack?2:1),16+192*slot,528+192*row,
                pair?352:160,stack?352:160,false,variation.range(-.36,.36),stack?.38:.07)
            }
          }
          continue
        }
        cardScale=atFoot?1:nearScale
        c.setRGB(R,G,B).multiplyScalar(1.04).multiply(gain)
        mat.makeRotationFromEuler(rotation.set(pitch,yaw,0,'YXZ')).setPosition(x,y,z)
        if(woodForm.arms){
          for(let side=0;side<2;side++){
            const variant=id-id%2+side
            mat.makeRotationFromEuler(new Euler(pitch,yaw,variation.range(-.44,.44),'YXZ'))
            mat.multiply(turn.makeRotationY(side*Math.PI/2)).setPosition(x,y,z)
            sheet(x,y,z,1.39,1.46,variant%4*192+6,518+Math.floor(variant/4)*192,180,180,false,variation.range(-.24,.24))
          }
        }else if(single){
          // A twist across two triangles can turn the shared diagonal
          // into a dark line at grazing angles. Roll the entire shoot.
          if(bounds)mat.multiply(turn.makeRotationY(variation.range(-.43,.43)))
          const twist=bounds?0:variation.range(-.28,.28)
          sheet(x,y,z,1.46,1.5,id%4*192+6,518+Math.floor(id/4)*192,180,180,false,
            twist,bounds?14/180:undefined,bounds?.[id])
        }else if(woodForm.strand){
          const span=180/sprayScale(woodForm,id)
          sheet(x,y,z,span,span,id%4*192+6,518+Math.floor(id/4)*192,180,180,true,.025)
        }else if(profile.split||woodForm.candles||woodForm.tiers){
          // Divide a broad spray between two smaller bud planes. Keep
          // their common insertion point and vary the secondary azimuth.
          if(woodForm.candles){
            // Preserve the main axis supporting the vertical panicle.
            sheet(x,y,z,180/130,180/123,id%4*192+6,518+Math.floor(id/4)*192,180,180,false)
          }
          for(let side=woodForm.candles?1:0;side<2;side++){
            const variant=(id+side*3)%8
            const scale=variation.range(.7,1.23)
            const tilt=woodForm.tiers?pitch+variation.range(-.14,.14):
              woodForm.candles?variation.range(.12,1.24):pitch+variation.range(-.88,.88)
            const roll=variation.range(-1.25,1.25)*(woodForm.tiers?.32:1)
            mat.makeRotationFromEuler(new Euler(tilt,yaw+side*1.72,roll,'YXZ')).setPosition(x,y,z)
            const width=woodForm.tiers?1.5:woodForm.candles?1.65:1.26
            sheet(x,y,z,width*scale,scale,variant%4*192+6,518+Math.floor(variant/4)*192,180,180,false,variation.range(-.58,.58))
          }
        }else sheet(x,y,z,1.34,1.39,id%4*192+6,518+Math.floor(id/4)*192,180,180,true)
      }
    }
    const rind=new Float32Array(4*loose.length)
    const style={furrows:woodForm.relief>.02?2:1,plates:3,scales:4,diamonds:5,smooth:6}
    const timber=new Color(woodForm.bark)
    for(let i=0;i<barkCount;i++){
      rind[4*i]=style[woodForm.skin]??1
      if(woodForm.summerOak&&woodForm.skin==='furrows'&&coords[i][3]!==undefined){
        const radius=coords[i][3],ripe=oakRind(radius)
        rind[4*i]=1+ripe
        if(ripe<1){
          const shade=(col[3*i]+col[3*i+1]+col[3*i+2])/Math.max(.001,timber.r+timber.g+timber.b)
          oakShootColour(radius,c).multiplyScalar(shade)
          col[3*i]+=(1-ripe)*(c.r-col[3*i])
          col[3*i+1]+=(1-ripe)*(c.g-col[3*i+1])
          col[3*i+2]+=(1-ripe)*(c.b-col[3*i+2])
        }
      }
      rind[4*i+1]=barkSpan(woodForm.skin)
      if(woodForm.summerOak)rind[4*i+2]=-1008/(2*Math.PI*woodForm.girth*tree.height)
    }
    // A dense summer spray receives less ambient fill than open buds.
    if(level<2&&woodForm.dense)for(let i=leafStart;i<loose.length;i++)rind[4*i]=-1
    // Signed visibility shares the last bark component so that the
    // renderer needs only eight vertex buffers, including on WebGPU.
    for(let i=0;i<loose.length;i++)rind[4*i+3]=!tree.leafCount&&i>=barkCount?-1:horizon[i]
    const detail=new Float32Array(loose.length*4)
    // The bark chart and displacement are unused on shoots. Store four
    // horizon directions there and zenith and thickness in the spare pair.
    if(sun&&sprays){
      const step=(loose.length-leafStart)/sprays
      for(let j=0;j<sprays;j++){
        const {rays,sky,thickness}=sun[ids?.[j]??j%sun.length]
        const shade=.74+.26*Math.min(1,2.52*sky)
        for(let i=leafStart+j*step;i<leafStart+(j+1)*step;i++){
          for(let k=0;k<3;k++)col[3*i+k]*=shade
          for(let k=0;k<4;k++)detail[4*i+k]=rays[k]
          rind[4*i+1]=rays[4]
          rind[4*i+2]=thickness
          rind[4*i+3]=Math.min(1,1.53*sky)
        }
      }
    }
    // Fine fibres cross the wide plates on the fluted stem. Sample
    // them more densely without moving any of the main fissures.
    const across=!woodForm.summerOak&&woodForm.skin==='furrows'?1.65:1
    for(let j=0;j<barkCount;j++){
      detail[4*j]=coords[j][2]
      const shoulder=shoulders?.[j]
      detail[4*j+1]=shoulder?.[0]??coords[j][0]*across
      detail[4*j+2]=shoulder?.[1]??coords[j][1]
      // The integer selects the tile. The fraction blends the overlapping
      // charts without interpolating across a fold of either texture.
      detail[4*j+3]=ox/tile+oy/tile*(stride/tile)+(shoulder?.[2]??0)*.25
    }
    const g=build(pos,nor,uv,col)
    if(!level&&sprays>0){
      g.userData.sprays={start:sprayStart,count:sprays,step:(index.length-sprayStart)/sprays,ids}
    }
    g.setAttribute('detail',new Float32BufferAttribute(detail,4))
    g.setAttribute('rind',new Float32BufferAttribute(rind,4))
    g.setIndex(index);g.setAttribute('loose',new Float32BufferAttribute(loose,1))
    return g
  })
}

// Resolve sub-texel blades and petioles once, before the mip pyramid.
// Applying a cutout curve after minification makes the crown gain area
// at each step. Leave the macro charts and the solid wood swatch alone.
function integrateSprays(pixels,area,stride,ox,oy){
  const offset=(ox+oy*stride)*4
  area.fill(0)
  for(let y=513;y<976;y++)for(let x=y<896?1:768;x<1023;x++){
    area[y*tile+x]=pixels[offset+4*(y*stride+x)+3]/255
  }
  for(let y=513;y<976;y++)for(let x=y<896?1:768;x<1023;x++){
    const k=y*tile+x,p=offset+4*(y*stride+x)
    let sum=0,best=area[k],source=p
    for(const dy of [-1,1])for(const dx of [-1,1]){
      const x1=k+dx,y1=k+dy*tile,xy=y1+dx
      const value=(9*area[k]+3*(area[x1]+area[y1])+area[xy])/16
      sum+=Math.min(1,Math.max(0,(value-.0125)/.32))
      if(area[x1]>best){best=area[x1];source=p+4*dx}
      if(area[y1]>best){best=area[y1];source=p+4*dy*stride}
      if(area[xy]>best){best=area[xy];source=p+4*(dy*stride+dx)}
    }
    if(!area[k]&&sum>0){
      pixels[p]=pixels[source];pixels[p+1]=pixels[source+1];pixels[p+2]=pixels[source+2]
    }
    pixels[p+3]=Math.round(255*.735*sum/4)
  }
}

// Average opacity gives the probability of coverage under stochastic
// alpha testing. Average pigment only over the occupied subpixels.
export function coverageMips(data,width,bleed=true){
  const chain=[]
  while(true){
    if(bleed)bleedEdges(data,width)
    chain.push({data,width,height:width})
    if(width===1)return chain
    const size=Math.floor(width/2),next=new Uint8Array(size*size*4)
    for(let y=0;y<size;y++)for(let x=0;x<size;x++){
      const i=(y*size+x)*4,j=(y*width+x)*8
      let r=0,g=0,b=0,a=0
      for(let k=0;k<4;k++){
        const s=j+4*((k&1)+(k>>1)*width),v=data[s+3]
        a+=v;r+=data[s]*v;g+=data[s+1]*v;b+=data[s+2]*v
      }
      if(a){
        next[i]=Math.round(r/a);next[i+1]=Math.round(g/a);next[i+2]=Math.round(b/a)
        next[i+3]=Math.round(a*.25)
      }
    }
    data=next;width=size
  }
}

// Bilinear taps outside a silhouette must carry the same pigment as
// the leaf. Do this at every scale without changing a single alpha.
function bleedEdges(data,width){
  for(let y=0;y<width;y++)for(let x=0;x<width;x++){
    const k=4*(y*width+x)
    if(data[k+3])continue
    let source=k
    for(let v=Math.max(0,y-1);v<=Math.min(width-1,y+1);v++){
      for(let u=Math.max(0,x-1);u<=Math.min(width-1,x+1);u++){
        const j=(v*width+u)*4
        if(data[j+3]>data[source+3])source=j
      }
    }
    if(source===k)continue
    data[k]=data[source];data[k+1]=data[source+1];data[k+2]=data[source+2]
  }
}
