import {canopySteps} from './forest.js'
import {foliage} from './habits.js'
import {slots,variantCount} from './shoots.js'
import {viewCount} from './pictures.js'
import {cells} from './volume.js'

// Shaders take the graphics driver as long to build as the workers need to
// grow the trees. Both can happen at once: these stand-ins have the shape of
// the real data and nothing in them, so they ask for the very same shaders.
// Keep them until the trees are warm, then the finished shaders are reused.
const chart=()=>({width:4,height:4,colour:new Uint8Array(64),surface:new Uint8Array(64),relief:.01})
const speck=()=>({position:new Float32Array(9),normal:new Float32Array(9),uv:new Float32Array(6),bough:new Float32Array(12),graft:new Float32Array(9),index:new Uint32Array([0,1,2])})
export function emptyCharts(list){
  return Object.fromEntries(list.map(({kind})=>[kind,{bark:chart(),cork:chart(),pictures:{width:4,height:4,normal:new Uint8Array(64),cover:new Uint8Array(64),frames:new Float32Array(variantCount*viewCount*4),reach:1}}]))
}
export function* earlySteps(list,options){
  const bark=emptyCharts(list)
  const trees=list.map(({kind})=>({kind,height:18,count:1,packets:new Float32Array(12),shoots:{data:new Float32Array(variantCount*slots*12)},
    volume:{low:[0,0,0],size:1,peak:1,data:new Uint8Array(cells**3*2)},wood:Array.from({length:4},speck)}))
  return yield* canopySteps(trees,[{at:[0,-9000,0],tree:0}],{...options,bark,farSheet:4})
}
