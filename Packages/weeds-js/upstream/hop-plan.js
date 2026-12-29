import {finite,positive,unit,cellSeed} from './seed.js'
import {surfaceReader} from './surface.js'
import {hopProfile} from './field-specialties.js'

// Fixed rows are parallel to Z. Each bay carries complete planting slots.
// Its load wire joins two posts. Individual cords rise from ground samples
// to the same interpolation on that wire, even across a sloping row.
export function getHopPlan(options={}){
  const {heightAt,surfaceAt,seed=713,extent=18,density=1,
    rowSpacing=hopProfile.rowSpacing,spacing=hopProfile.spacing,
    height=hopProfile.height,jitter=.6,window}=options
  for(const [name,n] of Object.entries({extent,density,rowSpacing,spacing,height}))positive(n,name)
  finite(seed,'seed');unit(jitter,'jitter')
  const pitch=spacing/density
  if(pitch<.42||rowSpacing<1.32)throw new RangeError('Hops need 0.42 m between crowns and 1.32 m between rows')
  const count=Math.max(1,Math.round(5.2/pitch)),bay=count*pitch
  const surface=surfaceReader(surfaceAt)
  const ground=(x,z)=>surface?surface(x,z).height:heightAt?finite(heightAt(x,z),'heightAt result'):0
  const rows=Math.floor(extent/rowSpacing+.5),end=Math.floor(extent/pitch)
  const maxBay=Math.ceil(end/count)
  const posts=[],wires=[],cords=[]
  let left=-rows,right=rows,first=-maxBay,last=maxBay
  if(window){
    const {x,z,radius}=window
    finite(x,'window.x');finite(z,'window.z');positive(radius,'window.radius')
    left=Math.max(left,Math.floor((x-radius)/rowSpacing))
    right=Math.min(right,Math.ceil((x+radius)/rowSpacing))
    first=Math.max(first,Math.floor((z-radius)/bay))
    last=Math.min(last,Math.ceil((z+radius)/bay))
  }
  const station=k=>Math.min(end,Math.max(-end,k*count))
  for(let i=left;i<right&&first<last;i++){
    const x=(i+.5)*rowSpacing
    let previous
    for(let k=first;k<=last;k++){
      const index=station(k),z=index*pitch,soil=ground(x,z)
      const foot=[x,soil-.32,z],pin=[x,soil+height+.18,z]
      const post={foot,pin,top:[x,pin[1]+.093,z],soil,row:i,index}
      posts.push(post)
      if(previous){
        const wire={start:previous.pin,end:pin,row:i}
        wires.push(wire)
        for(let j=previous.index;j<index;j++){
          const dz=((cellSeed(seed,i,j)>>>10&1023)/1023-.5)*jitter*(pitch-Math.min(.42,pitch*.94))
          const at=(j+.5)*pitch+dz,y=ground(x,at)
          const u=(at-wire.start[2])/(z-wire.start[2])
          const tie=wire.start[1]+u*(pin[1]-wire.start[1])
          if(tie<=y)throw new RangeError('Hop wire intersects the terrain')
          cords.push({foot:[x,y-.025,at],tie:[x,tie,at],row:i,index:j})
        }
      }
      previous=post
    }
  }
  return {posts,wires,cords,bay,pitch,rowSpacing,height}
}
