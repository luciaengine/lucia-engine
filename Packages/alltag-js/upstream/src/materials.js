import { MeshStandardMaterial, DoubleSide, Vector2, Color } from 'three'
import { makePattern } from './patterns.js'
import { number } from './math.js'

// Vertex tints are independent of the finish. One paint can serve a green bowl
// and yellow rails. Varying the atmosphere never rewrites the object plan.
const recipes = {
  wood:    ['wood', .84, .01, .58],
  zinc:    ['zinc', .59, .66, .35],
  steel:   ['steel', .49, .76, .38],
  enamel:  ['paint', .32, .16, .21],
  paint:   ['paint', .59, .19, .45],
  rubber:  ['rubber', .87, .01, .55],
  cloth:   ['cloth', .98, 0, .48],
  lacquer: [null, .27, .02, 0],
  brass:   ['steel', .39, .74, .22],
  clay:    ['clay', .89, 0, .58],
  earth:   ['earth', .955, 0, .84],
  glass:   [null, .18, .18, 0],
  window:  [null, .13, .17, 0],
  water:   [null, .088, .063, 0],
  paper:   [null, .81, 0, 0],
  // Opal glass of a burning lamp. It shines by itself, the host adds the light it casts.
  glow:    [null, .55, 0, 0],
  // Outdoor matter of the farmyard: rusted iron, grey timber and its sawn ends,
  // matted hay and the cut-out tufts that stand off it.
  iron:    ['clay', .84, .14, .5],
  timber:  ['timber', .97, 0, .6],
  endgrain:['endgrain', .97, 0, .5],
  hay:     ['hay', 1, 0, .8],
  wisp:    ['wisp', 1, 0, .4]
}
export const finishes=Object.freeze({pine:0x41685a,oxblood:0x984634,sea:0x397478,butter:0xd19b38,
  sage:0x768975,ivory:0xede2c2,ink:0x273b40})
export const tint={wood:0xbe8a51,zinc:0xb6b8ad,steel:0x777a72,enamel:0xf2e5cf,paint:0x486658,
  rubber:0x282825,cloth:0xd8bd93,brass:0xd2a35a,lacquer:0x1b1613,clay:0xad6445,earth:0x563823,glass:0x224129,window:0x9fadab,water:0x609189,paper:0xfff2d6,glow:0xffdfae,
  iron:0x51382a,timber:0x8d8475,endgrain:0xb59f7e,hay:0xa39b6c,wisp:0xa39b6c}
// Mean colour of the fibre patterns, so distant models without maps keep their tone.
const plain={timber:[.64,.61,.57],endgrain:[.67,.64,.57],hay:[.46,.45,.36],wisp:[.41,.39,.31]}
const soaking=new Set(['cloth','wood','clay','earth','timber','endgrain','hay','wisp'])
export function createMaterials({size=256,wetness=0,overrides={},debug='beauty'}={}) {
  number(wetness,'wetness',0,1)
  if (![0,64,128,256,512,1024].includes(size)) throw new RangeError('Invalid size: expected one of [0, 64, 128, 256, 512, 1024]')
  if (!['beauty','slots','wear','wire'].includes(debug)) throw new RangeError('Unknown diagnostic mode')
  const bank=new Map(), maps=new Map()
  let disposed=false
  function apply(mat,key) {
    const [,roughness,metalness]=recipes[key]
    const wet=wetness*(['glass','water'].includes(key)?0:1)
    mat.roughness=roughness*(1-wet*.65)
    mat.metalness=metalness
    mat.color.setScalar(1-wet*(soaking.has(key)?.35:.12))
    if (!size&&plain[key]) mat.color.multiply(new Color(...plain[key]))
    if (debug==='slots') {
      mat.vertexColors=false
      mat.color.setHSL(Object.keys(recipes).indexOf(key)*.618%1,.69,.52)
    }
  }
  function get(key) {
    if (disposed) throw new Error('Material palette is disposed')
    if (overrides[key]?.isMaterial) return overrides[key]
    if (bank.has(key)) return bank.get(key)
    if (!Object.hasOwn(recipes,key)) throw new RangeError('Unknown finish '+key)
    const [pattern,,,strength]=recipes[key], transparent=key==='water'||key==='window'
    if (pattern&&size&&!maps.has(pattern)) maps.set(pattern,makePattern(pattern,size))
    const finish=pattern&&size?maps.get(pattern):{}
    const material=new MeshStandardMaterial({
      name:'alltag.'+key,vertexColors:true,...finish,
      normalScale:new Vector2(strength,strength),
      wireframe:debug==='wire',transparent,opacity:key==='window'?.23:transparent?.69:1,depthWrite:!transparent,
      ...(transparent||key==='cloth'||key==='paper'||key==='wisp'?{side:DoubleSide}:{}),
      ...(key==='wisp'&&size?{alphaTest:.5}:{}),
      ...(key==='glow'&&debug==='beauty'?{emissive:0xffcf8a,emissiveIntensity:1.5}:{})
    })
    apply(material,key)
    bank.set(key,material)
    return material
  }
  return {get,debug,
    get wetness(){return wetness},
    setWetness(value) {
      if (disposed) throw new Error('Material palette is disposed')
      wetness=number(value,'wetness',0,1)
      for (const [key,mat] of bank) apply(mat,key)
    },
    dispose() {
      if (disposed) return
      disposed=true
      bank.forEach(m=>m.dispose())
      maps.forEach(bundle=>Object.values(bundle).forEach(t=>t.dispose()))
      maps.clear()
      bank.clear()
    }}
}
