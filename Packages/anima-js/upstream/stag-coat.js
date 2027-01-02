import {BufferAttribute,Color,DoubleSide,Matrix4} from 'three'
import {MeshPhysicalNodeMaterial,PhysicalLightingModel} from 'three/webgpu'
import {
  Fn,If,atan,attribute,cameraViewMatrix,faceDirection,float,fwidth,mix as blend,normalMap,normalView,normalViewGeometry,
  parallaxDirection,positionGeometry,positionLocal,positionViewDirection,smoothstep,texture,uniform,uv,varying,vec2,vec3,vec4
} from 'three/tsl'
import {clamp,smooth} from './frame.js'
import {coatTiles} from './groom.js'
import {vec,bell,mix} from './stag-shape.js'
import {growHair,mottling,muscleMask,combTrunk,combCheek} from './stag-hair.js'
import {skull} from './stag-skeleton.js'
import {makeStagMotion} from './stag-motion.js'
import {settleCoat} from './stag-body.js'
import {blendFace,eyeRadius,glandDepth,glandLine,mouth,nosePad} from './stag-head.js'

const {abs,sin,cos,max,hypot,PI}=Math
const toFace=skull.clone().invert()
const tint=new Color()
const cream=0xd6b88a,umber=0x50372b,ink=0x100e10

// Forward scatter belongs to each sun, before fog and exposure. Use the
// smooth follicle normal here so a moving camera never resolves a rim
// around each bump in the normal map.
class CoatLighting extends PhysicalLightingModel {
  constructor(fringe,ear,film,cornea) {
    super(false,true)
    this.fringe=fringe
    this.ear=ear
    this.film=film
    this.cornea=cornea
  }
  direct(input,builder) {
    super.direct(input,builder)
    const {lightNode,lightDirection,lightColor,reflectedLight}=input
    if(!lightNode?.light?.isDirectionalLight)return
    const sun=lightNode.baseColorNode??lightColor
    const behind=smoothstep(.22,.88,lightDirection.dot(positionViewDirection).negate())
    const grazing=normalViewGeometry.dot(positionViewDirection).abs().clamp().oneMinus()
    const incidence=normalViewGeometry.dot(lightDirection)
    const wrap=smoothstep(-.76,.45,incidence).mul(.76).add(.24)
    const fibre=grazing.pow(3.6).mul(wrap).mul(this.fringe)
    // Let part of the beam reach the free ends in the body's shadow.
    // The thin pinna also transmits through its own far wall.
    const rim=blend(lightColor,sun,.57).mul(vec3(.51,.338,.195)).mul(fibre)
    const thin=smoothstep(-.09,.93,incidence.negate()).mul(this.ear)
    const pinna=sun.mul(vec3(.131,.036,.009)).mul(thin)
    reflectedLight.directDiffuse.addAssign(behind.mul(rim.add(pinna)))
  }
  indirectSpecular(builder) {
    super.indirectSpecular(builder)
    if(builder.material.envMap||builder.scene?.environment)return
    // With only sky and ground lights the wet lip would reflect black.
    // Use their irradiance for the thin film until a probe is supplied.
    const {irradiance,reflectedLight}=builder.context
    const edge=normalView.dot(positionViewDirection).abs().clamp().oneMinus()
    const water=edge.pow(4).mul(.092).add(.011).mul(this.film)
    reflectedLight.indirectSpecular.addAssign(irradiance.mul(water))
    // The cornea mirrors the sky above a wide, misty horizon. A narrow one
    // would rule a straight line across the whole eye. Normal incidence
    // is 2.5 percent, for a refractive index near 1.376.
    const up=cameraViewMatrix.mul(vec4(0,1,0,0)).xyz
    const height=positionViewDirection.negate().reflect(normalView).dot(up)
    const fresnel=edge.pow(5).mul(.975).add(.025)
    const sky=vec3(.69,.768,.84).mul(height.clamp().mul(.31).add(.76))
    const earth=vec3(.193,.153,.104).mul(height.negate().clamp().mul(.79).add(.21))
    const mirror=blend(earth,sky,smoothstep(-.62,1.04,height)).mul(fresnel).mul(this.cornea)
    reflectedLight.indirectSpecular.addAssign(irradiance.mul(mirror))
  }
}

// Project the colour behind the dome in its own moving tangent frame.
// The apparent depth is 2.7 mm at the centre, tapering to zero at the
// limbus. Only the eye needs the radial fibres and soft pupil edge.
function eyeColour(base,globe,footprint) {
  return Fn(builder=>{
    if(builder.material.isShadowPassMaterial)return vec3(1)
    // Evaluate derivatives before the branch, as for the coat normal.
    const view=parallaxDirection.xy.toVar(),pixel=footprint.toVar()
    const result=base.toVar()
    If(globe.greaterThan(.5),()=>{
      const xy=uv().sub(view.mul(uv().dot(uv()).oneMinus().clamp().mul(.142)))
      const r=xy.length(),pupil=xy.mul(vec2(19/10.7,19/3.4)).length()
      const halfWidth=pixel.mul(1.37).add(.151).min(.47)
      const open=smoothstep(halfWidth.oneMinus(),halfWidth.add(1),pupil)
      const a=atan(xy.y.mul(1.6),xy.x.add(.00001))
      const grain=a.mul(76).add(a.mul(21).sin().mul(2.4)).add(r.mul(8)).sin()
      const fleck=a.mul(29).sub(r.mul(5)).sin().mul(.031).add(grain.mul(.059))
      const colour=fleck.mul(smoothstep(.012,.065,pixel).oneMinus()).add(.69)
      const iris=blend(vec3(.054,.092,.211),vec3(1,.94,.87).mul(colour),open)
      result.assign(blend(iris,vec3(.094,.14,.223),smoothstep(.695,1.045,r)))
    })
    return result
  })()
}

// All three levels use the same material graph and the same two pairs of
// small, mip-filtered tiles. Pigment and normal strength both die away at
// the corneal edge. The wet mask is in bind space, so it travels with the lip.
export function stagMaterial() {
  // The cut hair tips can be seen from behind in the rear quarter shot.
  const mat=new MeshPhysicalNodeMaterial({vertexColors:true,side:DoubleSide,name:'Stag coat'})
  const hair=coatTiles('guard',mat),bone=coatTiles('antler',mat)
  const field=attribute('coat','vec4'),wet=uniform(0),fall=uniform(vec())
  const lock=attribute('tuft','vec4'),fibre=texture(hair.map),down=texture(hair.normal)
  // Solid skin stores scatter and transmission in the unused strip
  // coordinates. Free hair has constant grain and no mineral pigment,
  // leaving the last two coat channels for the same pair of values.
  const free=lock.z.greaterThan(0)
  const optics=free.select(field.zw,lock.xy)
  const surface=free.select(vec2(.94,0),field.zw)
  const grain=surface.x,mineral=smoothstep(.55,.99,surface.y)
  const fringe=optics.x.mul(free.select(lock.y.mul(.79).add(.24),float(.245)))
  const ear=optics.y.mul(free.select(float(.87),down.a))
  // Skin first, then let the free lengths hang as the throat turns
  // through the drink. The fourth channel is zero at every follicle.
  mat.positionNode=positionLocal.add(fall.mul(lock.w))
  // The depth pass does not use opacityNode. Collapse each free strip
  // to zero area there so it still receives the shadows of the skinned
  // body, ears and rack without stamping opaque wedges on its neighbours.
  mat.castShadowPositionNode=free.select(vec3(0),positionLocal)
  // In thick fur some light reaches shaded fibres through their lit
  // neighbours. Keep the roots darker than the free ends under the jaw.
  // The deep throat coat also receives light scattered across the
  // shadow of the jaw. Carry this weight with the unposed surface.
  const throat=varying(smoothstep(.531,.77,positionGeometry.x)
    .mul(smoothstep(.975,1.085,positionGeometry.x).oneMinus())
    .mul(smoothstep(.696,.933,positionGeometry.y))
    .mul(smoothstep(1.49,1.688,positionGeometry.y).oneMinus()))
  const fill=smoothstep(.35,.91,optics.x).mul(free.select(lock.y.mul(.245).add(.132),float(.143)))
    .add(throat.mul(smoothstep(.35,.73,optics.x)).mul(.461))
  mat.receivedShadowNode=Fn(([visibility])=>blend(visibility,float(1),fill))
  const margin=lock.x.sub(.5).abs().mul(.89)
  const tips=smoothstep(.15,1,lock.y).mul(.79)
  const roots=smoothstep(0,.27,lock.y).oneMinus().mul(.48)
  mat.opacityNode=blend(float(1),fibre.a.mul(1.12).add(.63).sub(margin).sub(tips).sub(roots),lock.z)
  mat.alphaTest=.411
  mat.alphaToCoverage=true
  // Fade micro-contrast when a pixel covers several fibres. The pigment
  // and normal maps are mipmapped as well, including on grazing surfaces.
  const footprint=fwidth(uv()).length()
  const damp=wet.mul(field.g),amount=grain.mul(smoothstep(.011,.049,footprint).mul(-.63).add(1))
  const hard=texture(bone.map),ridges=texture(bone.normal)
  // Hooves share the mineral tile, but retain their own smoother finish.
  const rack=mineral.mul(smoothstep(.57,.74,field.r))
  // Half scale selects the pad in the spare channels of the antler
  // pair. Its pebble relief is independent of moisture and roughness.
  // Only the eyeball is this smooth.
  const cornea=smoothstep(.116,.13,field.r).oneMinus()
  const mirror=smoothstep(.133,.194,field.r).oneMinus()
  const pad=surface.y.mul(2).sub(1).abs().oneMinus()
  // The red channel is the height of each island of nasal skin. Its
  // crown reflects the sky, the channels keep a rougher, darker film.
  const crown=smoothstep(.727,.862,hard.r)
  const exposed=pad.mul(smoothstep(.74,.97,field.r).oneMinus())
  const film=exposed.mul(crown.mul(.39).add(.073).add(damp.mul(.63)))
  mat.setupLightingModel=()=>new CoatLighting(fringe,ear,film,mirror)
  const pigment=blend(blend(fibre.rgb,hard.ggg,mineral),hard.rrr,pad)
  const relief=blend(blend(down.rgb,ridges.rgb,mineral),
    vec3(hard.a,ridges.a,1),pad)
  const base=blend(vec3(1),pigment.mul(255/211),amount).mul(damp.mul(-.689).add(1))
  mat.colorNode=eyeColour(base,cornea,footprint)
  // A guard hair keeps its follicle normal when seen from the reverse
  // side. Undo the usual back-face flip on the two-sided strips.
  // Keep a small positive angle to the eye. A normal that points away
  // leaves the sheen term without a denominator and the pixel black.
  const scale=blend(damp.mul(-.23).add(.48).add(rack.mul(.23)),float(.93),pad)
  const bent=normalMap(relief,vec2(amount.mul(scale))).mul(faceDirection)
  mat.normalNode=bent.add(positionViewDirection.mul(float(.045).sub(bent.dot(positionViewDirection)).max(0))).normalize()
  const pores=exposed.mul(float(.163).sub(crown.mul(.256)))
  mat.roughnessNode=blend(field.r,float(.26),damp).add(pores).clamp(.08,1)
  mat.sheenNode=vec3(.078,.059,.041).mul(mineral.oneMinus()).mul(pad.oneMinus()).mul(grain).mul(damp.oneMinus())
  mat.sheenRoughnessNode=float(.72)
  // No highlight escapes from inside the nose, and little from the
  // dark lid margin, which would outline the eye in white.
  const specular=smoothstep(.9,.985,field.r).oneMinus().mul(mirror.mul(-.375).add(1))
  mat.specularIntensityNode=free.select(float(1),specular.mul(blend(float(1),crown.mul(.55).add(.24),pad))
    .mul(rack.mul(-.68).add(1)))
  return {mat,wet,fall}
}

function trunk(c,p,n,region,level) {
  const {x,y,z}=p,l=abs(z)
  const patches=mottling(p,5.1),down=mottling(p,13.7),tufts=mottling(p,44.3)
  const ventral=smooth(.849,.652,y)*smooth(.195,.072,l)
  const dark=smooth(.974,1.24,y)*(.53+.47*smooth(.14,.021,l))
  const spine=smooth(1.085,1.212,y)*smooth(.065,.007,l+.012*down+.012*tufts)
  // Use one field across the sewn root of the neck. The dark lower
  // mane runs back over the point of the shoulder in uneven tongues.
  const sweep=x+.31*(y-.95)+.024*sin(39*y+18*z)+.011*cos(67*z+16*x)
  const cape=smooth(.083,.661,sweep+.041*patches+.029*down)
  const breast=smooth(.361,.735,x-.25*(y-1))*smooth(.231,.057,l)
  const haunch=bell((x+.514)/.232,(y-.924)/.298)
  c.set(0x805939).lerp(tint.set(0x7b6b5b),clamp(.414+.395*patches+.16*down+.17*haunch))
    .lerp(tint.set(0x47372c),dark*.83)
    .lerp(tint.set(0xb78e60),.32*bell((x+.097)/.343,(y-.784)/.112))
    .lerp(tint.set(0xcbb594),.845*ventral)
    .lerp(tint.set(0x47372d),cape)
    .lerp(tint.set(0x271f1a),breast*.91)
  const blade=x-.456+.64*(y-.941)
  const flank=x+.236+.39*(y-.937)+.019*down
  const hide=1-.23*bell((blade+.143)/.056,(y-1.026)/.161)+.16*bell(blade/.082,(y-1.078)/.136)
    -.24*bell((x+.236)/.058,(y-.884)/.152)+.118*bell((x+.479)/.136,(y-.86)/.204)
  const mantle=1-.113*bell((blade+.143)/.091,(y-1.026)/.161)+.12*bell(blade/.108,(y-1.078)/.136)
    -.098*bell(flank/.119,(y-.884)/.152)+.096*bell((x+.479)/.152,(y-.86)/.204)
  // Guard hairs sample all three corners of the parent face. Leave
  // room for the longest face above the lower leg and its free tips.
  c.multiplyScalar(mix(hide,mantle,muscleMask(p)*smooth(.736,.815,y)))
  c.lerp(tint.set(0x685441),.64*smooth(1.154,1.598,y)*smooth(.025,.096,l)*cape)
    .lerp(tint.set(0x31271e),.57*smooth(.121,.014,l)*cape)
    .lerp(tint.set(0x2d251f),spine*(.77+.16*patches))
  if(region!=='tail'){
    const leg=smooth(.85,.519,y)*smooth(.163,.342,abs(x))*smooth(.644,.424,x)
    const inner=smooth(.121,.065,l)
    c.lerp(tint.set(0xa28661),leg*(.29+.71*inner))
      .lerp(tint.set(0x513a2c),smooth(.719,.258,y)*(.95-.63*inner))
      .lerp(tint.set(0x372b24),smooth(.537,.138,y)*(.27+.67*smooth(-.41,.7,n.x)))
      .lerp(tint.set(0x251c19),smooth(.134,.049,y))
    // At a distance the edge may fall inside a single broad hip face.
    // Filter the border over the local spacing of the skin rings.
    const filter=level*level*.045
    const edge=x+.765+(.016*down+.009*tufts)*(1-.32*level)-.05*(y-1)
    const patch=hypot(edge/.237,(y-.989)/.282,l/(.219+.064*(y-.894)))
    c.lerp(tint.set(0x32271f),.917*smooth(1.364+filter,1.094-filter,patch))
      .lerp(tint.set(0xb99c72),smooth(1.137+filter,.931-filter,patch))
      .lerp(tint.set(0xc8ae87),.74*inner*smooth(-.514,-.68,x)*smooth(1.057,.86,y))
      .multiplyScalar(1-(.63*bell(l/.031,(y-.899)/.103)+.49*bell(l/.064,(y-1.071)/.11))*smooth(-.549,-.685,x))
  }
  if(region==='tail')c.set(0xa38862).lerp(tint.set(0x75543b),.73*smooth(1.048,1.173,y))
    .lerp(tint.set(0xcbb28c),.78*smooth(.014,.048,l)+.19*smooth(1.07,.999,y))
  const splash=smooth(.458,.116,y+.137*down+.113*tufts)
  const mud=smooth(.857,.686,y)*smooth(.212,.088,l)*smooth(-.423,.475,down+.63*tufts)
    *(.659+.341*smooth(.545,.669,y))
  c.lerp(tint.set(0x43382c),clamp(.81*mud+.72*splash))
    .multiplyScalar((1+.211*patches+.182*down+.153*tufts)*(1-.41*splash-.29*mud))
  return clamp(splash+.72*mud)
}

function mask(c,p,wing) {
  const {x,y,z}=p,l=abs(z)
  const eye=eyeRadius(p)
  const groove=y-glandLine(x)
  const pit=glandDepth(x)*(.73*bell(groove/.00128,0)+.27*bell(groove/.0051,0))
  const lip=mouth(x),chin=smooth(-.035,-.091,y)*smooth(.138,.329,x)
  const down=y+.016*mottling(p,43)+.008*mottling(p,94)+.19*l
  const white=bell((x-.349)/.051,(y+.032)/.019)
  const rim=bell((eye-1.385+.132*mottling(p,94)+.076*sin(152*x+81*y))/.455,0)
  const lips=bell((abs(y-lip)-.009)/.0071,(x-.346)/.061)
  const sweep=bell((x-.207)/.109,(y+.022+.192*(x-.15))/.016)
  const nose=max(wing,nosePad(p,.0037*mottling(p,210)))
  const seal=smooth(.006,.001,abs(y-lip))*smooth(.254,.289,x)
  c.set(0x654e3b).lerp(tint.set(0x3c3029),.77*smooth(.068,.01,l)*smooth(-.03,.024,y))
    .lerp(tint.set(0x302620),.67*bell((x-.082)/.083,l/.057)*smooth(.038,.082,y))
    .lerp(tint.set(0x967b5f),.78*bell((x-.092)/.061,(y+.08)/.05))
    .lerp(tint.set(0xb49b77),.48*sweep)
    .lerp(tint.set(0x43332a),.61*bell((x-.247)/.057,(y-.004)/.018))
    .lerp(tint.set(0x988264),.71*bell((x-.294)/.069,l/.035)*smooth(.025,.051,y))
    .lerp(tint.set(cream),.52*white+.77*chin)
    .lerp(tint.set(0x96795a),.374*smooth(2.67,1.23,eye))
    .lerp(tint.set(0xe2d2b5),.2115*rim*(.48+.52*smooth(.184,.164,x)))
    .lerp(tint.set(0x201916),.9*smooth(1.17,.83,eye+.46*smooth(.136,.119,x)+.05*mottling(p,120)))
    .lerp(tint.set(0x281a14),.88*pit)
    .lerp(tint.set(0x392b24),smooth(.337,.408,x)*.43)
    .lerp(tint.set(0xdac6a6),.83*smooth(-.041,-.083,down)*smooth(.207,.365,x))
    .lerp(tint.set(0xdec197),.41*bell((x-.389)/.04,(y+.026)/.019))
    .lerp(tint.set(0xf0dfc2),.82*lips)
    .lerp(tint.set(0x87664d),.28*smooth(lip,lip-.012,y)*smooth(.017,.052,l)*smooth(.19,.328,x))
    .lerp(tint.set(0x2c2524),nose)
    .lerp(tint.set(0x161316),nose*smooth(.005,-.032,y))
    .multiplyScalar(1-.48*nose*bell(l/.0047,(y+.023)/.018))
    .lerp(tint.set(0x180f10),seal)
  return nose
}

// A chart follows the growth direction of each tract. The two sides
// meet at the spine and keel. The antler chart is measured along a beam.
function paint(g,geo) {
  const {position,normal}=geo.attributes,count=position.count
  const color=new BufferAttribute(new Uint16Array(count*4),4,true)
  const coat=new BufferAttribute(new Uint8Array(count*4),4,true)
  const tuft=new BufferAttribute(new Uint8Array(count*4),4,true)
  const uv=new BufferAttribute(new Float32Array(count*2),2)
  const c=new Color(),under=new Color(),side=new Color(),p=vec(),n=vec(),q=vec()
  const areas=new Array(count)
  let region=0
  for(let i=0;i<count;i++){
    while(region+1<g.regions.length&&i>=g.regions[region+1].start)region++
    const part=areas[i]=g.regions[region].name
    p.fromBufferAttribute(position,i)
    n.fromBufferAttribute(normal,i)
    q.copy(p).applyMatrix4(toFace)
    const {x,y,z}=p
    let u=x*5+1.6*y,v=5.1*y-1.62*x+.076*sin(x*11+y*3)
    let rough=.818-.051*n.y,wet=0,grain=1,bone=0,scatter=0,thin=0,shoulder=0
    switch(part){
      case 'body':case 'neck':case 'leg':case 'tail': {
        const mud=trunk(c,p,n,part,g.level)
        // Carry the flank colour over the fold behind the foreleg.
        // Sample both slopes in the same cross section, before the
        // individual guard hairs inherit the colour of the skin.
        const centre=.267-.13*(y-1)
        shoulder=smooth(.148,.044,abs(x-centre))*smooth(.788,.923,y)
          *smooth(1.233,1.107,y)*smooth(.096,.164,abs(z))
        if(shoulder){
          q.set(centre-.094,y,.185*Math.sign(z))
          trunk(under,q,n,part,g.level)
          q.set(centre+.094,y,.22*Math.sign(z))
          trunk(side,q,n,part,g.level)
          const across=clamp(.5+(x-centre-.42*(abs(z)-.2))/.205)
          c.lerp(under.lerp(side,across),.98*shoulder)
        }
        const crest=smooth(.98,1.235,y)
        const mane=part==='neck'?smooth(.516,.785,x):0
        const rump=smooth(-.494,-.689,x)*smooth(.607,.954,y)
        scatter=clamp(.035+.86*crest+.76*mane+.78*rump)*(1-.68*mud)
        rough=mix(rough,.449,mud)
        grain=1-.434*bell((x-.273)/.091,(y-.728)/.123)-.249*mud
        // Rotate the chart gradually across the shoulder and the sockets.
        // A whole-tile jump would form a bald stripe when mip filtering.
        const collar=smooth(.237,.618,x+.19*(y-.923)),w=abs(z)+.014
        u=mix(4.44*x+1.416*y,3.37+3.12*(y-.91)+1.55*(x-.46),collar)
        v=mix(4.85+1.23*Math.atan2(.82*(y-.959),w)-1.09*x,
          4.49+1.25*Math.atan2(.526+.46*(y-.94)-x,w+.018),collar)
        const f=smooth(.928,.642,y)*smooth(.148,.28,abs(x))*smooth(.609,.445,x)
        const cx=x>0?.375:-.448
        const around=mix(cx-x,g.cannon[i]??cx-x,smooth(.646,.486,y))
        u=mix(u,4.44*cx+1.113+(y-.8)*6.25,f)
        v=mix(v,3.948-1.09*cx+around*6.49,f)+.046*mottling(p,12)+.017*mottling(p,24)
        // Continue round each haunch. Measure across the fold as well
        // as away from the keel so that the chart stays open at the hip.
        const rear=smooth(-.449,-.622,x)*smooth(.557,.696,y)
        u=mix(u,-1.593+5.25*(y-.964)-.94*(abs(z)-.101)+1.4*(x+.723),rear)
        v=mix(v,6.51-6.36*(abs(z)-.085)-5.2*(x+.688)*smooth(.047,.154,abs(z))
          -.33*(y-1)+.056*mottling(p,14),rear)
        if(part==='tail'){u=5.28*y+1.21*x;v=z*9.3-1.12*x}
        break
      }
      case 'face':case 'pedicle':case 'lid':case 'wing':case 'nostril': {
        const inner=part==='nostril',wing=part==='wing'
        const depth=g.alar[i]??1
        const bare=inner?1:mask(c,q,wing?smooth(-.036,.227,depth):0)
        const nape=g.nape[i]??0
        if(nape){
          // The pigment of the neck runs up over the jaw in soft tongues.
          trunk(under,p,n,'neck',g.level)
          const throat=smooth(-.045,-.141,q.y)*smooth(.16,.047,q.x)
          c.lerp(under,smooth(.02,.83,nape*(1+.47*throat)+.13*mottling(p,19)+.07*mottling(p,47)))
          areas[i]=nape>.46?'nape':'cheek'
        }
        // A little light reaches the lower wall under the overhanging
        // rim. The distant wall spans the lip and recess in one row.
        if(inner){
          const shade=depth+.086*smooth(-.004,.012,q.y)
          c.set(0x392d29).lerp(tint.set(0x0d0809),smooth(.54,g.count(.91,.97,1),shade))
        }
        scatter=mix((.122+.27*smooth(.031,.107,q.y))*(1-bare),.72,nape)
        // Wrap the pores around both wings without a pole at the tip.
        const pad=smooth(.377,.416,q.x)
        u=mix(8.24*q.x,3.41+10*(q.x-.39)-15.3*q.y,pad)
        v=mix(-.886*Math.atan2(abs(q.z),q.y+.02)+.054*sin(q.x*41+z*28),
          -18.3*abs(q.z)*(1+8.7*(.422-q.x))+.043*sin(z*63+q.y*36),pad)
        if(part==='pedicle'){
          // Start in the chart of the forehead and turn up the stalk.
          const up=smooth(.05,.1,q.y)
          u=mix(u,8.24*q.y,up)
          v=mix(v,8.24*q.x+abs(q.z)*2-.95,up)
          c.lerp(tint.set(umber),.54*up)
        }
        const wick=.011*mottling(q,84)+.007*mottling(q,174)
        const lower=smooth(-.001,-.017,q.y+.29*wick)
        rough=inner?mix(.653,1,smooth(.45,.81,depth)):mix(.762,mix(.526,.237,lower),bare)
        const film=lower*smooth(.001,.009,abs(q.y-mouth(q.x)))
        const chin=smooth(-.043,-.069,q.y)
        wet=inner?0:smooth(.274,.384,q.x+wick)*mix(smooth(.042,-.018,q.y+wick)*(.76-.29*chin),.37*film,bare)
        bone=.5*bare
        grain=inner?.36*smooth(.83,.47,depth):1-.044*bare
        // The fine down on the mobile fold runs out at the wet edge.
        if(part==='lid')grain=.47+.53*smooth(.637,1.16,eyeRadius(q))
        break
      }
      case 'ear':case 'earInside': {
        const [along,front,across]=g.ear[i]??[0,0,0]
        const soft=smooth(.04,.44,front)
        c.set(0x574436).lerp(tint.set(0xa78f74),soft)
          .lerp(tint.set(0x221916),smooth(.68,.079,along)*.97)
          .lerp(tint.set(0x3f2a22),.78*bell(across/.51,(along-.42)/.24)*soft)
          .lerp(tint.set(0xe0cba6),.54*bell((abs(across)-.66)/.26,(along-.61)/.36)*soft)
          .lerp(tint.set(0x281f1c),smooth(.829,.984,abs(across))*.94)
          .lerp(tint.set(0x2d211b),smooth(.81,.985,along)*.91)
        scatter=.53+.43*smooth(.48,.91,abs(across))
        // The root and rolled margins are thick. The concave sheet
        // thins toward the tip between the ridges of the cartilage.
        thin=smooth(.198,.573,along)*smooth(.993,.826,along)*smooth(.98,.61,abs(across))
        thin*=clamp(.895-.309*bell((across+.24)/.208,(along-.451)/.203)+.128*mottling(p,43))
        u=.043+along*.91
        v=.5+across*.41+.046*sin(along*6.2)
        break
      }
      case 'tine':case 'beam':case 'burr':case 'pearl': {
        const [t,a,,relief,origin=0,web=0]=g.antler[i]??[0,0,0,0],main=part==='beam'
        const stain=mottling(p,9),chalk=mottling(p,38)
        const wear=smooth(main?.843:.713,.984,t+.021*sin(3*a+7*t)+.041*chalk)
        const ridge=.5+.5*cos(6*a+.65*sin(11*t)+.53*sin(3*a))
        const grey=clamp(.19+.49*stain+.23*chalk+.28*t+.16*ridge)
        c.set(part==='pearl'?0x59483a:part==='burr'?0x37291f:0x37251c)
          .lerp(tint.set(0x81796a),grey*.69)
          .multiplyScalar(clamp(.76+ridge*.34+3.46*relief+.24*chalk,.29,1.58))
          .lerp(tint.set(0xa2947e),.39*smooth(.4,.884,t+.12*stain))
          .lerp(tint.set(0xe0d5bb),wear)
        if(g.antler[i]){
          // Keep the angular coordinate stable as a beam tapers. A
          // radius-dependent chart pulls long grooves across the fork.
          u=2.56*origin+t*(main?2.56:.87)+.016*sin(2*a)
          v=abs(PI-a)*(main?.246:.162)+.031*sin(4*a+6*t)+.016*cos(8*t-a)
        }else{u=x*15+y*6;v=z*14+y*9}
        rough=.934-.104*wear+.031*chalk
        // The beam and tine meet at different angles. Let the grooves
        // fade into the smooth web instead of crossing it sideways.
        grain=(1-.81*wear)*(1-.73*web)
        bone=1
        break
      }
      case 'hoof':
        c.set(0x312824).lerp(tint.set(0x655541),smooth(.01,.062,y))
        rough=.479
        u=y*9;v=(x+z)*11;bone=1;grain=.39
        break
      case 'whisker':
        c.set(i%7?0x57463c:0x9d8265)
        grain=0
        break
      case 'rim':case 'waterline':case 'lash':case 'glint':case 'iris':case 'pupil':case 'sclera': {
        c.set(part==='glint'?0xbac7cd:part==='waterline'?0x211515:
          part==='lash'||part==='rim'?ink:0x301e13)
        rough=part==='lash'?.69:part==='rim'?.95:part==='waterline'?.154:part==='glint'?.186:.108
        grain=0
        u=q.x*11;v=q.y*11
        break
      }
      default:throw new Error('Unpainted region '+part)
    }
    const variation=.072*sin(54*x+37*y+.8*sin(41*z))+.047*cos(91*z+29*x-64*y)+.058*sin(438*x+274*y+23*z)
    c.multiplyScalar(1+grain*variation*(1-.94*shoulder))
    color.setXYZW(i,clamp(c.r),clamp(c.g),clamp(c.b),1)
    uv.setXY(i,u+.038*sin(5*v),v+.026*cos(3*u+v))
    coat.setXYZW(i,rough,wet,grain,bone)
    tuft.setXY(i,scatter,thin)
  }
  // The foot of each boss takes the stain and normal of the beam it
  // grew from. Leave a small worn crown on the outward-facing end.
  for(const [anchor,first,tip] of g.pearls){
    under.fromBufferAttribute(color,anchor)
    q.fromBufferAttribute(normal,anchor)
    for(let i=first;i<=tip;i++){
      const raised=i===tip?1:(i-first)%2&&tip-first>6?.55:0
      c.fromBufferAttribute(color,i).lerp(under,.88-.48*raised)
      color.setXYZ(i,c.r,c.g,c.b)
      n.fromBufferAttribute(normal,i).lerp(q,.39-.25*raised).normalize()
      normal.setXYZ(i,n.x,n.y,n.z)
    }
  }
  geo.setAttribute('color',color).setAttribute('uv',uv).setAttribute('coat',coat).setAttribute('tuft',tuft)
  return areas
}

// The throat lies folded into the neck in bind space. Take its normals
// from the raised pose, where the fold is open, and turn them back.
function unfold(g,geo) {
  const {skin}=makeStagMotion()(4.8),{position,normal,skinIndex,skinWeight}=geo.attributes
  const posed=geo.clone(),at=posed.attributes.position,bone=new Matrix4(),p=vec(),sum=vec()
  const blend=new Float32Array(16),open=new Map()
  function matrix(i) {
    blend.fill(0)
    for(let k=0;k<4;k++){
      const w=skinWeight.getComponent(i,k),e=skin[skinIndex.getComponent(i,k)].elements
      if(w)for(let j=0;j<16;j++)blend[j]+=w*e[j]
    }
    return bone.fromArray(blend)
  }
  for(let i=0;i<at.count;i++){
    p.fromBufferAttribute(position,i).applyMatrix4(matrix(i))
    at.setXYZ(i,p.x,p.y,p.z)
  }
  posed.computeVertexNormals()
  for(const key in g.nape)open.set(+key,g.nape[key])
  for(const i of g.collar)open.set(i,1)
  for(const [i,f] of open){
    sum.fromBufferAttribute(posed.attributes.normal,i).transformDirection(matrix(i).invert())
    p.fromBufferAttribute(normal,i).lerp(sum,smooth(0,.12,f)).normalize()
    normal.setXYZ(i,p.x,p.y,p.z)
  }
  posed.dispose()
  return skin
}

export function coatStag(g) {
  const geo=g.finish(g.guide)
  const raised=unfold(g,geo)
  const regions=paint(g,geo)
  blendFace(g,geo)
  combCheek(geo,regions,g,g.count(160,60,25))
  combTrunk(geo,regions,g.count(17,8,3))
  growHair(geo,regions,g,raised)
  settleCoat(g,geo)
  return geo
}
