import { DataTexture, LinearFilter, LinearMipmapLinearFilter, RepeatWrapping } from 'three'
import { smooth, TAU } from './frame.js'

const {abs,cos,floor,max,min,sin,sqrt}=Math
function tile(name,pixels,w,h){
  const map=new DataTexture(pixels,w,h)
  map.name=name
  map.magFilter=LinearFilter
  map.minFilter=LinearMipmapLinearFilter
  map.generateMipmaps=true
  map.needsUpdate=true
  return map
}

// Unrolled from the back over both flanks. A staggered scallop carries a
// small normal change, so the band of reflected light follows the roll.
// The origin is a neutral texel for the fins, barbels and facial details.
function fishScales(mat,key,{spots},distant){
  const large=key==='atlantic-herring'||key==='european-sea-bass'
  const eel=key==='european-eel'
  const w=distant?256:eel?2048:spots?1536:768,h=distant?128:spots?640:320
  const length=large?71:109,rows=large?17:24
  const pigment=new Uint8ClampedArray(w*h*4),relief=distant?null:new Uint8ClampedArray(w*h*4)
  const density=large?.72:spots?.36:.35,base=80
  const drift=Float32Array.from({length:w},(_,i)=>.097*sin(34*i/w)+.081*sin(61*i/w)+.14*sin(16*i/w))
  if(distant){
    // Keep the trout's identifying spots, without resolving scales.
    pigment.fill(base)
    for(let i=3;i<pigment.length;i+=4)pigment[i]=255
  }else for(let j=0;j<h;j++){
    const v=(j+.5)/h,y=min(v,1-v)*2
    const t=y*rows,row=floor(t),dy=t-row-.5,side=v<.5?1:-1
    const strength=density*smooth(.018,.19,y)*(1-smooth(.83,1,y))
    const offset=.5*(row&1)+dy*dy*.89+.16*sin(row*49.24)
    for(let i=0;i<w;i++){
      const u=(i+.5)/w,x=u*length+offset+drift[i],col=floor(x)
      const dx=x-col,k=(j*w+i)*4
      const amount=strength*smooth(.19,.254,u)*(1-smooth(.812,.906,u))
      const edge=1-smooth(.004,.164,min(dx,1-dx))
      const hash=Math.imul(col+Math.imul(side*row,113),1337133719)
      const tooth=((hash^(hash>>>13))&255)/255-.5
      if(eel){
        // The small embedded scales show only through the skin. A line
        // of darker pores extends from the shoulder nearly to the tip.
        const q=112*u+.031*sin(47*u),du=q-floor(q)-.5
        const dv=j+.5-h*(v<.5?.25:.75)+side*(1.71+1.24*sin(9*u))
        const d=du*du*154+dv*dv
        const lateral=smooth(.121,.168,u)*(1-smooth(.896,.966,u))
        const canal=lateral*(1-smooth(0,5,abs(dv)))
        const pore=lateral*(1-smooth(.27,2.38,d))
        const id=Math.imul(i+731*j,117672121)
        const noise=(Math.imul(id^(id>>>14),198491317)>>>17)/32768-.5
        const strength=smooth(.003,.051,u)*(1-smooth(.95,1,u))
        const skin=strength*(.078*noise+.029*tooth+.081*sin(i*.112+sin(.179*j))*cos(.147*j+.041*i))
        const light=base*(1+skin+.084*canal+.33*lateral*(1-smooth(1.37,7.36,d))-.94*pore)
        pigment[k]=light; pigment[k+1]=light; pigment[k+2]=light*(1+skin)
        pigment[k+3]=255
        relief[k]=128+strength*(noise*4+195*pore*du)
        relief[k+1]=128+strength*(tooth*3+17*pore*dv)
        relief[k+2]=relief[k+3]=255
        continue
      }
      const light=base*(1+amount*(.18*tooth-.28*edge+.11*(dx-.5)-.12*dy))
      pigment[k]=light
      pigment[k+1]=light+amount*tooth*3
      pigment[k+2]=light-amount*tooth*4
      pigment[k+3]=255
      relief[k]=128+amount*(edge*18-4*dx+5*tooth)
      relief[k+1]=128+side*amount*(14*edge-5)*dy
      relief[k+2]=relief[k+3]=255
    }
  }
  // Soften the pale halo separately from the dark disc. Keep the subscale
  // grain visible through the pigment instead of laying a disc on the skin.
  if(spots)for(const [x,y,rx,ry,red] of spots){
    const x0=max(0,floor(w*(x-2*rx))),x1=min(w,w*(x+2*rx))
    const y0=max(0,floor(h*(y-2*ry))),y1=min(h,h*(y+2*ry))
    for(let j=y0;j<y1;j++)for(let i=x0;i<x1;i++){
      const u=((i+.5)/w-x)/rx,v=((j+.5)/h-y)/ry,k=(j*w+i)*4
      const d=sqrt(u*u+v*v)+.043*sin(6.4*u+9*v+x*TAU)+.048*cos(4.3*v-3*u)
      const ring=(red?1:.64)*(1-smooth(1.12,1.94,d))
      const spot=1-smooth(.78,1.08,d),a=spot*(.76+.24*smooth(.2,.8,d))
      pigment[k]*=(1-spot)*(1+ring*.45)+a*(red?1.09:.085)
      pigment[k+1]*=(1-spot)*(1+ring*.67)+a*(red?.086:.078)
      pigment[k+2]*=(1-spot)*(1+ring*1.14)+a*(red?.051:.105)
    }
  }
  // Linear multipliers reserve headroom for pale edges around the spots.
  mat.color.setScalar(255/base)
  mat.map=tile('Scale pigment',new Uint8Array(pigment.buffer),w,h)
  if(relief)mat.normalMap=tile('Scale margins',new Uint8Array(relief.buffer),w,h)
}

// The seal's broken rings run over the back. The open seam runs down
// the pale belly. Both resolutions draw the same spots in the same order.
function sealCoat(mat,far){
  const w=far?256:1536,h=far?160:960,pixels=new Uint8ClampedArray(w*h*4)
  let seed=812284
  const random=()=>((seed=(Math.imul(seed,1664525)+1013904223)>>>0)/4294967296)
  for(let i=0;i<pixels.length;i+=4){
    pixels[i]=pixels[i+1]=pixels[i+2]=128;pixels[i+3]=255
  }
  for(let l=0;l<1210;l++){
    const u=.022+.947*random(),v=.095+.81*random(),phase=random()*TAU
    const large=l<347,r=(large?8.3+14*random():1.7+6*random())
    const section=(.39+.61*smooth(.022,.38,u))*(1-.45*smooth(.59,.83,u))
    const rx=w*r/1420,ry=h*r*(.77+.39*random())/(1190*section)
    const strength=(1-smooth(.86,.951,u))*smooth(.088,.248,min(v,1-v))*(.49+.51*random())
    const ring=large?smooth(.17,.79,random()):0
    for(let y=max(0,floor(h*v-1.8*ry));y<min(h,h*v+1.8*ry);y++){
      const b=(y+.5-h*v)/ry
      for(let x=max(0,floor(w*u-1.8*rx));x<min(w,w*u+1.8*rx);x++){
        const a=(x+.5-w*u)/rx,k=4*(y*w+x)
        const d=sqrt(a*a+b*b)+.13*sin(3.64*a+phase)*cos(3.77*b-phase)+.057*sin(8*a+7*b+phase)
        const core=1-smooth(.57,1.14,d),edge=smooth(.74,1.11,d)*(1-smooth(1.11,1.59,d))
        const dark=core*(large?.915:.71)*(1-ring*.76*(1-smooth(.17,.68,d)))
        const pale=ring*edge*(.57+.26*cos(phase+2.6*a))
        const gain=strength*(pale-dark)
        pixels[k]*=1+gain;pixels[k+1]*=1+.98*gain;pixels[k+2]*=1+.86*gain
      }
    }
  }
  // Fine, short streaks follow the wet coat from head to tail.
  if(!far)for(let y=1;y<h-1;y++){
    let streak=0
    for(let x=3;x<w-3;x++){
      streak=streak*.784+.13*(random()-.5)
      const k=4*(y*w+x)
      pixels[k]*=1+streak;pixels[k+1]*=1+streak;pixels[k+2]*=1+streak
    }
  }
  mat.color.setScalar(255/128)
  mat.map=tile('Seal markings',new Uint8Array(pixels.buffer),w,h)
}

// A seamless surface of tiny irregular cells. Calcified spines, shell
// ridges and the disc's larger skin folds are part of the underlying mesh.
function grain(mat,key){
  const width=256,size=width*width,mask=width-1
  const color=new Uint8Array(size*4),normal=new Uint8Array(size*4)
  const star=key==='common-starfish',crab=key==='shore-crab'
  const relief=star?.32:crab?.159:.049,strength=star?.21:crab?.27:.064
  const index=(x,y)=>(x&mask)+width*(y&mask)
  const field=new Float32Array(size)
  let seed=6847
  const random=()=>((seed=(Math.imul(seed,1664525)+1013904223)>>>0)/4294967296)
  for(let i=0;i<size;i++)field[i]=random()*2-1
  for(const period of [4,8,16,32]){
    for(let y=0;y<width;y+=period)for(let x=0;x<width;x+=period){
      const a=field[index(x,y)],b=field[index(x+period,y)]
      const c=field[index(x,y+period)],d=field[index(x+period,y+period)]
      for(let j=0;j<period;j++)for(let i=0;i<period;i++){
        const u=smooth(0,period,i),v=smooth(0,period,j)
        const n=(a+(b-a)*u)*(1-v)+(c+(d-c)*u)*v
        if(i||j)field[index(x+i,y+j)]+=.63*n
      }
    }
  }
  for(let y=0;y<width;y++)for(let x=0;x<width;x++){
    const i=index(x,y),k=i*4,t=field[i]
    const dx=field[index(x+1,y)]-field[index(x-1,y)],dy=field[index(x,y+1)]-field[index(x,y-1)]
    const fleck=smooth(.68,1.73,t),mark=strength*(.46*t+fleck)
    color[k]=min(255,128*(1+.86*mark))
    color[k+1]=min(255,128*(1+mark))
    color[k+2]=min(255,128*(1+1.24*mark))
    color[k+3]=255
    const n=127.5/sqrt(1+relief*relief*(dx*dx+dy*dy))
    normal[k]=128-n*dx*relief;normal[k+1]=128-n*dy*relief
    normal[k+2]=127.5+n;normal[k+3]=255
  }
  mat.color.setScalar(255/128)
  mat.map=tile('Mottled pigment',color,width,width)
  mat.normalMap=tile('Surface grain',normal,width,width)
  for(const map of [mat.map,mat.normalMap])map.wrapS=map.wrapT=RepeatWrapping
}

export function aquaticSkin(mat,geo,{key,kind,anchors,lod}){
  if(mat.transparent){
    // The hull is submitted before the gauze in the same RGBA mesh.
    // A jelly's internal structures also show through its far wall.
    mat.forceSinglePass=true
    mat.depthWrite=kind!=='cnidarian'
  }
  if(!geo.hasAttribute('uv')||mat.map)return
  if(key==='harbour-seal')sealCoat(mat,lod===1)
  else if(anchors.pectoral)fishScales(mat,key,anchors,lod===1)
  else grain(mat,key)
}
