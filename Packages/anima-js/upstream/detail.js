import {BufferAttribute,BufferGeometry,Vector3} from 'three'
import {animalSpecies} from './animals.js'
import {groom,plume} from './groom.js'
import {hoofCoat} from './hoof-breeds.js'

// Optional authoring pass at load time. The fibre mesh and its material
// are shared between instances. No additional draws or per-frame work.
const {sin,sqrt,max,min}=Math
function seedOf(text) {
  let h=31623
  for(const c of text) h=(Math.imul(h,97)+c.charCodeAt(0))>>>0
  return ()=>{h=(Math.imul(h,1664525)+1013904223)>>>0;return h/4294967296}
}

function fibers(part,model,amount) {
  const {geo}=part,a=geo.attributes
  if(!a.position||!a.normal||!a.color||a.color.itemSize!==3||part.mat.transparent) return part
  const p=a.position,n=a.normal,c=a.color,skinned=!!a.skinWeight
  // A skinned mammal may carry an authored base colour on TEXCOORD_0.
  // Leave unsupported UV layouts untouched.
  if(a.uv&&(!skinned||model.kind!=='mammal'||!part.mat.map||part.mat.map.channel!==0||a.uv.itemSize!==2))return part
  const bird=model.kind==='bird',down=bird&&model.anchors.young,bat=model.key==='common-pipistrelle'
  const hedgehog=model.key==='hedgehog',hooved=animalSpecies[model.key]?.motion==='hoof'
  const size=bird?animalSpecies[model.key].length:model.span
  const facial=part.part==='head'
  const coat=hooved?hoofCoat(model):null
  const furLength=coat==='hide'?.0039:coat==='short'?.0048:coat==='fleece'?.0144:.0086
  const stride=animalSpecies[model.key]?.motion==='stride'
  const swimmer=animalSpecies[model.key]?.pack==='riverbank'||model.key==='otter'||model.key==='harbour-seal'
  const rodent=animalSpecies[model.key]?.pack==='farmSmall'
  const persian=model.key.startsWith('persian-'),forest=model.key.startsWith('norwegian-')
  const longhair=persian||forest,siam=model.key.startsWith('siamese-')
  const cat=stride&&/(cat|kitten|lynx)$/.test(model.key)
  const portrait=cat&&!!a.uv
  const woodland=!a.uv&&animalSpecies[model.key]?.motion==='bound'
  const chestFur=(id,x,y)=>longhair&&id>=2&&id<=4&&x>model.anchors.head[0]-.048*size&&
    y<model.anchors.jaw[1]-.015*size&&y>model.foot*.314
  const bodyLength=persian?.033:forest?.0265:siam?.0051:model.key==='harbour-seal'?.0018:swimmer?.0043:rodent?(model.key==='guinea-pig'?.012:.0044):hooved?furLength:model.key==='bernese-mountain-dog'?.018:stride?.0092:.011
  const count=p.count,nt=part.triangles
  const A=new Vector3(),B=new Vector3(),C=new Vector3(),N=new Vector3(),D=new Vector3()
  const across=new Vector3(),tip=new Vector3(),tint=new Vector3()
  const random=seedOf(model.key+'/'+part.part)
  const area=new Float64Array(nt)
  const at=i=>geo.index?geo.index.getX(i):i
  const eyelid=i=>{const id=a.skinIndex.getX(i);return id===7||id===8}
  let total=0
  for(let i=0;i<nt;i++) {
    const u=at(i*3),v=at(i*3+1),w=at(i*3+2)
    A.fromBufferAttribute(p,u)
    B.fromBufferAttribute(p,v)
    C.fromBufferAttribute(p,w)
    const bone=a.skinIndex?.getX(u)
    const face=facial||skinned&&bone===4
    const front=(A.x+B.x+C.x)/3
    // The backs of feline paws have short fur down to the toes.
    // Leave the pads and the plane of ground contact clear.
    const paw=cat&&bone>=18&&bone<34&&(bone-18)%4>=2
    const velvet=paw&&A.y+B.y+C.y>3*(model.foot+.002*size)&&
      n.getY(u)+n.getY(v)+n.getY(w)>-1.08
    // Keep eyes, hard bills, whiskers, webbing, soles and spine tips clear.
    const muzzle=hooved&&bone===4&&a.skinIndex.getY(u)===13&&a.skinWeight.getY(u)>.117
    const bare=(rodent||swimmer&&model.key!=='otter')&&bone>=10&&bone<18
    const orbital=bird&&face&&front>-.009*size
    // The white atlas strip holds the individually modelled whiskers.
    // Strands on an eyelid boundary would sweep through the cornea.
    const smoothFace=portrait&&(a.uv.getY(u)>.984&&a.uv.getX(u)<.036||eyelid(u)||eyelid(v)||eyelid(w))
    const soft=!smoothFace&&!orbital&&!bare&&(!bat||bone===0)&&(!hooved||bone!==12&&bone!==13&&!muzzle&&bone<34)&&(!skinned||bone<5||bone>=10&&bone<18&&!hedgehog||
      bone>=18&&(bone-18)%4<2||velvet)&&(!bird||!face||front<size*0.069)&&
      (!face||!skinned||front<(woodland?model.anchors.nose[0]-.008*size:
        (model.anchors.head?.[0]??0)+size*(stride?.059:.048)))&&
      (!hedgehog||bone===4)&&c.getY(u)>0.0014&&c.getY(u)<0.978
    if(soft){
      const bib=chestFur(bone,front,(A.y+B.y+C.y)/3)
      total+=B.sub(A).cross(C.sub(A)).length()*(bib?portrait?5.1:3.62:velvet||face&&hooved?3.7:face&&stride?2.36:face&&woodland?2.21:1)
    }
    area[i]=total
  }
  if(!(total>0))return part
  const mass=count+3*amount
  function grow(source,ArrayType=Float32Array) {
    const dst=new BufferAttribute(new ArrayType(mass*source.itemSize),source.itemSize)
    if(!source.normalized&&!source.isInterleavedBufferAttribute)dst.array.set(source.array)
    else for(let i=0;i<count;i++) for(let j=0;j<source.itemSize;j++)
      dst.setComponent(i,j,source.getComponent(i,j))
    return dst
  }
  const position=grow(p),normal=grow(n),color=grow(c)
  const uv=a.uv?grow(a.uv):null
  const ids=skinned?grow(a.skinIndex,Uint16Array):null
  const blend=skinned?grow(a.skinWeight):null
  const index=new (mass>65535?Uint32Array:Uint16Array)(3*(nt+amount))
  if(geo.index)index.set(geo.index.array)
  else for(let i=0;i<nt*3;i++)index[i]=i
  let tr=0
  const channels=new Float32Array(model.anchors.skin??0)
  const used=new Uint16Array(12),top=new Uint16Array(4)
  // The GLB parser has already converted skin weights to linear floats.
  // Scratch storage is shared by every triangle in this one-time pass.
  function weight(first,u,v,w,l,m,h) {
    let count=0
    const joints=a.skinIndex.array,weights=a.skinWeight.array
    for(let i=0;i<3;i++) {
      const row=4*(i===0?u:i===1?v:w),share=i===0?l:i===1?m:h
      for(let j=row;j<row+4;j++) {
        const id=joints[j],x=weights[j]*share
        if(!x)continue
        if(!channels[id])used[count++]=id
        channels[id]+=x
      }
    }
    let size=0
    for(let i=0;i<count;i++) {
      const id=used[i]
      let k=size
      while(k&&channels[top[k-1]]<channels[id]) {
        if(k<4)top[k]=top[k-1]
        k--
      }
      if(k<4)top[k]=id
      if(size<4)size++
    }
    let sum=0
    for(let j=0;j<size;j++)sum+=channels[top[j]]
    for(let j=0;j<size;j++) {
      const value=channels[top[j]]/sum
      for(let k=first*4+j;k<(first+3)*4;k+=4) {
        ids.array[k]=top[j]
        blend.array[k]=value
      }
    }
    for(let i=0;i<count;i++)channels[used[i]]=0
  }
  for(let i=0;i<amount;i++) {
    const f=(i+random())/amount*total
    while(tr+1<area.length&&area[tr]<=f) tr++
    const u=at(tr*3),v=at(tr*3+1),w=at(tr*3+2)
    const t=sqrt(random()),s=random(),l=1-t,m=t*(1-s),h=t*s
    function interpolate(out,attr) {
      out.fromBufferAttribute(attr,u).multiplyScalar(l)
      out.addScaledVector(B.fromBufferAttribute(attr,v),m)
      out.addScaledVector(C.fromBufferAttribute(attr,w),h)
    }
    interpolate(A,p);interpolate(N,n);interpolate(tint,c)
    N.normalize()
    if(N.lengthSq()<0.5)N.set(0,1,0)
    const primary=a.skinIndex?.getX(u)
    const small=facial||skinned&&primary===4
    const tuft=skinned&&primary>=10&&primary<18&&!hooved
    const leg=cat&&primary>=18&&primary<34
    const distal=leg?min(1,max(0,(A.y/model.foot-.51)*2.21)):0
    const bib=chestFur(primary,A.x,A.y)
    const fringe=bib?(small?.46:.762):leg?1-(longhair?.801:.535)*distal:
      longhair?(small?.39:primary===3?.944:1):small?woodland?.289:stride?.351:.427:1
    const undercoat=portrait&&longhair
    const length=size*(down?.009:bird?.014:bat?.0045:tuft?undercoat?.029:longhair?.037:siam?.008:.017:bodyLength)*fringe*
      (undercoat?.19+.834*random()**1.4:.42+random()*.927)
    const breadth=length*(down?.093:bird?.178:undercoat?.025:bib?.032:longhair?.045:stride?.079:woodland?.064:.098)*(.71+.38*random())
    const bend=0.11*sin(A.x*56/size+A.y*40/size)+0.13*(random()-0.5)
    if(bird){
      const throat=part.part==='neck'
      D.set(throat?-.32:-1,throat?-1:-.39,bend).projectOnPlane(N)
    }else if(hooved){
      const throat=primary===3||primary===11
      const angle=small?-model.anchors.skullTilt:throat?.861:primary>=18?1.413:.304
      D.set(-Math.cos(angle),-sin(angle)+.181*N.y,bend).projectOnPlane(N)
    }else if(leg){
      const toes=distal*distal
      D.set(-.21+toes*1.14,-1+.58*toes,bend).projectOnPlane(N)
    }else if(undercoat&&tuft){
      D.set(-1,-.28+.137*N.y,bend+.23*N.z)
      D.addScaledVector(N,-D.dot(N)*.76)
    }else if(bib){
      const stream=undercoat?.214*sin(174*A.z/size+37*A.y/size)+.102*sin(370*A.z/size+56*A.y/size):0
      D.set(small?-.218:.156,-1,bend+stream+.607*A.z/max(.074*size,Math.abs(A.z)))
      D.addScaledVector(N,-D.dot(N)*.665)
    }else if(longhair&&!tuft){
      D.set(small?-.83:primary===3?-.32:-.56,-.938+.498*N.y,bend+.19*sin(A.x*114/size+A.y*40/size)+N.z*.26).projectOnPlane(N)
    }else D.set(-1,-0.23+0.158*N.y,bend).projectOnPlane(N)
    if(D.lengthSq()<1e-5) D.set(0,-1,bend).projectOnPlane(N)
    D.normalize()
    across.crossVectors(N,D).normalize()
    D.addScaledVector(across,bend)
    tip.copy(A).addScaledVector(D,length).addScaledVector(N,length*(bird?0.17:longhair?.161+.174*random():stride?.179+.17*random():0.29+0.18*random()))
    if(leg)tip.y=max(model.foot,tip.y)
    const gain=(bird?0.74:hooved?.722:longhair?.837:stride?.746:0.59)+(bird?0.72:hooved?.623:longhair?.282:stride?.531:0.93)*random()
    if(bird) tint.addScalar(0.0027*random())
    const first=count+3*i
    if(skinned)weight(first,u,v,w,l,m,h)
    if(uv){
      // A triangle never crosses a UV seam. Its strand takes the colour
      // at the root, even when the tip lies in a different UV island.
      const x=l*uv.getX(u)+m*uv.getX(v)+h*uv.getX(w)
      const y=l*uv.getY(u)+m*uv.getY(v)+h*uv.getY(w)
      for(let j=first;j<first+3;j++)uv.setXY(j,x,y)
    }
    for(let j=0;j<3;j++){
      const k=first+j
      const light=undercoat?.917+gain*(j===2?.163:j===1?-.083:.018):gain*(j===2?1.26:j===1?0.78:0.94)
      if(j===2) C.copy(tip)
      else C.copy(A).addScaledVector(across,j?breadth:-breadth).addScaledVector(N,-length*0.036)
      position.setXYZ(k,C.x,C.y,C.z)
      B.copy(N).addScaledVector(across,j===2?0:j===1?-0.17:0.17).normalize()
      normal.setXYZ(k,B.x,B.y,B.z)
      color.setXYZ(k,min(1,tint.x*light),min(1,tint.y*light),min(1,tint.z*light))
    }
    const offset=3*(nt+i)
    // Root to tip winding must agree with the surface for double-sided
    // materials, whose backfaces flip the lighting normal.
    index[offset]=first;index[offset+1]=first+2;index[offset+2]=first+1
  }
  const g=new BufferGeometry()
  g.setAttribute('position',position).setAttribute('normal',normal).setAttribute('color',color)
  if(uv)g.setAttribute('uv',uv)
  if(skinned)g.setAttribute('skinIndex',ids).setAttribute('skinWeight',blend)
  g.setIndex(new BufferAttribute(index,1))
  return {...part,geo:g,triangles:part.triangles+amount}
}

export function addCloseDetail(model,{density=1,coat=true,tileSize,normalStrength,inspect}={}) {
  if(!model?.parts||!(density>0&&density<=2)) throw new TypeError('Expected an animal model and density in (0, 2]')
  if(tileSize!=null&&(!Number.isFinite(tileSize)||tileSize<.004||tileSize>2)||
     normalStrength!=null&&(!Number.isFinite(normalStrength)||normalStrength<0||normalStrength>2))
    throw new RangeError('Expected tile size in [0.004, 2] metres and normal strength in [0, 2]')
  if(model.close||model.lod===1||!['bird','mammal'].includes(model.kind)) return model
  const budget=model.kind==='bird'?{body:3740,head:1460,mantle:2190,neck:1180}:
    model.key==='hedgehog'?{body:1648}:model.key==='common-pipistrelle'?{body:1372}:
    model.anchors.skin?{body:/^(persian|norwegian)-/.test(model.key)?17840:11540}:{body:4760,head:2136,tail:model.key==='edible-dormouse'?2420:346}
  const hoof=animalSpecies[model.key]?.motion==='hoof'
  const parts=model.parts.map(part=>{
    if(!Object.hasOwn(budget,part.part))return part
    const p=fibers(part,model,max(1,Math.floor(budget[part.part]*density)))
    if(!coat||p===part||model.key==='common-pipistrelle')return p
    if(model.kind==='bird'&&!model.anchors.young&&part.part!=='head'&&model.anchors.width)return plume(p,model,{tileSize,normalStrength,inspect})
    if(!model.anchors.skin)return p
    return groom(p,model,hoof,{tileSize,normalStrength,inspect})
  })
  if(parts.some((p,i)=>p!==model.parts[i])) {
    model.close={...model,parts,distant:undefined}
    model.radius=max(model.radius,model.span*0.863)
  }
  return model
}
