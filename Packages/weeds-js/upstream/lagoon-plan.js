import {cellSeed,random,finite,positive,unit} from './seed.js'
import {wildPlantProfiles} from './species.js'
import {surfaceReader} from './surface.js'

const species=Object.freeze(['turtleGrass','seaFeather','scrollAlga','seaCactus','redOgo','blueFork'])
export const lagoonProfile=Object.freeze({submerged:true,height:.435,moisture:1,disturbance:0,maturity:.48,species})
const islands=[4,2,5,3,1,4,5,2,1].map(i=>species[i])
const reefKinds=Object.freeze(['reefRose','coralWeed','redOgo','blueFork','scrollAlga','seaFeather'])
export const reefProfile=Object.freeze({...lagoonProfile,maturity:.36,species:reefKinds})
const coralKinds=Object.freeze(['seaAnemone','seaFan','tableCoral','brainCoral','seaStar','seaCucumber',
  'cushionSponge','antlerAlga','turtleGrass'])
export const coralGardenProfile=Object.freeze({...lagoonProfile,height:.46,maturity:.44,species:coralKinds})
const crowns=['tableCoral','brainCoral','seaFan','seaAnemone','tableCoral','seaFan','brainCoral','seaAnemone','seaAnemone']
const gardens=[0,1,0,2,1,0,3,1,0,2,1,4,3,0,5,1].map(i=>reefKinds[i])
const clamp=x=>Math.min(1,Math.max(0,x))
const smooth=t=>t*t*(3-2*t)
const ramp=(a,b,x)=>smooth(clamp((x-a)/(b-a)))
const mix=(a,b,t)=>a+(b-a)*t
const hash=(seed,i,j)=>(cellSeed(seed,i,j)>>>0)/4294967296

function noise(seed,x,z){
  const i=Math.floor(x),j=Math.floor(z),u=smooth(x-i),v=smooth(z-j)
  return mix(mix(hash(seed,i,j),hash(seed,i+1,j),u),mix(hash(seed,i,j+1),hash(seed,i+1,j+1),u),v)
}

// All distances are local metres, Y up. Water depth gates the canopy.
// Warped sand tongues break up the grass, smaller colonies share a colour
// and age, and an independent exposure field drives the current response.
export function lagoonField({biome='lagoon',seed=713,waterLevel=0,heightAt,surfaceAt,depthAt,channelAt,densityAt,
  heightScaleAt,flowAt,extent=6,center=[0,0],density=1}={}){
  const garden=biome==='coralGarden',reef=biome==='reef'
  if(biome!=='lagoon'&&!reef&&!garden)throw new RangeError('Expected lagoon, reef or coralGarden')
  if(!Number.isSafeInteger(seed))throw new RangeError('seed must be an integer')
  finite(waterLevel,'waterLevel')
  positive(extent,'extent')
  positive(density,'density')
  const cx=finite(center[0],'center x'),cz=finite(center[1],'center z')
  for(const [name,fn] of Object.entries({heightAt,depthAt,channelAt,densityAt,heightScaleAt,flowAt})){
    if(fn!=null&&typeof fn!=='function')throw new TypeError(name+' must be a function')
  }
  const surface=surfaceReader(surfaceAt)
  function sample(x,z){
    finite(x,'x');finite(z,'z')
    const bed=surface?.(x,z)??(heightAt?{height:finite(heightAt(x,z),'heightAt result')}:null)
    const depth=depthAt?finite(depthAt(x,z),'depthAt result'):bed?waterLevel-bed.height:1.65
    if(depthAt&&depth<0)throw new RangeError('depthAt must be nonnegative')
    const height=bed?.height??waterLevel-depth
    const open=channelAt?finite(channelAt(x,z),'channelAt result'):1
    const limit=densityAt?clamp(finite(densityAt(x,z),'densityAt result')):1
    const scale=heightScaleAt?finite(heightScaleAt(x,z),'heightScaleAt result'):1
    if(scale<0)throw new RangeError('heightScaleAt must be nonnegative')
    const flow=flowAt?unit(flowAt(x,z),'flowAt result'):.42
    const u=x+.79*noise(seed+1,x*.73,z*.67)+.12*Math.sin(z*3.1)
    const v=z+.66*noise(seed+2,x*.81,z*.86)+.21*Math.sin(x*2.7)
    const meadow=noise(seed+3,u*.41,v*.31)
    const ridge=noise(seed+4,u*1.41,v*1.14)
    const canopy=reef?ramp(.298,.49,meadow*.55+ridge*.45):ramp(.22,.53,meadow*.72+ridge*.28)
    const patch=noise(seed+5,u*.82,v*.95)
    const flush=noise(seed+9,u*.73,v*.57)
    const vigor=clamp(.05+.35*canopy+.29*ridge+.47*flush-.18*flow)
    const size=scale*(.77+.53*ramp(.21,.83,flush))*(.45+.55*ramp(.12,.58,open))
    const habitat=limit*ramp(.07,.37,depth)*(1-ramp(5.5,10,depth))*
      ramp(.14,.41,open)*(1-.45*ramp(.52,1,flow))
    const cover=habitat*canopy
    // Patches share the nearest jittered colony. A little grass survives
    // inside them, especially where a strong current sweeps the bank.
    const a=u*1.23,b=v*1.51,i=Math.floor(a),j=Math.floor(b)
    let nearest=Infinity,id
    for(let dz=j-1;dz<=j+1;dz++)for(let dx=i-1;dx<=i+1;dx++){
      const ax=a-dx-.17-.66*hash(seed+6,dx,dz),az=b-dz-.17-.66*hash(seed+7,dx,dz)
      const d=ax*ax+az*az
      if(d<nearest){nearest=d;id=cellSeed(seed+8,dx,dz)}
    }
    const slope=surface?[bed.sx,bed.sz]:undefined
    if(garden){
      // A high shelf carries the fixed colonies. Reserve the uncolonised
      // part of the same margin for solitary animals on the sand.
      const crest=1-ramp(.046,.58,nearest)
      const relief=.44*meadow+.42*ridge+.14*crest
      const bank=ramp(.314,.502,open)
      const shelfCover=bank*ramp(.345,.522,relief)
      const sand=Math.max(1-bank,(1-ramp(.32,.43,relief))*ramp(.09,.29,relief))
      return {height,depth,flow,vigor,grass:0,colony:crowns[(id>>>0)%crowns.length],slope,
        cover:habitat*shelfCover,sand:habitat*sand,scale:size*(.85+.22*crest)}
    }
    if(reef){
      // A colony has a shared core and a low skirt. Broken margins
      // expose sand between overlapping red fans and lilac sprays.
      const core=1-ramp(.025,.55,nearest)
      const colony=gardens[(id>>>0)%gardens.length]
      const short=colony==='reefRose'||colony==='coralWeed'
      return {height,depth,flow,vigor,grass:0,colony,slope,
        cover:cover*(.8+.2*core),scale:size*(.76+.4*core)*(short?1.18:.82)}
    }
    const colony=islands[(id>>>0)%islands.length]
    const grass=clamp(.1+.8*ramp(.29,.72,patch)+.31*flow-.17*ridge)
    return {height,depth,scale:size,flow,cover,vigor,grass,colony,slope}
  }
  return {biome,seed,extent,cx,cz,density,waterLevel,sample}
}

// Priority precedes the masks so adjacent tiles agree without a border
// cache. Most sites reserve a small skirt. A few reserve room for a
// complete table or an animal lying across the sand. Use an independent
// scramble for the offset so big colonies don't line up on the grid.
const jitter=h=>.025+.95*((h&65535)+.5)/65536
const shelf=.219,patch=.139,skirt=.067
function space(h){
  const rank=.5+h/4294967296
  return rank<.059?shelf:rank<.17?patch:skirt
}
function crowded(seed,i,j,u,v,h,garden,pitch){
  const radius=garden?space(h):0
  const reach=garden?Math.ceil((radius+shelf)/pitch):1
  for(let dz=-reach;dz<=reach;dz++)for(let dx=-reach;dx<=reach;dx++){
    if(!dx&&!dz)continue
    const other=cellSeed(seed,i+dx,j+dz)
    if(other>h||other===h&&(dz>0||dz===0&&dx>0))continue
    const limit=garden?(radius+space(other))/pitch:.68
    const offset=garden?Math.imul(other,0x9e3779b1):other
    if((dx+jitter(offset)-u)**2+(dz+jitter(offset>>>16)-v)**2<limit*limit)return true
  }
  return false
}

// Only a few members live flat on the sand. Check their immediate
// neighbours before enlarging the body. Masking and tile limits must
// never change this decision. No extra terrain or depth reads.
function sandClearance(seed,i,j,u,v,pitch){
  let room=.29
  // A soft skirt can spread to 16 cm, a large colony to 1.44 times
  // its cell radius. Ignore neighbours that lose the priority test.
  const reach=Math.ceil((room+1.44*shelf)/pitch)
  for(let dz=-reach;dz<=reach;dz++)for(let dx=-reach;dx<=reach;dx++){
    if(!dx&&!dz)continue
    const h=cellSeed(seed,i+dx,j+dz),offset=Math.imul(h,0x9e3779b1)
    const x=jitter(offset),z=jitter(offset>>>16)
    const d2=((dx+x-u)**2+(dz+z-v)**2)*pitch*pitch
    const reserve=Math.max(.16,1.44*space(h))
    if(d2>=(room+reserve)**2)continue
    if(!crowded(seed,i+dx,j+dz,x,z,h,true,pitch))room=Math.sqrt(d2)-reserve
  }
  return room
}


function gardenForm(site,h,t){
  const radius=space(h)
  if(site.sand>site.cover&&radius>=patch)return t<.61?'seaStar':'seaCucumber'
  if(radius===shelf)return t<.78?site.colony:t<.91?'tableCoral':'seaFan'
  if(radius===patch)return t<.43?'seaAnemone':t<.77?'brainCoral':'cushionSponge'
  if(site.flow>.64||t<.082)return 'turtleGrass'
  if(site.colony==='seaAnemone'&&t>.68)return 'seaAnemone'
  return t<.51?'antlerAlga':'cushionSponge'
}

export function plantLagoon({biome,seed,extent,cx,cz,density,waterLevel,sample}){
  const reef=biome==='reef',garden=biome==='coralGarden'
  const pitch=garden?.169:.167
  const roots=Object.fromEntries((garden?coralKinds:reef?reefKinds:species).map(k=>[k,[]]))
  const left=cx-extent,right=cx+extent,near=cz-extent,far=cz+extent
  const i0=Math.floor(left/pitch),i1=Math.ceil(right/pitch)
  const j0=Math.floor(near/pitch),j1=Math.ceil(far/pitch)
  if(![i0,i1,j0,j1].every(Number.isSafeInteger))throw new RangeError('Lagoon is outside the planting grid')
  for(let j=j0;j<j1;j++)for(let i=i0;i<i1;i++){
    const h=cellSeed(seed,i,j)
    const offset=garden?Math.imul(h,0x9e3779b1):h
    const u=jitter(offset),v=jitter(offset>>>16),x=(i+u)*pitch,z=(j+v)*pitch
    if(x<left||x>=right||z<near||z>=far||crowded(seed,i,j,u,v,h,garden,pitch))continue
    const site=sample(x,z)
    const rng=random(cellSeed(seed+31,i,j))
    const roll=rng(),draw=rng()
    const name=garden?gardenForm(site,h,draw):reef?(draw<.083?(site.colony==='reefRose'?'coralWeed':'reefRose'):site.colony)
      :draw<site.grass?'turtleGrass':site.colony
    const plant=wildPlantProfiles[name]
    if(site.scale===0||roll>=(plant.bottom?site.sand*.25:site.cover)*density)continue
    const vigor=clamp(site.vigor+(rng()-.5)*.24)
    // Algal branches and the sponge's soft fringe can interlace. The
    // main bodies and separate sand animals keep the full reservation.
    const fill=garden&&space(h)===skirt?1.66:1
    const size=garden?Math.min(1.38,fill*space(h)/plant.clearance)*(.83+.19*vigor+.22*rng())*site.scale:
      (.45+.64*vigor+.52*rng())*site.scale
    // Only the lower 55% follows the bed. The uphill edge can still
    // overtop a short fan. Bound its horizontal reach in plant heights.
    let clearance=1.25
    if(site.slope){
      const [xGrade,zGrade]=site.slope
      const grade=Math.hypot(clamp(Math.abs(xGrade)),clamp(Math.abs(zGrade)))
      const span=name==='cushionSponge'?2.36:name==='seaFan'?.69:garden?1.47:name==='reefRose'?1.5:1
      clearance=plant.bottom?1.25+3.3*grade:Math.max(clearance,.55+grade*span)
    }
    const maxHeight=(Math.min(site.depth,waterLevel-site.height)-.055)/clearance
    // Keep a small margin around the tips of the arms and feeding tentacles.
    const room=plant.bottom?sandClearance(seed,i,j,u,v,pitch)/(.55*plant.rowSpacing):Infinity
    const scale=Math.min(size,room,maxHeight/plant.height)
    if(scale<.14)continue
    roots[name].push({x,y:site.height,z,scale,maxHeight,yaw:rng()*Math.PI*2,variant:Math.floor(3*rng()),
      vigor,exposure:.29+.71*site.flow,...(site.slope?{slope:site.slope}:{})})
  }
  return {biome,seed,waterLevel,center:[cx,cz],extent,roots}
}

export function getLagoonPlan(options){
  return plantLagoon(lagoonField(options))
}
