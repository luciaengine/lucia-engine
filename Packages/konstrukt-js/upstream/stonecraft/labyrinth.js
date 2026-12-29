import { Vector3 } from 'three'
import { assembler, hash, random } from './solid.js'
import { unit } from './dressed-unit.js'

const tau=Math.PI*2
const xyz=({x,y,z})=>({x,y,z})

// A single route alternates direction at every lap. The short wall
// between the two openings of each pair rules out a radial shortcut.
export function buildLabyrinth(kind,points,o={},heightAt=()=>0){
  if(points.length!==2)throw new RangeError('Give a centre and one point aiming the entrance.')
  const read=(key,d,a,b)=>{
    const v=o[key]===undefined?d:o[key]
    if(!Number.isFinite(v)||v<a||v>b)throw new RangeError('Choose '+key+' between '+a+' and '+b+'.')
    return v
  }
  const circuits=read('circuits',3,2,9), laneWidth=read('laneWidth',.72,.38,1.8)
  const width=read('width',.22,.11,.38),height=read('height',.17,.09,.46)
  const length=read('blockLength',.39,.23,.7)
  const hand=o.hand??'right'
  if(!['left','right'].includes(hand)||!Number.isInteger(circuits))throw new RangeError('Choose left or right and a whole number of circuits.')
  const [a,b]=points,seed=o.seed??29, detail=o.detail??'full'
  const axis=new Vector3(b.x-a.x,0,b.z-a.z).normalize(),side=new Vector3(-axis.z,0,axis.x)
  // Reserve 20 mm on either side for chord error in the stones and
  // the sampled route. The lane width is the clear width, not a pitch.
  const step=laneWidth+width+.04, half=width/2
  const core=step*1.52, outer=core+circuits*step
  if(outer>16)throw new RangeError('Narrow the lanes or remove a circuit to keep the radius below 16 m.')
  const center=new Vector3(a.x,heightAt(a.x,a.z),a.z)
  const at=(x,z)=>center.clone().addScaledVector(axis,x).addScaledVector(side,z).setY(0)
  const survey=p=>p.clone().setY(heightAt(p.x,p.z))
  const polar=(r,t)=>at(r*Math.cos(t),r*Math.sin(t))
  const plan={kind,anchors:points,closed:false,parts:[],footings:[],connectors:[],detail,seed,
    labyrinth:{center:xyz(center),direction:xyz(axis),hand,laneWidth,width,height,circuits,innerRadius:core-half,
      outerRadius:outer+half,route:[],length:0,turns:[]}}
  const builder=assembler(plan,center,true), site={plan,member:builder.member}
  let index=0
  function place(foot,ring,marker=false){
    const key=hash(seed+index++*733)
    const p=survey(foot.reduce((p,q)=>p.add(q),new Vector3()).divideScalar(foot.length))
    const heights=[p.y,...foot.map(q=>survey(q).y)]
    const high=Math.max(...heights),lo=Math.min(...heights)-.035
    if(high-lo>height+.24)throw new RangeError('A labyrinth stone straddles a high ledge.')
    const part=unit(site,marker?'gate-stone':ring<0?'divider':'circuit-stone',foot,lo,
      high+height*(marker?1.64:.91+random(key)()*.18),key,{ring})
    plan.footings.push({id:part.id,position:xyz(p),embed:p.y-lo})
  }
  function visit(p){
    const v=survey(p),path=plan.labyrinth.route
    if(path.length)plan.labyrinth.length+=v.distanceTo(path.at(-1))
    path.push(xyz(v))
  }
  let sign=hand==='right'?1:-1
  const entrance=survey(at(outer+half+.16,sign*step/2))
  visit(entrance)
  plan.connectors.push({id:'entry',position:xyz(entrance),direction:xyz(axis),width:laneWidth})
  // Cut the last two stones on planes parallel to the divider. The
  // opening is a true lane width even on the smallest inner circle.
  for(let i=0;i<=circuits;i++,sign*=-1){
    const r=outer-i*step
    const first=sign>0?step-half:half, last=sign>0?half:step-half
    const start=Math.asin(first/(r-half)),end=tau-Math.asin(last/(r-half))
    const chord=Math.sqrt(8*.011*(r-half))
    const count=Math.max(16,Math.round((end-start)*r/length),Math.ceil(tau*(r+half)*1.24/chord))
    const jitter=random(seed+i*577)
    const edge=(R,u)=>{
      const lo=Math.asin(first/R),hi=tau-Math.asin(last/R)
      return polar(R,lo+(hi-lo)*u)
    }
    let prev=null
    for(let j=0;j<=count;j++){
      const u=(j+(j&&j<count?(jitter()-.5)*.24:0))/count
      const next=[edge(r-half,u),edge(r+half,u)]
      if(prev)place([prev[0],prev[1],next[1],next[0]],i,i===0&&(sign>0?j===1:j===count))
      prev=next
    }
    const gate=survey(at(Math.sqrt(r*r-step*step*.25),sign*step/2))
    plan.labyrinth.turns.push(xyz(gate))
    visit(gate)
    const lane=r-step/2
    const theta=Math.asin(.5*step/lane)
    if(i===circuits){
      visit(polar(lane,sign*theta))
      visit(center)
      break
    }
    const samples=Math.ceil((tau-2*theta)*lane/.17)
    for(let j=0;j<=samples;j++)visit(polar(lane,sign*(theta+(tau-2*theta)*j/samples)))
  }
  const a0=Math.sqrt((core-half)**2-half**2),a1=Math.sqrt((outer+half)**2-half**2)
  const n=Math.max(2,Math.round((a1-a0)/length))
  for(let i=0;i<n;i++){
    const u=a0+i*(a1-a0)/n,v=a0+(i+1)*(a1-a0)/n
    place([at(u,-half),at(v,-half),at(v,half),at(u,half)],-1,i===n-1)
  }
  return builder.finish()
}
