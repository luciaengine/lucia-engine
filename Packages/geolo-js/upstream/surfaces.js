import {stream} from './geology.js'

// Metres per repeat. These are surface finishes, independent of the mesh's
// fracture model. No renderer, image files or persistent cache are required.
export const surfaceTypes=Object.freeze({
  gneiss:{label:'Banded gneiss',tile:1.62,rock:'granite'},
  slate:{label:'Blue slate',tile:1.24,rock:'limestone'},
  marble:{label:'Veined marble',tile:1.74,rock:'limestone'},
  feldspar:{label:'Rose granite',tile:.68,rock:'granite'},
  dune:{label:'Dune sandstone',tile:1.95,rock:'sandstone'},
  travertine:{label:'Travertine',tile:1.16,rock:'limestone'},
  lava:{label:'Vesicular basalt',tile:.84,rock:'granite'},
  conglomerate:{label:'Conglomerate',tile:1.38,rock:'sandstone'},
  laterite:{label:'Laterite',tile:1.02,rock:'sandstone'},
  varnish:{label:'Desert varnish',tile:1.82,rock:'sandstone'}
})
for(const type of Object.values(surfaceTypes))Object.freeze(type)

const sat=x=>Math.min(1,Math.max(0,x))
const smooth=t=>t*t*(3-2*t)
const step=(a,b,x)=>smooth(sat((x-a)/(b-a)))
const lerp=(a,b,t)=>a+(b-a)*t
const byte=x=>Math.round(sat(x)*255)

// Coordinates are in repeats. Independent integer periods let bedding run
// for a metre while individual layers stay just a few millimetres thick.
function lattice(random) {
  const values=Float32Array.from({length:256*256},()=>2*random()-1)
  return (u,v,n,m=n)=>{
    const x=u*n,y=v*m,i=Math.floor(x),j=Math.floor(y)
    const a=smooth(x-i),b=smooth(y-j)
    const l=i&(n-1),r=(i+1)&(n-1),t=(j&(m-1))*256,s=((j+1)&(m-1))*256
    return lerp(lerp(values[t+l],values[t+r],a),lerp(values[s+l],values[s+r],a),b)
  }
}

// Stamp ellipses into a torus, coarse to fine. A raised pebble and a gas
// bubble use the same domain but have opposite height and different rims.
function inclusions(type,size,random,noise) {
  const mass=new Float32Array(size*size),mineral=new Float32Array(size*size)
  const clasts=type==='conglomerate',pores=type==='lava'
  const scales=clasts?[[184,.056],[713,.028],[2650,.012]]:pores?[[97,.029],[535,.012],[2450,.005]]:[[200,.022],[950,.009]]
  for(const [count,max] of scales)for(let k=0;k<count;k++) {
    const x=random(),y=random(),id=random(),a=random()*Math.PI
    const radius=max*(.38+.62*random()),aspect=.44+.53*random()
    const c=Math.cos(a),s=Math.sin(a),limit=Math.ceil(radius*size*1.25)
    if(clasts){
      // Reject a new centre or rim inside an older clast, including at the seam.
      let occupied=false
      for(let j=0;j<=10;j++){
        const theta=j*Math.PI/5,dx=j?Math.cos(theta)*radius:0,dy=j?Math.sin(theta)*radius*aspect:0
        const ix=Math.round((x+dx*c-dy*s+1)*size)%size,iy=Math.round((y+dx*s+dy*c+1)*size)%size
        if(mass[iy*size+ix]>.17){occupied=true;break}
      }
      if(occupied)continue
    }
    const density=noise(x+.41,y+.37,4,8)
    if(!clasts&&density<-.25&&id<.77)continue
    for(let j=Math.floor(y*size)-limit;j<=y*size+limit;j++)for(let i=Math.floor(x*size)-limit;i<=x*size+limit;i++) {
      const dx=(i/size-x)/radius,dy=(j/size-y)/radius
      const u=dx*c+dy*s,v=(dy*c-dx*s)/aspect
      const d=u*u+v*v
      if(d>1.56)continue
      const ix=(i+size)%size,iy=(j+size)%size,index=iy*size+ix
      const edge=1+.22*noise(ix/size,iy/size,64)+.09*noise(ix/size,iy/size,128)
      const w=step(edge+.12,edge-.48,d)
      if(w>mass[index]){
        mass[index]=w
        mineral[index]=id
      }
    }
  }
  return {mass,mineral}
}

export function surfaceData(type,{size=512,seed=421}={}) {
  if(!Object.hasOwn(surfaceTypes,type))throw RangeError('Unknown stone surface '+type)
  if(!Number.isInteger(size)||size<32||size>2048)throw RangeError('Surface size must be an integer from 32 to 2048')
  if(!Number.isSafeInteger(seed))throw RangeError('Expected an integer seed')
  const {tile}=surfaceTypes[type],length=size*size
  const albedo=new Uint8Array(length*4),normalRoughness=new Uint8Array(length*4)
  const height=new Float32Array(length)
  const noise=lattice(stream(seed,type,'matrix')),rand=stream(seed,type,'grains')
  const grains=['conglomerate','lava','laterite'].includes(type)?
    inclusions(type,size,stream(seed,type,'inclusions'),noise):null
  const phase=rand(),offset=rand()
  let min=Infinity,max=-Infinity
  for(let j=0;j<size;j++)for(let i=0;i<size;i++){
    const u=i/size,v=j/size,k=j*size+i
    const broad=noise(u+phase,v,4),drift=noise(u,v+offset,8)
    const mid=noise(u+.021*drift,v+.021*broad,16)
    const chip=noise(u+.015*mid+phase,v+.02*drift,64)
    const fine=noise(u+.009*chip,v+.006*mid,128),sand=rand()-.5
    const matrix=.39*broad+.29*drift+.21*mid+.11*chip
    const grit=.45*fine+.27*chip+.63*sand
    const g=grains?.mass[k]??0,id=grains?.mineral[k]??0
    let r,b,green,h,rough
    if(type==='gneiss'){
      // Folded felsic ribbons interrupted by dark mica-rich lenses.
      const dip=v+.069*noise(u+phase,v,2,4)+.018*drift+.008*mid+.0028*chip
      const seam=noise(u,dip,4,32)+.41*noise(u,dip,16,128)
      const light=step(-.4,.51,seam+.63*matrix)
      const mica=step(.24,.76,noise(u+.63,dip,32,128)+.4*grit)*(1-.68*light)
      const quartz=step(.58,.93,fine+.36*chip)
      const t=(.115+.233*light+.088*quartz)*(1-.65*mica)
      r=t*(1+.19*light+.13*mid);green=t*1.01;b=t*(1.09-.17*light)
      h=2.2*matrix+.73*light-.48*mica+.48*grit;rough=.83-.16*quartz-.11*mica
    }else if(type==='slate'){
      const dip=v+.013*broad+.004*mid+.0016*chip
      const plane=noise(u+offset,dip,4,32)+.36*noise(u,dip,16,64)
      const sheet=step(.0,.13,plane),lip=step(.12,0,Math.abs(plane+.034))
      const oxide=step(.49,.92,mid*.63+.36*chip+.31*broad+.29*fine)*(.24+.54*lip)
      const t=.088+.03*sheet-.033*lip+.022*noise(u,dip,32,256)
      r=t*(.84+.89*oxide);green=t*(1+.23*oxide);b=t*(1.23-.45*oxide)
      h=1.35*matrix+1.6*sheet-.82*lip+.33*grit;rough=.71+.11*lip+.14*oxide
    }else if(type==='marble'){
      // Folded seams split into thin branches around angular calcite grains.
      const axis=v+u+.14*broad+.045*drift+.019*mid+.005*chip
      const vein=noise(u,axis,4,8)+.22*mid+.095*chip+.038*grit
      const branch=noise(u+.03*broad,axis+.08*drift,8,16)+.14*chip
      const trace=step(.065,.004,Math.abs(vein))*(.4+.6*step(-.5,.4,drift))
      const haze=step(.41,.013,Math.abs(vein))
      const hair=step(.046,.005,Math.abs(branch))*(.23+.6*haze)
      const t=.633+.079*matrix-.165*haze-.255*trace-.19*hair
      r=t*(1+.045*mid);green=t*1.005;b=t*(.978+.09*haze)
      h=.94*matrix+.27*grit-.38*trace-.23*hair;rough=.625+.12*haze+.06*fine
    }else if(type==='feldspar'){
      const crystals=noise(u+.006*mid,v+.007*chip,64)+.46*noise(v-u,u+v,32)+.28*fine
      const pink=step(.03,.46,crystals),mica=step(.19,.62,fine+.48*chip+.27*mid)*(1-.81*pink)
      const quartz=step(.05,.46,chip-.48*fine)*(1-pink)
      const t=(.26+.18*quartz)*(1-.82*mica)
      r=t*(1+.48*pink);green=t*(1-.08*pink);b=t*(1.025-.27*pink)
      h=1.38*matrix+.46*grit+.29*pink-.72*mica;rough=.77-.12*quartz-.09*mica+.07*mid
    }else if(type==='dune'){
      // Oblique sets of laminae terminate on a gently scoured bed boundary.
      const bed=v+.038*broad+.012*drift+.004*mid
      const set=step(-.07,.03,noise(u,bed,2,4))
      const trough=Math.sin((u+phase)*Math.PI*2)
      const a=noise(u,bed+trough*.046,4,128),bedding=noise(u,bed-trough*.027,4,64)
      const line=lerp(a,bedding,set)
      const iron=step(.21,.71,line*.47+drift*.41+mid*.28+.15*grit)
      const t=.455+.041*line+.051*matrix+.04*set
      r=t*1.12;green=t*(.82-.23*iron);b=t*(.56-.25*iron)
      h=2.2*matrix+.52*line-.41*iron+.51*grit;rough=.88+.08*iron
    }else if(type==='travertine'){
      const dip=v+.024*broad+.007*mid+.002*chip
      const band=noise(u,dip,4,32)+.35*noise(u,dip,8,128)
      const pit=step(.49,.89,noise(u,dip,64,128)+.42*band+.36*fine)
      const t=(.415+.077*band+.057*matrix)*(1-.72*pit)
      r=t*1.16;green=t*(1-.062*band);b=t*(.77-.1*band)
      h=1.9*matrix+.56*band-3.8*pit+.27*grit;rough=.79+.16*pit-.066*band
    }else if(type==='lava'){
      const rim=4*g*(1-g),rust=step(.32,.68,matrix+.36*chip)
      const t=(.062+.019*mid+.013*chip)*(1-.78*g+.28*rim)
      r=t*(1+.71*rust);green=t*(1.06+.16*rust);b=t*(1.11-.32*rust)
      h=3.1*matrix+.92*grit-4.1*g+.75*rim;rough=.82+.135*g-.054*rim
    }else if(type==='conglomerate'){
      const stone=(.085+.315*id)*(1+.25*chip+.13*fine),red=step(.25,.42,id)*(1-step(.57,.74,id))
      const edge=g*(1-g)*4
      r=lerp(.265,stone*(1+.43*red),g);green=lerp(.201,stone*(1-.16*red),g);b=lerp(.148,stone*(1.04-.49*red),g)
      h=3*matrix+g*(2.7+1.7*id)-.95*edge+grit*(1-.65*g);rough=.93-.18*g
    }else if(type==='laterite'){
      const iron=step(-.16,.52,matrix+.42*chip+.21*fine),pit=step(.42,.91,mid+.42*fine+.34*chip)
      const t=(1-.42*iron)*(1-.5*pit)*(1-g*(.13+.48*id))
      r=.37*t;green=(.147-.066*iron)*t;b=(.066-.027*iron)*t
      h=3.4*matrix+1.48*g-3.4*pit+.97*grit;rough=.92-.12*g+.05*pit
    }else{
      const stain=noise(u+drift*.039+.012*mid,v+offset,16,4)
      const contour=noise(u+v+.023*mid,v-u+.009*chip,16)
      const film=step(-.16,.27,.87*matrix+.38*stain+.23*contour+.17*chip+.14*fine+.09*sand)
      const bed=noise(u,v+.012*drift+.003*chip,8,128)
      const t=1+.14*bed+.17*mid
      r=lerp(.39,.069,film)*t;green=lerp(.177,.048,film)*t;b=lerp(.084,.046,film)*t
      h=3.5*matrix+.55*bed+.74*grit+.29*film;rough=.93-.27*film
    }
    const value=1+.31*matrix+.28*grit
    albedo[4*k]=byte(r*value);albedo[4*k+1]=byte(green*value);albedo[4*k+2]=byte(b*value);albedo[4*k+3]=255
    normalRoughness[4*k+2]=byte(rough+.057*grit)
    height[k]=h
    min=Math.min(min,h);max=Math.max(max,h)
  }
  // h is in mm. Differentiate through the wrap, in metres per texel.
  const scale=size/(2000*tile)
  for(let j=0;j<size;j++)for(let i=0;i<size;i++){
    const k=j*size+i,x=(height[j*size+(i+size-1)%size]-height[j*size+(i+1)%size])*scale
    const y=(height[(k+length-size)%length]-height[(k+size)%length])*scale
    const inv=1/Math.sqrt(x*x+y*y+1)
    normalRoughness[4*k]=byte(.5+.5*x*inv);normalRoughness[4*k+1]=byte(.5+.5*y*inv)
    normalRoughness[4*k+3]=byte((height[k]-min)/(max-min))
  }
  return {type,size,tile,albedo,normalRoughness,heightRange:[min*.001,max*.001]}
}
