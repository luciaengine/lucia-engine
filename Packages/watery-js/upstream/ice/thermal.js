// Local column heat balance for a visual ice cover. SI properties and
// days for the accelerated weather driver. Never a load-bearing forecast.
import {ramp} from './fracture.js'

const latent=917*334000, waterCapacity=4186000
export function iceColumn(depth=1,current=0){
  return {depth:Math.max(.06,depth),current:Math.max(0,current),water:.87,ice:0,snow:0,film:0,covered:false}
}
export function thermalStep(cell,weather,days) {
  const {air,sun=0,snowfall=0}=weather
  const seconds=86400*days
  const inflow=2+cell.current*(94+Math.max(0,air)*4)
  const open=!cell.covered
  const rAir=.084, rSnow=cell.snow/.23, rIce=cell.ice/2.16
  const resist=rAir+rSnow+rIce
  const reflected=cell.snow>.002?.77:cell.ice>.004?.39:.13
  const cooling=((open?cell.water:0)-air)/resist-sun*(1-reflected)-inflow
  let energy=cooling*seconds
  if(open&&cell.water>0&&energy>0) {
    const heat=cell.water*waterCapacity*cell.depth
    cell.water=Math.max(0,Math.min(9,(heat-energy)/(waterCapacity*cell.depth)))
    energy=Math.max(0,energy-heat)
  }
  if(open&&air>-.39&&energy>0)energy=0
  if(energy<0){
    const slush=Math.min(cell.snow,-energy/(280*334000))
    cell.snow-=slush
    energy+=slush*280*334000
    cell.film+=slush*.28+Math.min(cell.ice,-energy/latent)
  } else {
    const refreeze=Math.min(cell.film,energy/latent)
    cell.film-=refreeze
  }
  cell.ice=Math.max(0,cell.ice+energy/latent)
  cell.covered=cell.ice>(cell.covered?.00035:.0022)
  cell.film=cell.covered?Math.min(.009,cell.film*Math.exp(-days*.96)):0
  if(cell.covered)cell.snow+=Math.max(0,snowfall)*days
  else {
    cell.snow=0
    cell.water=Math.min(9,cell.water+Math.max(0,-energy)/(waterCapacity*cell.depth))
  }
  return cell
}

export function winterWeather(day) {
  const warm=ramp(8.65,11.38,day)
  return {air:-3.35-6.58*ramp(.55,3.54,day)+17.5*warm,
    sun:5+52*warm,snowfall:.018*ramp(5.1,5.7,day)*(1-ramp(7.5,8.5,day))}
}

// Keep two bracketing fields. Playback cadence never changes the
// integrated result and scrubbing backwards costs at most one winter.
export function winterGrid(nx=84,nz=60) {
  const n=nx*nz,field=new Float32Array(4*n),past=new Float32Array(n*4),future=new Float32Array(n*4)
  let cursor=-1,cells,profiles
  function reset(){
    cursor=0;past.fill(0);future.fill(0)
    cells=[];profiles=[]
    for(let i=0;i<n;i++){
      const u=(i%nx)/(nx-1),v=Math.floor(i/nx)/(nz-1)
      const thread=.694+.085*Math.sin(6*v+1)+.038*Math.cos(12*v)
      const shelf=.46+(.35+.15*Math.sin(17*u+8*v))*Math.cos(6*u-3*v)
      const flow=1.38*Math.exp(-(((u-thread)/.117)**2))+.28*u+.17*shelf
      const depth=.11+2.67*ramp(.018,.58,u+.08*Math.sin(v*9))*(.6+.64*shelf)
      cells.push(iceColumn(depth,flow))
      past[4*i+3]=future[4*i+3]=cells[i].water
      profiles.push({shade:.75+.42*shelf,snow:.33+.7*shelf+.17*Math.sin(27*u+39*v)+.14*Math.sin(68*u-31*v)})
    }
  }
  function sample(day){
    const date=Math.max(0,Math.min(18,day))*10
    if(cursor<0||date<cursor-1)reset()
    while(cursor<date){
      const weather=winterWeather((cursor+.5)*.1)
      past.set(future)
      for(let i=0;i<n;i++){
        const cell=cells[i],p=profiles[i]
        thermalStep(cell,{air:weather.air,sun:weather.sun*p.shade,snowfall:weather.snowfall*p.snow},.1)
        future[4*i]=cell.ice;future[4*i+1]=cell.snow;future[4*i+2]=cell.film;future[4*i+3]=cell.water
      }
      cursor++
    }
    const alpha=1+date-cursor
    for(let i=0;i<field.length;i++)field[i]=past[i]+alpha*(future[i]-past[i])
    return field
  }
  return {nx,nz,sample}
}
