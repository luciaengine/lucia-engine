import {finite,positive,unit,cellSeed} from './seed.js'

// Field coordinates are in local metres. Sample at planting time, never per
// frame. One patch of weak soil affects stand density, height and maturity.
// Windthrow has its own bearing and longer tongues along the prevailing wind.
const sat=x=>Math.max(0,Math.min(1,x))
function ramp(a,b,x){
  const u=sat((x-a)/(b-a))
  return u*u*(3-2*u)
}
function noise(x,z,seed){
  const i=Math.floor(x),j=Math.floor(z),u=ramp(0,1,x-i),v=ramp(0,1,z-j)
  const a=cellSeed(seed,i,j),b=cellSeed(seed,i+1,j)
  const c=cellSeed(seed,i,j+1),d=cellSeed(seed,i+1,j+1)
  return ((a+(b-a)*u)*(1-v)+(c+(d-c)*u)*v)/2147483648
}

export const cultivationStyles=Object.freeze({
  broadcast:Object.freeze({sowing:'broadcast',gaps:.53,ripening:.91,lodging:.18}),
  tramlines:Object.freeze({tramlines:8,headland:2.1,gaps:.21,ripening:.58}),
  storm:Object.freeze({gaps:.37,ripening:.72,lodging:1,bearing:.49}),
  uneven:Object.freeze({gaps:.94,ripening:1,lodging:.24})
})

export function createFieldPattern(options={}){
  if(typeof options!=='object'||!options)throw new TypeError('Expected field options')
  const {seed=713,extent=18,sowing='rows',gaps=0,ripening=0,lodging=0,
    bearing=.38,tramlines=0,headland=0}=options
  finite(seed,'seed');positive(extent,'extent');finite(bearing,'bearing')
  if(sowing!=='rows'&&sowing!=='broadcast')throw new RangeError('Unknown sowing pattern')
  unit(gaps,'gaps');unit(ripening,'ripening');unit(lodging,'lodging')
  if(finite(tramlines,'tramlines')<0||tramlines>0&&tramlines<2.8)throw new RangeError('Tramline spacing must be zero or at least 2.8 metres')
  if(finite(headland,'headland')<0)throw new RangeError('Headland width must be nonnegative')
  const dx=Math.cos(bearing),dz=Math.sin(bearing)
  function sample(x,z,out={}){
    finite(x,'x');finite(z,'z')
    const soil=noise(x*.28+.219,z*.31-.36,seed^0xaa27)
    const rough=noise(x*1.073+.45,z*1.16+.183,seed^0x73fa)
    const patch=soil*.76+rough*.24
    const weakness=ramp(.105,.58,-patch)
    const edge=extent-Math.max(Math.abs(x),Math.abs(z))
    const turn=headland?1-ramp(headland-.37,headland+.14,edge):0
    const track=tramlines?Math.abs(x-tramlines*Math.round(x/tramlines)):0
    const wheel=tramlines?1-ramp(.149,.251,Math.abs(track-.86)):0
    const loss=gaps*weakness
    const along=x*dx+z*dz,across=z*dx-x*dz
    const gust=lodging?noise(along*.229,across*.515+.39,seed^0xc721):0
    const fall=lodging*ramp(.092,.473,gust+.27*rough+.21*soil)
    out.fertility=.5+.5*patch
    out.headland=turn
    out.wheel=wheel
    out.density=edge<0?0:(1-wheel)*(1-.89*turn)*(1-loss)
    out.height=(1-.39*loss)*(1-.58*turn)*(1-.58*wheel)
    out.maturityOffset=-.32*ripening*patch
    out.lodging=fall
    out.bearing=bearing+.38*rough+.58*soil
    return out
  }
  return Object.freeze({sample,sowing,extent,headland,tramlines,lodging,ripening})
}

export function patternFor(cultivation,seed,extent,tied=false){
  if(cultivation==null||cultivation===false)return null
  const style=typeof cultivation==='string'?
    Object.hasOwn(cultivationStyles,cultivation)&&cultivationStyles[cultivation]:cultivation
  if(!style||typeof style!=='object'||Array.isArray(style))throw new RangeError('Unknown cultivation style')
  return createFieldPattern({...style,seed,extent,lodging:tied?0:style.lodging})
}
