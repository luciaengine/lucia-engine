import {X,Y,Z,O,identity,hinge} from '../math.js'

// Survey envelopes use metres and put the ground contact at local Y = 0.
// Decal positions mark the front surface (+Z) with a 1 mm clearance.
export const streetSpecs={
  wireBin:{family:'street',size:[.56,.86,.54],state:{pull:0},measures:{
    opening:[.40,.75,.38],insertPull:.48,clearance:[.72,.86,.72],
    panels:[{id:'label',at:[0,.746,.249],width:.34,height:.12,yaw:0}]}},
  ashBin:{family:'street',size:[.34,1.16,.34],state:{lid:0},measures:{
    radius:.15,body:[.31,.47,.31],panel:[.16,.09],
    panels:[{id:'label',at:[0,.89,.155],width:.15,height:.075,yaw:0,arcRadius:.154}]}},
  dustbin:{family:'street',size:[.69,.85,.60],state:{lid:0},measures:{
    radius:.28,bodyHeight:.68,handleSpan:.48,capacity:90,
    panels:[{id:'label',at:[0,.42,.276],width:.20,height:.11,yaw:0,arcRadius:.275}]}},
  mailbox:{family:'street',size:[.48,1.42,.49],state:{flap:0},measures:{
    slot:[.25,.025],slotHeight:1.04,postHeight:.54,flapPivot:[0,1.105,.203],
    panels:[{id:'service',at:[0,.84,.218],width:.35,height:.16,yaw:0,arcRadius:.217}]}},
  bikeRack:{family:'street',size:[1.50,.82,.92],measures:{
    slots:2,slotCenters:[-.43,.43],wheelRadius:.34,wheelWidth:.055,entryZ:.46,stopZ:-.43,
    panels:[]}},
  bikeHoop:{family:'street',size:[.86,.86,.18],measures:{
    width:.72,height:.82,pipeRadius:.018,panels:[]}},
  bollard:{family:'street',size:[.27,.84,.27],measures:{
    height:.78,baseRadius:.13,shaftRadius:.078,panels:[]}},
  posterStand:{family:'street',size:[.88,1.92,.48],measures:{
    display:[.74,1.03],displayCenter:[0,1.31,.184],panels:[{id:'poster',at:[0,1.31,.185],width:.72,height:1.01,yaw:0}]}},
  posterColumn:{family:'street',size:[1.06,2.50,1.06],measures:{
    radius:.49,panelHeight:1.12,panels:[
      {id:'poster.front',at:[0,1.61,.491],width:.92,height:1.08,yaw:0,arcRadius:.49},
      {id:'poster.left',at:[-.4252,1.61,-.2455],width:.92,height:1.08,yaw:-2.0943951023931953,arcRadius:.49},
      {id:'poster.right',at:[.4252,1.61,-.2455],width:.92,height:1.08,yaw:2.0943951023931953,arcRadius:.49}]}},
  timetable:{family:'street',size:[.64,2.14,.46],measures:{
    panel:[.39,.80],panelCenter:[0,1.57,.215],panels:[{id:'schedule',at:[0,1.57,.216],width:.37,height:.78,yaw:0}]}},
  stopSign:{family:'street',size:[.56,2.14,.18],measures:{
    signCenter:[0,1.63,.068],signRadius:.26,nameCenter:[0,1.23,.073],
    panels:[
      {id:'stop-mark',at:[0,1.63,.080],width:.22,height:.22,yaw:0},
      {id:'locality',at:[0,1.23,.104],width:.40,height:.14,yaw:0}]}},
  newsBox:{family:'street',size:[.60,1.51,.50],state:{hatch:0},measures:{
    hatchPivot:[0,.44,.226],displayCenter:[0,.91,.242],
    panels:[
      {id:'masthead',at:[0,1.29,.229],width:.40,height:.18,yaw:0},
      {id:'edition',at:[0,.96,.229],width:.38,height:.42,yaw:0}]}},
  phoneBooth:{family:'street',size:[1.12,2.40,1.08],state:{door:0},measures:{
    doorway:[.91,2.12],doorPivot:[-.455,.16,.49],insidePhone:[.415,1.28,-.05],
    panels:[{id:'telephone-sign',at:[0,2.05,.514],width:.42,height:.12,yaw:0}]}},
  handPump:{family:'street',size:[.46,1.95,1.37],state:{stroke:.5},measures:{
    footSpan:.42,spout:[0,1.10,.43],leverPivot:[0,1.58,-.04],leverLength:.79,panels:[]}}
}

const both=[-1,1]
const moved=(axis,angle,pivot)=>hinge(axis,angle,pivot,pivot)
const translated=position=>({x:[...X],y:[...Y],z:[...Z],origin:[...position]})

// This module remains renderer-free. The host plan layer supplies placement,
// collision and interaction helpers and owns state-range validation.
export function streetPose(plan,state,{result,rigs,anchor,contact,four,box,surface,access,spaces}){
  const {kind,measures:m,size}=plan
  if(kind==='wireBin'){
    const pullDistance=state.pull*m.insertPull
    rigs.insert=translated([0,0,pullDistance])
    four(.235,.235)
    for(const s of both){
      anchor('corner.'+s,'frame',[s*.245,.83,.225])
      anchor('insert-grip.'+s,'hand',[s*.17,.77,.28],'insert',Z,Y)
    }
    anchor('liner.bottom','support',[0,.035,0],'insert',Y,Z)
    surface('rim',[0,.84,0],[.50,.47])
    surface('liner.floor',[0,.12,0],[.40,.38],'insert')
    box('cage',[0,.42,0],[.54,.84,.54])
    box('insert',[0,.40,0],[.40,.68,.38],'insert')
    box('insert-pull-clearance',[0,.41,(size[2]+m.insertPull)/2],[m.clearance[0],.78,size[2]+m.insertPull],'fixed',spaces)
    access(.50,.72)
    result.insertPullDistance=pullDistance
  }else if(kind==='ashBin'){
    rigs.lid=moved(X,-state.lid*1.28,[0,1.075,-.07])
    contact('post-base',[0,0,0],'fixed',.055)
    anchor('ash-opening','service',[0,1.05,0],'lid',Y,Z)
    anchor('wall-bracket','mount',[0,.72,-.16])
    box('pedestal',[0,.38,0],[.12,.72,.12])
    box('pedestal.foot',[0,.025,0],[.17,.05,.17])
    box('body',[0,.84,0],[.34,.47,.34])
    box('lid',[0,1.105,0],[.34,.10,.34],'lid')
    box('lid-swing',[0,.98,.12],[.42,.38,.35],'lid',spaces)
    access(.48,.5)
  }else if(kind==='dustbin'){
    rigs.lid=moved(X,-state.lid*1.18,[0,.745,-.245])
    four(.23,.23)
    anchor('handle.left','hand',[-.25,.72,0])
    anchor('handle.right','hand',[.25,.72,0])
    anchor('opening','service',[0,.82,0],'lid',Y,Z)
    surface('inside',[0,.70,0],[.46,.46])
    box('body',[0,.38,0],[.58,.68,.58])
    box('lid',[0,.772,0],[.60,.12,.60],'lid')
    box('lid.knob',[0,.81,.055],[.06,.05,.06],'lid')
    box('lid-swing',[0,.85,.12],[.66,.44,.60],'lid',spaces)
    for(const s of both){
      box('handle.'+s,[s*.31,.72,-.075],[.07,.20,.04])
      for(const t of both)box('foot.'+s+'.'+t,[s*.18,.022,t*.18],[.105,.044,.105])
    }
    access(.62,.85)
  }else if(kind==='mailbox'){
    rigs.flap=moved(X,-state.flap*.95,m.flapPivot)
    contact('post',[0,0,0],'fixed',.045)
    anchor('letter-slot','mail',[0,m.slotHeight,.216])
    anchor('service-flap','hand',[0,m.slotHeight+.035,.23],'flap',Z,Y)
    anchor('door-key','service',[.18,.65,.225])
    surface('collection-door',[0,.65,.217],[.34,.27])
    box('post',[0,m.postHeight/2,0],[.075,m.postHeight,.075])
    box('pillar.shell',[0,.90,0],[.46,.78,.46])
    box('crown',[0,1.33,0],[.46,.18,.46])
    box('letter-flap',[0,m.slotHeight+.015,.215],[.30,.065,.016],'flap')
    box('flap.grip',[0,1.022,.223],[.095,.014,.01],'flap')
    box('slot.weatherhood',[0,1.095,.224],[.32,.03,.04],'flap')
    box('slot.weatherhood.lip',[0,1.078,.246],[.32,.008,.008],'flap')
    box('collection.door',[0,.65,.217],[.35,.28,.026])
    box('mail-clearance',[0,.68,(.42+.44)/2],[.54,.78,.44],'fixed',spaces)
    access(.64,.74)
  }else if(kind==='bikeRack'){
    for(const s of both)for(const t of both)contact('outer-foot.'+s+'.'+t,[s*.70,0,t*.43],'fixed',.05)
    for(const s of both){
      const x=s*.43
      anchor('wheel.'+s,'wheel',[x,.34,-.08],'fixed',Z,X)
      anchor('lock.'+s,'lock',[s*.20,.73,-.18],'fixed',X,Y)
    surface('wheel.channel.'+s,[x,0,0],[.11,.86])
      for(const side of both){
        const railX=x+side*.048
        box('wheel.rail.'+s+'.'+side,[railX,.012,0],[.024,.024,.86])
        box('wheel.stop.'+s+'.'+side,[railX,.11,-.43],[.024,.22,.024])
        box('wheel.mount.'+s+'.'+side,[railX,.0125,-.34],[.10,.025,.09])
      }
      box('bike.approach.'+s,[x,.70,.46+1.0],[.70,1.4,2.0],'fixed',spaces)
    }
    for(const s of both){
      box('outer.rail.'+s,[s*.70,.016,0],[.028,.028,.86])
      box('outer.foot.front.'+s,[s*.70,.02,.39],[.09,.04,.09])
      box('outer.foot.rear.'+s,[s*.70,.02,-.43],[.09,.04,.09])
    }
    box('rear.crossbar',[0,.022,-.43],[1.40,.032,.032])
    box('centre.locking.hoop',[0,.40,-.18],[.43,.80,.05])
    access(.82,1.52)
    result.wheelSlots=m.slotCenters.map((x,index)=>({id:'wheel.'+(index+1),x,radius:m.wheelRadius,width:m.wheelWidth}))
  }else if(kind==='bikeHoop'){
    for(const s of both){
      contact('foot.'+s,[s*.36,0,0],'fixed',.04)
      anchor('lock.'+s,'lock',[s*.27,.72,0],'fixed',X,Y)
    }
    box('bike-clearance',[0,.55,.44],[1.10,1.1,1.02],'fixed',spaces)
    access(.95,1.08)
  }else if(kind==='bollard'){
    contact('base',[0,0,0],'fixed',.09)
    anchor('top','obstacle',[0,.80,0])
    box('bollard',[0,.415,0],[.264,.83,.264])
    box('pedestrian-clearance',[0,.40,0],[.30,.84,.30],'fixed',spaces)
  }else if(kind==='posterStand'){
    for(const s of both){
      contact('front-foot.'+s,[s*.36,0,.16],'fixed',.04)
      contact('rear-foot.'+s,[s*.36,0,-.20],'fixed',.04)
      anchor('front-leg.'+s,'support',[s*.36,.12,.16])
    }
    surface('display',[0,1.31,.24],[m.display[0],m.display[1]])
    box('poster-frame',[0,1.31,.19],[.82,1.20,.09])
    for(const s of both){
      box('stand.front.leg.'+s,[s*.36,.45,.16],[.05,.90,.07])
      box('stand.rear.leg.'+s,[s*.38,.45,-.10],[.05,.90,.30])
    }
    box('stand.feet',[0,.02,-.02],[.86,.04,.44])
    box('poster-clearance',[0,.96,.38],[.94,1.92,.46],'fixed',spaces)
    access(.78,1.0)
  }else if(kind==='posterColumn'){
    contact('base',[0,0,0],'fixed',.24)
    for(let i=0;i<3;i++){
      const yaw=i*Math.PI*2/3
      anchor('poster.'+i,'display',[Math.sin(yaw)*(m.radius+.001),1.61,Math.cos(yaw)*(m.radius+.001)],'fixed',[Math.sin(yaw),0,Math.cos(yaw)],Y)
    }
    surface('poster.wrap',[0,1.61,0],[m.radius*2,m.panelHeight])
    box('column',[0,1.24,0],[1.04,2.48,1.04])
    box('public-clearance',[0,1.1,.42],[1.28,2.2,1.02],'fixed',spaces)
    access(.72,1.28)
  }else if(kind==='timetable'){
    contact('post-base',[0,0,0],'fixed',.055)
    anchor('schedule','read',[0,1.57,.24])
    anchor('service-panel','service',[0,1.57,.23])
    surface('schedule',[0,1.57,.23],[m.panel[0],m.panel[1]])
    box('post',[0,.62,0],[.094,1.16,.094])
    box('post-foot',[0,.035,0],[.19,.07,.19])
    box('lower.bracket',[0,1.12,-.015],[.31,.10,.20])
    box('case',[0,1.57,.13],[.52,.98,.20])
    box('hood',[0,2.11,.12],[.64,.055,.44])
    box('read-clearance',[0,1.22,.54],[.74,1.72,.74],'fixed',spaces)
    access(.72,.76)
  }else if(kind==='stopSign'){
    contact('post-base',[0,0,0],'fixed',.045)
    anchor('stop-mark','sign',[0,m.signCenter[1],m.signCenter[2]+.025])
    anchor('locality','read',[0,m.nameCenter[1],.09])
    box('sign-pole',[0,1.06,0],[.056,2.12,.056])
    box('sign.mounts',[0,1.61,0],[.42,.10,.12])
    box('sign-face',[0,m.signCenter[1],m.signCenter[2]],[.55,.55,.084])
    box('locality-plate',[0,m.nameCenter[1],m.nameCenter[2]],[.44,.20,.035])
    box('footway-clearance',[0,.80,.24],[.72,1.6,.64],'fixed',spaces)
  }else if(kind==='newsBox'){
    rigs.hatch=moved(X,-state.hatch*.98,m.hatchPivot)
    contact('foot',[0,0,0],'fixed',.08)
    anchor('collection-hatch','hand',[0,.35,.24],'hatch',Z,Y)
    anchor('display-window','read',[0,.91,.24])
    surface('display',[0,.91,.239],[.40,.48])
    box('cabinet',[0,.77,0],[.54,1.38,.42])
    box('base.plate',[0,.025,0],[.32,.05,.27])
    box('stand',[0,.155,0],[.126,.21,.126])
    box('top.crown',[0,1.46,0],[.58,.07,.46])
    box('delivery-hatch',[0,.345,.232],[.39,.19,.024],'hatch')
    box('hatch.handle',[0,.36,.25],[.085,.018,.01],'hatch')
    box('hatch-swing',[0,.30,.39],[.49,.47,.40],'hatch',spaces)
    access(.67,.75)
  }else if(kind==='phoneBooth'){
    rigs.door=moved(Y,-state.door*1.15,m.doorPivot)
    four(.46,.43)
    anchor('door-handle','hand',[.37,1.03,.50],'door',X,Y)
    anchor('telephone','use',m.insidePhone,'fixed',Z,Y)
    anchor('threshold','entry',[0,.02,.50])
    box('booth',[0,1.195,0],[1.10,2.39,1.02])
    box('roof-drip',[0,2.245,.01],[1.10,.025,1.035])
    box('door',[0,1.155,.45],[.91,1.99,.10],'door')
    box('door-open-clearance',[.30,1.12,.82],[1.12,2.22,.88],'door',spaces)
    box('user-clearance',[0,1.08,.94],[1.16,2.16,1.18],'fixed',spaces)
    access(1.06,1.20)
    result.glassSlot='window'
  }else if(kind==='handPump'){
    const pivot=m.leverPivot
    const angle=.36+(state.stroke-.5)*.44
    rigs.lever=moved(X,angle,pivot)
    four(.19,.20)
    anchor('lever-grip','hand',[0,pivot[1],-m.leverLength],'lever',Z,Y)
    anchor('spout','outlet',m.spout,'fixed',[0,-.96,.28],Z)
    anchor('pump-head','mount',[0,1.56,0])
    anchor('pump-base','support',[0,.025,0])
    box('pump',[0,.79,0],[.41,1.56,.41])
    box('foot.plate',[0,.025,0],[.44,.05,.44])
    box('outlet',[0,1.15,.22],[.113,.16,.49])
    box('lever',[0,pivot[1],-.46],[.16,.14,.97],'lever')
    box('lever-sweep',[0,pivot[1],-.40],[.40,.72,.98],'lever',spaces)
    box('operator-clearance',[0,.92,.62],[.74,1.84,1.08],'fixed',spaces)
    access(.94,.82)
    result.strokeAngle=angle
  }else{
    throw new RangeError('Unknown street object '+kind)
  }
  return result
}
