import { X, Y, Z, hinge } from '../math.js'

// Rectangular and radial footprints in metres. The handle is given in the rest frame.
function prop(size,foot,handle,state) {
  return {family:'market',size,measures:{foot:foot.length===1?foot[0]:foot,handle},...(state?{state}:{})}
}
export const specs={
  umbrellaStand:prop([.34,.625,.34],[.132],[0,.58,.15]),
  spittoon:prop([.284,.18,.284],[.084],[0,.174,.137]),
  stationBell:prop([.26,.395,.26],[.123],[0,.31,0],{swing:0}),
  mailBag:prop([.48,.76,.39],[.12,.09],[0,.645,0]),
  awningCrank:prop([.19,1.58,.04],[0,0],[.15,.26,0],{lean:0}),
  displayRiser:prop([.41,.295,.41],[.124],[0,.278,.199]),
  flowerBasket:prop([.525,.43,.356],[.14,.085],[0,.42,0]),
  picnicBasket:prop([.52,.34,.36],[.16,.11],[0,.33,0],{lid:0}),
  croquetSet:prop([.48,.958,.31],[.193,.114],[0,.636,-.013]),
  hoopToy:prop([.71,.026,.71],[.346],[0,.009,.346]),
  saddleRack:prop([.57,1.003,.74],[.21,.295],[0,.985,.28]),
  strigilSet:prop([.243,.024,.344],[0,-.16],[0,.003,-.16]),
  oilFlask:prop([.116,.153,.104],[.028],[.049,.115,0]),
  bronzeBasin:prop([.512,.122,.41],[.103],[.249,.108,0]),
  bathSandals:prop([.278,.113,.282],[.078,.087],[.078,.106,.045]),
}
export function pose(plan,s,{anchor,contact,rigs,box,access,result,surface}) {
  const {kind,size:[x,y,z],measures:{foot,handle}}=plan
  const [a,b]=Array.isArray(foot)?foot:[foot]
  let body='fixed',grip='fixed'
  if (kind==='awningCrank') {
    body=grip='shaft'
    rigs.shaft=hinge(X,-s.lean*.32,[0,.02,0])
    anchor('hook','mount',[0,1.56,0],body,X,Y)
  }
  if (kind==='picnicBasket') {
    grip='lid'
    rigs.lid=hinge(X,-s.lid*1.72,[0,.24,-.18])
    box('lid',[0,.253,0],[x,.026,z],grip)
    anchor('hinge','joint',[0,.24,-.18],'fixed',X,Y)
  }
  if (kind==='stationBell') {
    rigs.clapper=hinge(Z,s.swing*.44,[0,.176,0])
    anchor('strike','joint',[0,.038,0],'clapper',X,Y)
  }
  if (kind==='displayRiser') surface('plate',[0,.295,0],[.28,.28])
  if (b===undefined) {
    for (const i of [-1,1]) {
      contact('x.'+i,[i*a,0,0],'fixed',.003)
      contact('z.'+i,[0,0,i*a],'fixed',.003)
    }
  } else if (kind==='strigilSet') {
    contact('ring',[0,0,b],'fixed',.003)
    for (const i of [-1,0,1]) {
      const t=i*.21,x=.085*(1-Math.cos(.4125)),z=.15+.08*Math.sin(.4125)
      contact('blade.'+i,[i*.026+x*Math.cos(t)+z*Math.sin(t),0,
        -.126+Math.sqrt(.034**2-(i*.026)**2)+z*Math.cos(t)-x*Math.sin(t)],'fixed',.003)
    }
  } else if (!a) contact('base',[0,0,b],'fixed',.003)
  else for (const i of [-1,1]) for (const j of [-1,1]) contact('foot.'+i+j,[i*a,0,j*b],'fixed',.005)
  anchor('grip','hand',handle,grip,X,Y)
  const h=kind==='picnicBasket'?.24:y
  box('body',[kind==='awningCrank'?.075:kind==='strigilSet'?.051:0,h/2,0],[x,h,z],body)
  access(.45,Math.max(.4,x))
  return result
}
