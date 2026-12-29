import {auditMesh} from '../landscaping-field.js'
import {Shell,TIERS} from './shell.js'
import {basalt,drum,columnWidth} from './basalt.js'
import {concretion} from './concretion.js'
import {hoodoo} from './hoodoo.js'
import {landform} from './landforms.js'
import {arch} from './arch.js'
import {tufa} from './tufa.js'
import {tsingy,crest} from './tsingy.js'
export {columnWidth}
export {crest as tsingyCrest}

// Trovants grow by cementation instead of shrinking.
export const processOf=(kind,form)=>form==='trovant'?'growth':formations[kind].process

// `process` names the control that ages a formation from 0 to 1.
export const formations={
  arch:{rock:'gohrisch',process:'erosion',value:.55,build:arch,
    materials:{gate:'gohrisch',bridge:'sandstone',seaArch:'limestone'},
    forms:{gate:[11.8,6.3,4.7],bridge:[13.6,7.15,3.54],seaArch:[12.75,7.36,4.78]}},
  landform:{rock:'sandstone',process:'erosion',value:.64,build:landform,
    materials:{graniteTor:'granite',talus:'limestone',pavement:'karst',mesa:'badland',seaStack:'basalt',rocheMoutonnee:'granite',potholes:'basalt'},
    forms:{tafoni:[6.5,3.55,3.05],fold:[9.6,4.7,3.8],graniteTor:[9.5,5.6,5.3],talus:[12,6,9],
      pavement:[8,1.15,6],mesa:[14,4.9,8.7],seaStack:[9.8,6.6,5.8],rocheMoutonnee:[12,3.8,7],potholes:[10,2.4,7]}},
  basalt:{rock:'basalt',process:'cooling',value:.35,build:basalt,
    forms:{organ:[9,5.4,3],rosette:[7.4,6.6,2.4],causeway:[8.4,2.5,6.6]}},
  concretion:{rock:'concretion',process:'shrinkage',value:.5,build:concretion,
    forms:{whole:[1.9,1.8,1.9],split:[1.9,1.8,1.9],trovant:[2.3,1.7,2]}},
  hoodoo:{rock:'badland',process:'erosion',value:.55,build:hoodoo,
    forms:{spires:[7.2,6,3.6],goblins:[7.4,3,4.6],chimneys:[7.6,6,4.6],mushroom:[4.4,3.6,4.4]}},
  tsingy:{rock:'karst',process:'rain',value:.6,build:tsingy,
    forms:{corridor:[8.6,4.8,6.4],maze:[7.6,4.4,5],blade:[1.5,3.4,.9]}},
  tufa:{rock:'tufa',process:'porosity',value:.5,build:tufa,
    forms:{lump:[1.3,.95,1.1],pillar:[.7,1.7,.65],ledge:[1.8,.42,1.2]}}
}

export function formation({kind='basalt',form,seed=42,id='formation',lod='near',size,root=.7,bend=.5,count,...rest}={}) {
  const type=Object.hasOwn(formations,kind)?formations[kind]:null
  if(!type)throw new RangeError('Unknown formation '+kind)
  form??=Object.keys(type.forms)[0]
  if(!Object.hasOwn(type.forms,form))throw new RangeError('Unknown form of '+kind+': '+form)
  const level=TIERS.indexOf(lod)
  if(level<0)throw new RangeError('Unknown tier '+lod)
  if(!Number.isFinite(seed))throw new RangeError('seed must be finite')
  const control=processOf(kind,form),process=rest[control]??type.value
  size??=type.forms[form].slice()
  if(!(process>=0&&process<=1))throw new RangeError(control+' ranges from 0 to 1')
  if(!Array.isArray(size)||size.length!==3||!size.every(v=>Number.isFinite(v)&&v>0&&v<=32))throw new RangeError('size dimensions must be positive and no greater than 32 metres')
  if(!(root>0)||!Number.isFinite(root)||!Number.isFinite(Math.fround(root))||!(Math.abs(bend)<=1))throw new RangeError('root must be positive and fit within the finite Float32 range; bend must be from -1 to 1')
  if(count!==undefined&&!(Number.isSafeInteger(count)&&count>0&&count<=40))throw new RangeError('Invalid tower count')
  const shape=type.build({seed,id,level,form,size,root,bend,count,[control]:process}).build()
  return describe(shape,{kind,form,rock:type.materials?.[form]??type.rock,seed,lod,size,[control]:process})
}

function describe(shape,info) {
  const {positions:p,indices}=shape
  const min=[Infinity,Infinity,Infinity],max=[-Infinity,-Infinity,-Infinity]
  let summit=0
  for(let j=0;j<p.length;j+=3){
    if(p[j+1]>max[1])summit=j
    for(let k=0;k<3;k++){
      min[k]=Math.min(min[k],p[j+k])
      max[k]=Math.max(max[k],p[j+k])
    }
  }
  const peak=[p[summit],p[summit+1],p[summit+2]]
  if(!min.concat(max).every(Number.isFinite)||p.some(v=>!Number.isFinite(v)))throw RangeError('size and root must produce finite Float32 positions for '+info.kind+' '+info.form)
  const audit=auditMesh(p,indices)
  if(audit.boundaryEdges||audit.windingConflicts||audit.signedVolume<=0)throw Error('Formation topology audit failed for '+info.kind+' '+info.form+' seed '+info.seed)
  return {...shape,...info,peak,bounds:{min,max},audit,triangles:indices.length/3}
}

export function drumPiece({id='stone',seed=42,size=[1,.5,.5],lod='near'}) {
  const shape=drum({seed,id,size,level:Math.max(0,TIERS.indexOf(lod))}).build()
  const p=shape.positions,mid=[0,1,2].map(k=>{
    let a=Infinity,b=-Infinity
    for(let j=k;j<p.length;j+=3){a=Math.min(a,p[j]);b=Math.max(b,p[j])}
    return (a+b)/2
  })
  for(let j=0;j<p.length;j++)p[j]-=mid[j%3]
  return shape
}
