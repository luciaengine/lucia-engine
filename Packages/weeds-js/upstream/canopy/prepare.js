import {growCanopy,heightAt} from './tree.js'
import {foliage} from './habits.js'
import {shootVariants} from './shoots.js'
import {shootPictures,joinPictures,pictureRows} from './pictures.js'
import {treePictures,smallSheet,farSize,farTile,grid} from './impostor.js'
import {barkCharts,barkRows,joinBark,corkCharts} from './bark.js'

// Everything that takes time and needs no graphics card: the growth, the
// pictures and the bark. Plain arrays in and out, for a worker or a build.
const drawShoots=(kind,rows)=>shootPictures(shootVariants(foliage[kind],1),foliage[kind],{rows}),drawn=new Map()
export const jobs={
  // First view only. Keep the actual shoots, stem and light volume. Small
  // charts are quick to draw on one worker while the others paint full size.
  preview:({kind})=>({
    pictures:shootPictures(shootVariants(foliage[kind],1),foliage[kind],{size:48}),
    bark:barkCharts(kind,128),cork:corkCharts(48)
  }),
  bark:({kind,rows})=>barkRows(kind,...rows),
  joinBark:({parts})=>joinBark(parts),
  cork:()=>corkCharts(),
  picture:({kind,rows})=>drawShoots(kind,rows),
  joinPictures:({parts})=>{const p=joinPictures(parts);return {...p,sheet:smallSheet(p)}},
  pictures:({kind})=>{const p=drawShoots(kind);return {...p,sheet:smallSheet(p)}},
  // The nodes stay behind, only growth needs them.
  tree:({kind,options},later)=>{const {nodes,...tree}=growCanopy(kind,{...options,later});return tree},
  far:({tree,sheet,rows})=>treePictures(tree,sheet,{rows}),
  joinFar:({parts})=>joinFar(parts)
}
const share=(all,n)=>Array.from({length:n},(_,i)=>[Math.round(all*i/n),Math.round(all*(i+1)/n)])
export const pictureParts=share(pictureRows,4)
export const barkParts=[[0,512],[512,1024],[1024,1536],[1536,2048]]
/** The part of a tree its far pictures are drawn from. */
export function farPart({packets,count,volume:{low,size},height,wood}){
  const {position,normal,index}=wood[2]
  return {packets,count,volume:{low,size},height,wood:[null,null,{position,normal,index}]}
}
export const farRows=[[0,2],[2,4],[4,grid]]
export function joinFar(parts){
  const all={...parts[0],normal:new Uint8Array(farSize*farSize*4),cover:new Uint8Array(farSize*farSize*4)}
  parts.forEach((p,i)=>{for(const k of ['normal','cover'])all[k].set(p[k],farRows[i][0]*farTile*farSize*4)})
  return all
}
/** One tree with its far pictures, all in one go. */
export function prepareTree(kind,options){
  const tree=jobs.tree({kind,options})
  if(!drawn.has(kind))drawn.set(kind,drawShoots(kind))
  tree.far=treePictures(tree,drawn.get(kind))
  return tree
}

export const treeName=(job,kind,seed,height=18,habit,age=1)=>[job,kind,seed,height,...age<1?['age '+age]:[],...habit?[JSON.stringify(habit)]:[]].join(' ')
/**
 * Everything plantTrees would work out for some trees, one [name, result] after
 * the other. Results are plain objects of numbers and typed arrays. Store them
 * at build time and hand them back through the option `prepared`.
 */
export function* bakeTrees(kind,seeds,{height=18,age=1,far=true}={}){
  yield ['cork',jobs.cork()]
  yield ['bark '+kind,jobs.joinBark({parts:barkParts.map(rows=>jobs.bark({kind,rows}))})]
  const pictures=jobs.pictures({kind})
  yield ['pictures '+kind,pictures]
  for(const seed of seeds){
    const tree=jobs.tree({kind,options:{seed,height:heightAt(age,height),age}})
    yield [treeName('tree',kind,seed,height,undefined,age),tree]
    if(far)yield [treeName('far',kind,seed,height,undefined,age),joinFar(farRows.map(rows=>jobs.far({tree,sheet:pictures.sheet,rows})))]
  }
}

/** The buffers of a result, to hand over instead of copying them. */
export function buffersOf(value,found=new Set()){
  if(ArrayBuffer.isView(value))found.add(value.buffer)
  else if(value&&typeof value==='object')for(const v of Object.values(value))buffersOf(v,found)
  return [...found]
}
