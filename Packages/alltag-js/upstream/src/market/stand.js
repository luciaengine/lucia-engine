import { signs,profileGrid } from '../geometry.js'
import { bottle } from '../bottle.js'
import { sample } from '../math.js'

function board(b,plan) {
  const m=plan.measures,oak={color:0x724525,wear:.45},pin={color:0x8e7045}
  for (const s of signs) {
    b.rig=s>0?'board':'brace'
    const x=s>0?.251:.207
    for (const j of signs) {
      b.box('frame.upright.'+j+'.'+s,'wood',[j*x,m.length*.5,0],[.038,m.length,.041],oak)
      b.box('frame.pad.'+j+'.'+s,'rubber',[j*x,.004,0],[.04,.012,.043])
    }
    for (const y of s>0?[.31,1.002]:[.229,.794]) {
      b.box('frame.rail.'+y+'.'+s,'wood',[0,y,0],[x*2,.044,.036],oak)
      if(!b.far) for (const j of signs) {
        b.rod('frame.peg.'+y+'.'+j,'brass',[j*x,y,-.0215],[j*x,y,.0215],.0042,{n:8,color:0x776747})
      }
    }
    for(const j of signs) {
      b.rod('hinge.knuckle.'+s+'.'+j,'brass',[j*(x-.02),m.length,0],[j*(x+.021),m.length,0],.012,pin)
      b.box('hinge.tab.'+s+'.'+j,'steel',[j*x,m.length-.033,-s*.021],[.025,.069,.003],{color:0x77644b})
    }
  }
  // A second blank slate follows the narrower folding brace.
  b.rig='brace'
  b.box('back.slate','paint',[0,.512,-.029],[.399,.555,.016],{color:0x303b36})
  for (const j of signs) {
    b.box('back.bead.'+j,'wood',[j*.197,.512,-.039],[.017,.576,.014],oak)
    b.box('back.ledger.'+j,'wood',[0,.512+j*.279,-.039],[.383,.018,.014],oak)
  }
  b.rig='board'
  b.box('board.slate','paint',[0,.654,.03],[.484,.651,.018],{color:0x273431})
  for (const s of signs) {
    b.box('board.bead.'+s,'wood',[s*.234,.654,.04],[.018,.682,.016],{...oak,radius:.003})
    b.box('board.ledger.'+s,'wood',[0,.654+s*.329,.041],[.453,.018,.017],oak)
  }
  b.box('chalk.shelf','wood',[0,.303,.041],[.493,.024,.083],oak)
  b.rod('chalk.stub','clay',[.053,.321,.068],[.148,.321,.067],.0058,{color:0xe9e5d7})
  b.rod('chalk.stub.short','clay',[-.118,.32,.052],[-.066,.32,.059],.005,{color:0xddd4a2})
  b.box('chalk.edge','wood',[0,.319,.08],[.493,.012,.007],{...oak,radius:.002})
  b.rod('frame.hinge','brass',[-.273,m.length,0],[.273,m.length,0],.0078,pin)
  for (const j of signs) b.ball('frame.cap.'+j,'brass',[j*.273,m.length,0],[.005,.014,.014],pin)
}
function stall(b,plan) {
  const oak={color:0x996536,radius:.003}
  const trim={color:0x42533b,radius:.002}
  for (const s of signs) {
    const x=.879*s
    for (const t of signs) {
      const z=t*.348
      b.box('standard.'+s+'.'+t,'wood',[x,1.049,z],[.05,2.098,.05],oak)
      b.box('shoe.'+s+'.'+t,'steel',[x,.052,z],[.054,.104,.054],{color:0x5b594b})
      b.box('bracket.'+s+'.'+t,'wood',[x-s*.123,1.918,z],[.034,.374,.043],{...oak,rot:[0,0,-s*.75]})
      if(!b.far) {
        for(const y of [.723,1.801,2.045]) {
          b.box('strap.'+s+'.'+t+'.'+y,'steel',[x,y,z],[.055,.031,.055],{color:0x635540,radius:.003})
          b.rod('strap.rivet.'+s+'.'+t+'.'+y,'brass',[x,y,z+.026],[x,y,z+.032],.006,{n:6})
        }
        b.box('shoe.plate.'+s+'.'+t,'steel',[x,.003,z],[.083,.006,.083],{color:0x574b3e})
      }
      for (const y of [.728,1.824]) b.rod('bolt.'+s+'.'+t+'.'+y,'steel',[x-.03,y,z],[x+.03,y,z],.0075,{n:8})
    }
    b.box('rail.short.'+s,'wood',[x,.76,0],[.07,.108,.83],oak)
    b.box('rail.long.'+s,'wood',[0,.756,s*.358],[1.967,.084,.063],oak)
    b.box('rail.top.'+s,'wood',[0,2.044,s*.349],[2.15,.064,.06],oak)
    b.box('roof.beam.'+s,'wood',[x,2.05,0],[.053,.075,1.62],oak)
    b.box('roof.king.'+s,'wood',[x,2.206,0],[.06,.286,.06],oak)
    for (const t of signs) b.box('roof.pitch.'+s+'.'+t,'wood',[x,2.204,t*.4],[.056,.053,.88],{...oak,rot:[t*.37,0,0]})
  }
  for (let j=0;j<7;j++) b.box('counter.slat.'+j,'wood',[0,.822,(j-3)*.112],[1.97,.028,.11],
    {color:0xbd8b52,shade:()=>.84+sample(plan.seed,j)*.27})
  for (let i=0;i<16;i++) {
    const x=(i-7.5)*.117
    b.box('apron.'+i,'wood',[x,.427,.384],[.114,.69,.026],{color:i%3===0?0x8c5c37:0x95623c})
  }
  for (const h of [.137,.69]) {
    b.box('apron.cleat.'+h,'wood',[0,h,.354],[1.874,.065,.037],{...oak,color:0x765030})
    if (b.near) for (let i=0;i<16;i++) {
      const x=(i-7.5)*.117
      b.rod('apron.tack.'+h+'.'+i,'steel',[x,h,.394],[x,h,.398],.0037,{n:6,color:0x655849})
    }
  }
  b.box('stall.panel','paint',[0,.633,.409],[.852,.232,.027],trim)
  b.box('roof.ridge','wood',[0,2.342,0],[2.195,.049,.054],oak)
  for(const s of signs) {
    b.rod('awning.pole.'+s,'wood',[-1.11,2.041,s*.809],[1.11,2.041,s*.809],.019,{color:0x84552f,n:12})
    if(!b.far)for(const t of signs){
      const x=t*.879
      b.ring('awning.tie.'+s+'.'+t,'cloth',[x,2.042,s*.802],.038,.0036,{axis:[1,0,0],color:0xb39b74})
      b.rod('awning.tension.'+s+'.'+t,'cloth',[x,2.023,s*.798],[x,1.792,s*.364],.004,{color:0xc2a576,n:6})
    }
  }
  const stripes=14
  for (let i=0;i<stripes;i++) {
    const color=i%2?0xa64a35:0xe7d5ad
    const x=-1.12+i*2.24/stripes
    const rows=[]
    for (let j=0;j<=16;j++) {
      const z=(j-8)*.105
      rows.push(Array.from({length:5},(_,k)=>{
        const u=x+k*.04
        const belly=.025*Math.sin(Math.PI*(j%8)/8)*Math.cos(1.38*u)
        return [u,2.382-Math.abs(z)*.388-belly,z]
      }))
    }
    b.add('canvas.'+i,'cloth',profileGrid(rows,true,false),{color})
    if (b.near) b.tube('canvas.seam.'+i,'cloth',rows.map(p=>p[0]),.0028,{sides:5,steps:24,color:0xd9bf98})
    for (const s of signs) {
      const panel=[0,1].map(t=>Array.from({length:9},(_,j)=>{
        const u=j/8
        return [x+u*.16,2.057-t*(.117+.059*Math.sqrt(Math.max(0,1-(u*2-1)**2))),s*(.84+.007*t*Math.sin(Math.PI*u))]
      }))
      b.add('valance.'+i+'.'+s,'cloth',profileGrid(panel,s>0,false),{color})
      if(!b.far) b.tube('valance.binding.'+i+'.'+s,'cloth',panel[1],.0035,{steps:10,sides:5,color:0xd6bb94})
    }
  }
}
export function emitStand(b,plan) {
  if (plan.kind==='chalkboard') board(b,plan)
  else if (plan.kind==='marketStall') stall(b,plan)
  else bottle(b)
}
