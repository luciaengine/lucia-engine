import { X, Y, Z, O, hinge } from '../math.js'

// Clothing, linen and toilet things about 1900 to 1914, laid down for use.
const signs=[-1,1]
export const secondsOffset=.00968
export const specs = {
  // Round steel spectacles. fold brings both sides in behind the lenses.
  spectacles: {family:'market',size:[0.126,0.043,0.149],state:{fold:0},measures:{lens:.0205,centre:.0322,hinge:[.0615,.0345,-.004]}},
  // Hunter watch on its back. lid springs open, time runs through half a day.
  pocketWatch: {family:'market',size:[0.148,0.059,0.094],state:{lid:1,time:.42},measures:{radius:.0255,top:.0125,hinge:-.0252,swing:1.95}},
  brushSet: {family:'market',size:[0.3,0.035,0.25],measures:{brush:[-.10,.03,.02],mirror:[.055,.012,.06]}},
  // razor swings the hollow-ground blade out of its scales.
  shavingSet: {family:'market',size:[0.278,0.108,0.245],state:{razor:.72},measures:{pivot:[.045,.0085,.066],mug:[-.075,0,-.02],swing:3.1}},
  tobaccoPipe: {family:'market',size:[0.152,0.048,0.108],measures:{bowl:[-.052,.040,-.018]}},
  bowlerHat: {family:'market',size:[0.253,0.13,0.298],measures:{crown:.128,brim:.02}},
  ladiesHat: {family:'market',size:[0.454,0.127,0.441],measures:{crown:.105,brim:.225}},
  lacedBoots: {family:'market',size:[0.213,0.215,0.286],measures:{gap:.056,ankle:.205}},
  slippers: {family:'market',size:[0.201,0.064,0.265],measures:{gap:.052}},
  foldedBlanket: {family:'market',size:[0.526,0.113,0.395],measures:{top:.112,layers:6}},
  foldedTowels: {family:'market',size:[0.371,0.112,0.252],measures:{top:.114,towels:3}},
}
const corners=(contact,x,z,r=.02)=>{for (const i of signs) for (const j of signs) contact('lie.'+i+'.'+j,[i*x,0,j*z],'fixed',r)}
const poses = {
  spectacles(m,s,{rigs,anchor,contact,box,access}) {
    const [x,y,z]=m.hinge
    for (const i of signs) rigs[i>0?'right':'left']=hinge(Y,i*s.fold*(i>0?1.545:1.50),O,[i*x,y,z-(i>0?.0035*s.fold:0)])
    for (const i of signs) {
      contact('rim.'+i,[i*m.centre,0,.0045],'fixed',.003)
      contact('ear.'+i,[i*x,0,-.139],'fixed',.003,s.fold===0)
    }
    anchor('bridge','hand',[0,.030,.001],'fixed',X,Y)
    box('front',[0,.022,0],[.134,.044,.014])
    for (const i of signs) box('side.'+i,[0,-.012,-.07],[.008,.045,.142],i>0?'right':'left')
    access(.3,.3)
  },
  pocketWatch(m,s,{rigs,anchor,contact,box,access,result}) {
    const a=-s.time*2*Math.PI
    // The dial is read from the pendant side at -Z, twelve at the top.
    rigs.hour=hinge(Y,a,O,[0,m.top-.0022,0])
    rigs.minute=hinge(Y,12*a,O,[0,m.top-.0016,0])
    rigs.seconds=hinge(Y,720*a,O,[0,m.top-.00259,secondsOffset])
    rigs.lid=hinge(Z,s.lid*m.swing,O,[m.hinge,m.top-.0004,0])
    contact('case',O,'fixed',.012)
    contact('chain',[.09,0,.028],'fixed',.003)
    anchor('case','hand',[0,.012,0],'fixed',Y,[0,0,-1])
    anchor('bow','mount',[0,.006,-.0345],'fixed',X,Y)
    anchor('bar','mount',[.105,.003,.035],'fixed',X,Y)
    box('case',[0,.007,0],[.052,.014,.054])
    access(.3,.3)
    result.hours=s.time*12
  },
  brushSet(m,s,{anchor,contact,box,access}) {
    contact('brush',[-.10,0,-.055],'fixed',.02);contact('brush.grip',[-.10,0,.10],'fixed',.008)
    contact('mirror',[.055,0,-.055],'fixed',.03);contact('comb',[.145,0,.03],'fixed',.01)
    anchor('brush','hand',[-.10,.012,.09],'fixed',Z,Y)
    anchor('mirror','hand',[.055,.010,.085],'fixed',Z,Y)
    anchor('comb','hand',[.145,.004,.03],'fixed',Z,Y)
    box('brush',[-.10,.018,0],[.062,.036,.25])
    box('mirror',[.055,.006,0],[.11,.012,.25])
    box('comb',[.145,.003,.03],[.034,.006,.17])
    access(.4,.4)
  },
  shavingSet(m,s,{rigs,anchor,contact,box,access}) {
    rigs.blade=hinge(Y,s.razor*m.swing,O,m.pivot)
    const [x,,z]=m.mug
    for (const i of signs) contact('mug.'+i,[x+i*.034,0,z],'fixed',.006)
    contact('razor',[-.03,0,.066],'fixed',.006);contact('brush',[.075,0,-.04],'fixed',.012)
    anchor('brush','hand',[.075,.022,-.04],'fixed',Y,Z)
    anchor('mug','hand',[x-.058,.048,z],'fixed',Y,X)
    anchor('scales','hand',[-.03,.008,.066],'fixed',X,Y)
    anchor('edge','edge',[-.05,0,.0],'blade',X,Y)
    box('mug',[x,.043,z],[.10,.086,.085])
    box('brush',[.075,.054,-.04],[.046,.108,.046])
    box('razor',[-.02,.008,.066],[.155,.016,.02])
    access(.4,.4)
  },
  tobaccoPipe(m,s,{anchor,contact,box,access}) {
    contact('bowl',[-.045,0,-.018],'fixed',.006);contact('stem',[.062,0,-.018],'fixed',.004)
    contact('matches',[.035,0,.045],'fixed',.012)
    anchor('bowl','hand',m.bowl,'fixed',Y,X)
    anchor('stem','support',[.076,.008,-.018],'fixed',X,Y)
    anchor('matches','hand',[.035,.009,.045],'fixed',X,Y)
    box('pipe',[0,.023,-.018],[.158,.046,.04])
    box('matches',[.035,.009,.045],[.058,.018,.04])
    access(.3,.3)
  },
  bowlerHat(m,s,{anchor,contact,box,access}) {
    for (const i of signs) contact('brim.'+i,[0,0,i*.128],'fixed',.02)
    anchor('brim','hand',[0,.010,.145],'fixed',Z,Y)
    anchor('crown','hand',[0,m.crown,0],'fixed',Y,Z)
    anchor('peg','mount',[0,.100,0],'fixed',Y,Z)
    box('hat',[0,.065,0],[.255,.13,.30])
    access(.4,.4)
  },
  ladiesHat(m,s,{anchor,contact,box,access}) {
    for (const i of signs) contact('brim.'+i,[0,0,i*.21],'fixed',.02)
    anchor('brim','hand',[0,.02,.20],'fixed',Z,Y)
    anchor('peg','mount',[0,.085,0],'fixed',Y,Z)
    box('hat',[0,.07,0],[.45,.14,.44])
    access(.4,.5)
  },
  lacedBoots(m,s,{anchor,contact,box,access}) {
    for (const i of signs) {
      contact('heel.'+i,[i*m.gap,0,-.100],'fixed',.02)
      contact('ball.'+i,[i*(m.gap+.003),0,.055],'fixed',.03)
      anchor('shaft.'+i,'hand',[i*m.gap,m.ankle,-.105],'fixed',Z,Y)
      anchor('foot.'+i,'fill',[i*m.gap,.19,-.075],'fixed',Y,Z)
      box('boot.'+i,[i*m.gap,.10,0],[.098,.20,.29])
    }
    access(.4,.4)
  },
  slippers(m,s,{anchor,contact,box,access}) {
    for (const i of signs) {
      contact('heel.'+i,[i*m.gap,0,-.09],'fixed',.02)
      contact('ball.'+i,[i*(m.gap+.002),0,.06],'fixed',.03)
      anchor('heel.'+i,'hand',[i*m.gap,.040,-.130],'fixed',X,Y)
      anchor('foot.'+i,'fill',[i*m.gap,.045,-.05],'fixed',[0,.4,-.9165],Y)
      box('slipper.'+i,[i*m.gap,.035,0],[.09,.07,.26])
    }
    access(.4,.4)
  },
  foldedBlanket(m,s,{anchor,contact,surface,box,access}) {
    corners(contact,.21,.15,.03)
    anchor('fold','hand',[0,.055,.195],'fixed',X,Z)
    anchor('top','cargo',[0,m.top,0],'fixed',Y,Z)
    surface('top',[0,m.top,0],[.44,.32])
    box('blanket',[0,.055,0],[.52,.11,.39])
    access(.5,.6)
  },
  foldedTowels(m,s,{anchor,contact,surface,box,access}) {
    corners(contact,.14,.09,.03)
    anchor('fold','hand',[0,m.top/2,.125],'fixed',X,Z)
    anchor('top','cargo',[0,m.top,0],'fixed',Y,Z)
    surface('top',[0,m.top,0],[.30,.18])
    box('towels',[0,m.top/2,0],[.37,m.top,.25])
    access(.4,.5)
  },
}
export function pose(plan,state,api) {
  const describe=Object.hasOwn(poses,plan.kind)&&poses[plan.kind]
  if (!describe) throw new RangeError('Unknown toilette object '+plan.kind)
  describe(plan.measures,state,api)
  return api.result
}

export const adjust={foldedTowels:{towels:[1,6]}}
export function fit(plan) {
  if (plan.kind!=='foldedTowels') return
  const m=plan.measures
  if (!Number.isInteger(m.towels)) throw new RangeError('Expected a whole number for towels')
  m.top=.038*m.towels
  plan.size[1]=m.top-.002
}
