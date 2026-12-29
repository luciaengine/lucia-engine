import {BufferAttribute,Color} from 'three'

// Regional and historic breeds of cattle often differ from a modelled
// breed in little more than the coat. Paint a copy at load time: horns,
// eyes and claws keep their colour, light and shade of the coat stay.
const {max,min}=Math
export const coatKeys=Object.freeze(['cow','simmental-cow','highland-cow','bull','calf','water-buffalo',
  'brown-swiss','angus','galloway','limousin','jersey','simmental-calf','highland-calf','buffalo-calf'])
const tones=(dark,main,light,muzzle,quarters)=>Object.freeze({dark,main,light,muzzle,...(quarters!=null&&{quarters})})
export const coatTones=Object.freeze({
  'red-hill':tones(0x34160d,0x75331b,0x9c5230,0xb98872),
  'red-pied':tones(0x5a2414,0x8a3d20,0xf0e6d2,0xc79a88),
  yellow:tones(0x7d5527,0xb98544,0xdcbb80,0xc49a83),
  'dun-grey':tones(0x37322c,0x81796c,0xb5ab99,0x29272a),
  'steppe-grey':tones(0x5e5850,0xaaa498,0xd8d2c5,0x2b2827,0x625c55),
  black:tones(0x0d0c0c,0x1c1917,0x3a322b,0x171618),
})
const EYES=new Set([7,8]),HORN=12,NOSTRIL=13,JAW=9
const luminance=(a,i)=>.2126*a.getX(i)+.7152*a.getY(i)+.0722*a.getZ(i)
const ease=(a,b,x)=>{if(a===b)return x<a?0:1;const t=min(1,max(0,(x-a)/(b-a)));return t*t*(3-2*t)}

/** Sort the vertices of one level into coat, nostrils and everything that keeps its colour. */
function sort(lod) {
  const g=lod.parts[0].geo,{position,color,skinIndex,skinWeight}=g.attributes,n=position.count,index=g.index.array
  const link=Int32Array.from({length:n},(_,i)=>i)
  const root=i=>{while(link[i]!==i)i=link[i]=link[link[i]];return i}
  for(let i=0;i<index.length;i+=3) {
    link[root(index[i])]=root(index[i+1])
    link[root(index[i+1])]=root(index[i+2])
  }
  const shells=new Map()
  for(let i=0;i<n;i++) {
    const r=root(i)
    if(!shells.has(r)) shells.set(r,[])
    shells.get(r).push(i)
  }
  const coat=[],nostrils=[],hoof=lod.foot+lod.anchors.toe*1.6
  for(const shell of shells.values()) {
    const bones=new Set()
    let top=-Infinity,brightest=0
    for(const i of shell) {
      let best=0
      for(let k=1;k<4;k++) if(skinWeight.getComponent(i,k)>skinWeight.getComponent(i,best)) best=k
      bones.add(skinIndex.getComponent(i,best))
      top=max(top,position.getY(i))
      brightest=max(brightest,luminance(color,i))
    }
    const only=bones.size===1?[...bones][0]:-1
    if(only===NOSTRIL) nostrils.push(...shell)
    else if(only!==HORN&&only!==JAW&&!EYES.has(only)&&top>hoof&&brightest>.02) coat.push(...shell)
  }
  return {coat,nostrils}
}

function paint(lod,{dark,main,light,muzzle,quarters}) {
  const part=lod.parts[0],geo=part.geo.clone(),from=part.geo.attributes.color,at=geo.attributes.position
  const out=new Float32Array(from.count*3),c=new Color(),{coat,nostrils}=sort(lod),[nx,ny]=lod.anchors.nose
  for(let i=0;i<from.count;i++) out.set([from.getX(i),from.getY(i),from.getZ(i)],i*3)
  const order=coat.map(i=>luminance(from,i)).sort((a,b)=>a-b),share=q=>order[Math.floor(q*(order.length-1))]
  const low=share(.04),middle=share(.5),high=share(.96),reach=.085*lod.anchors.height
  const {hips,chest,head,nose,legs,height}=lod.anchors
  for(const i of coat) {
    const y=luminance(from,i)
    if(y<middle) c.copy(dark).lerp(main,ease(low,middle,y))
    else c.copy(main).lerp(light,ease(middle,max(high,middle+1e-4),y))
    if(quarters) {
      // Neck, shoulders and the lower thighs, fading towards the face.
      const x=at.getX(i),fore=ease(hips[0]+.35*(chest[0]-hips[0]),chest[0],x)*ease(nose[0],head[0]-.03*height,x)
      c.lerp(quarters,ease(low*.5,middle*.8,y)*max(.75*fore,.4*ease(legs[1][0][1]+.04*height,legs[1][0][1]-.15*height,at.getY(i))))
    }
    // The bare pad between the nostrils and the lips.
    if(muzzle) c.lerp(muzzle,ease(1.35,.75,Math.hypot(at.getX(i)-nx,at.getY(i)-ny)/reach))
    c.toArray(out,i*3)
  }
  if(muzzle) {
    const top=nostrils.reduce((m,i)=>max(m,luminance(from,i)),1e-4)
    for(const i of nostrils) c.copy(muzzle).multiplyScalar(.12+.88*luminance(from,i)/top).toArray(out,i*3)
  }
  geo.setAttribute('color',new BufferAttribute(out,3))
  return {...lod,parts:[{...part,geo}]}
}

/** Copy of a bovine in other colours. It shares the material of the original and follows the same joints. */
export function repaintCoat(model,coat='red-hill') {
  if(!model?.parts||!coatKeys.includes(model.key)) throw new TypeError('Expected a cow, bull, buffalo or calf')
  if(typeof coat==='string'?!Object.hasOwn(coatTones,coat):!coat) throw new RangeError('Unknown coat: '+coat)
  if(model.parts[0].geo.attributes.uv) throw new TypeError('Textured models cannot be repainted yet')
  const {main,dark,light,muzzle,quarters}=typeof coat==='string'?coatTones[coat]:coat
  if(main==null) throw new RangeError('A coat needs a main colour')
  const base=new Color(main),o={main:base,dark:dark==null?base.clone().multiplyScalar(.35):new Color(dark),
    light:light==null?base.clone().lerp(new Color(0xffffff),.18):new Color(light),muzzle:muzzle==null?null:new Color(muzzle),
    quarters:quarters==null?null:new Color(quarters)}
  const out=paint(model,o)
  if(model.distant) out.distant=paint(model.distant,o)
  if(model.close) out.close=paint(model.close,o)
  return out
}

/** Releases the geometry of one repainted copy. The original and the shared material stay. */
export function disposeCoat(model) {
  if(!model) return
  for(const lod of [model,model.distant,model.close]) lod?.parts?.[0]?.geo?.dispose()
}
