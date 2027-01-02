import {Vector3, Color} from 'three'
import {stemRings,bankHeight} from './trunk-flare.js'
import {clamp01 as clamp,tau} from './branching.js'
import {rootCollar} from './root-collar.js'

const V=Vector3
// The same chart resolves finer, shallower fissures as a limb tapers.
// Only wood as thick as the bole itself carries the full plates.
export const grainScale=radius=>1+1.8*Math.max(0,1-radius/.45)**2

// Keep the fold of the vertical chart off the exposed root shoulders.
export const barkRate=128,barkOrigin=1.18
export function barkSpan(skin){
  return 496-barkRate*(barkOrigin+(skin==='diamonds'?1.66:.12))
}
export function chartHeight(y,skin){
  const top=496/barkRate-barkOrigin
  if(y<-barkOrigin)return -barkOrigin+(-barkOrigin-y)%barkOrigin
  if(y<=top)return y
  // The foot of a silver birch must never repeat at the top of the tree.
  const span=barkSpan(skin)/barkRate
  return top-span+Math.abs((y-top)%(2*span)-span)
}
function hash(x,y){
  let a=Math.imul(x,131071)^Math.imul(y,16777619)
  a=Math.imul(a^(a>>>16),0x45d9f3b)
  return ((a^(a>>>16))>>>0)/4294967296
}
function noise(x,y){
  const i=Math.floor(x),j=Math.floor(y),a=x-i,b=y-j
  const u=a*a*(3-2*a),v=b*b*(3-2*b)
  return (hash(i,j)*(1-u)+hash(i+1,j)*u)*(1-v)+(hash(i,j+1)*(1-u)+hash(i+1,j+1)*u)*v
}

// A layer of stretched growth centres. Competing edges form junctions
// where three plates meet. Tilting each plate lifts one lip above its
// neighbour. Return the distance to the seam in units of cell width.
function plates(x,y,out){
  let first=Infinity,second=Infinity,lip=0
  for(let i=Math.floor(x)-1;i<=Math.floor(x)+1;i++){
    for(let j=Math.floor(y)-1;j<=Math.floor(y)+1;j++){
      const dx=x-i-.1-.8*hash(i,j),dy=y-j-.1-.8*hash(j+31,i)
      const d=dx*dx+dy*dy
      if(d<first){
        second=first;first=d
        lip=dy*.38+hash(i+79,j)*.4
      }else if(d<second)second=d
    }
  }
  out.lip=lip
  return Math.sqrt(second)-Math.sqrt(first)
}

// A longitudinal split follows the bisector between two cork ridges.
// Measure the opening in metres normal to the split, not in cell units.
// The cells are twelve times as tall as wide, so their ends close in
// long forks and the ridges between them join and part up the stem.
const cork={distance:0,plate:0,joint:0,vertical:0,p:0}
function corkRidge(u,v,wide,tall){
  const X=wide*u,Y=tall*v,i=Math.floor(X),j=Math.floor(Y)
  let near=Infinity,next=Infinity,p=0,q=0,r=0,s=0,plate=0,joint=0
  for(let m=i-1;m<=i+1;m++)for(let n=j-1;n<=j+1;n++){
    const dx=X-m-.1-.8*hash(m,n),dy=Y-n-.04-.92*hash(n+31,m)
    const d=dx*dx+dy*dy
    if(d<near){
      next=near;r=p;s=q;joint=plate
      near=d;p=dx;q=dy;plate=hash(m-173,n+67)
    }else if(d<next){
      next=d;r=dx;s=dy;joint=hash(m-173,n+67)
    }
  }
  const along=Math.abs((p-r)*wide),across=Math.abs((q-s)*tall)
  cork.distance=(next-near)*.5/Math.sqrt(along*along+across*across)
  cork.vertical=along/(along+across)
  cork.plate=plate;cork.joint=joint;cork.p=p
}

// The tint of a fissure depends on its depth alone. The near material
// evaluates the same ramp again on the finer relief.
export const corkRamp={low:-.0085,high:-.0008,tint:[.47,.30,.225]}

function oakCork(f,x,y,a,b,fine,c){
  const age=f.stem.cork
  const zone=noise(x*1.65,y*.93)
  const drift=noise(x*5.1,y*2.15)
  const weather=noise(x*9+23,y*2.6)
  const chip=noise(x*61,y*33)
  const torn=noise(x*28,y*15)
  const crumb=noise(210*x,150*y)
  // Scales break out of the exposed lips, about a centimetre apart.
  const nick=clamp(4.4*noise(37*x+9,64*y+.8*chip)-2.55)
  const u=x+.15*(zone-.5)+.043*(drift-.5)+.017*(b-.5)+.010*(torn-.5)+.0065*(chip-.5)+.0038*(fine-.5)
  const v=y+.21*(noise(x*2.3+7,y*.7)-.5)+.02*(b-.5)
  corkRidge(u,v,22,1.7)
  const {distance,plate,joint,vertical,p}=cork
  // Where one ridge ends above another the seam runs level. Most of
  // these have grown together, so the ridge carries on without a break.
  // A few neighbours have fused sideways too and make a broad plate.
  const seam=hash(Math.floor((plate+joint)*65536),71)
  const gate=seam<.13?0:Math.max(clamp(3.2*vertical-1.75),seam>.7?.85:0)
  // Half the width of the opening. Old splits gape, others stay shut.
  const opening=clamp(1.75*weather+.45*(plate+joint)-.72)
  const half=(.0021+.0058*opening)*(.5+.5*vertical)-.0085*(1-gate)+
    .0036*(torn-.5)+.0042*(chip-.5)+.0017*(crumb-.5)+.0032*nick
  const cleft=clamp((half+.0012-distance)/(.0022+.42*Math.max(0,half)))
  // Growth layers of the cork show as ledges in the steep sides.
  const wall=Math.min(1,cleft+.09*Math.sin(17*cleft+5*torn)*(1-cleft))
  const depth=wall*(.0105+.0145*opening)*(.74+.26*vertical)
  // A younger generation splits the wide ridges part way up.
  let inner=clamp(5*noise(8*u+5,3.1*v)-1.9)*(.004+.005*weather)
  if(inner){
    corkRidge(u+.31,v+.017*(torn-.5),47,2.9)
    inner*=clamp((.0013+.0017*weather+.0019*(chip-.5)+.0011*(crumb-.5)-cork.distance)/.0021)*
      clamp(3*cork.vertical-1.7)
  }
  // Cross checks tear in from one side of a ridge and run out in the
  // cork. They lean with the strain, so few are level and few get across.
  // The spacing is fixed along each ridge. If it drifted with the height
  // the row count would race and pack the checks into a fine grid.
  const key=Math.floor(plate*32768),rare=hash(key,5),pitch=.052+.15*rare
  let check=0,ledge=0
  if(hash(key,13)>.13){
    const phase=8.8*plate,wander=.017*(torn-.5)+.011*(chip-.5)+.0042*(fine-.5)+.0016*(crumb-.5)
    const row=Math.floor(y/pitch+phase)
    for(let k=row-1;k<=row+1;k++){
      if(hash(k,key)<.26)continue
      const size=hash(k+17,key),lean=2*hash(k+29,key)-1,across=size>.87
      const side=hash(k+43,key)<.5?-1:1
      const left=(across?1.7:.2+.62*size)-(.5-side*p)
      if(left<=0)continue
      const at=(k+.08+.84*hash(k+59,key)-phase)*pitch
      const gap=y-at-(lean+.34*Math.sign(lean))*p*.043+wander
      const taper=Math.min(1,2.9*left),edge=Math.abs(gap)
      const width=.0004+taper*(.0009+.0021*size)+.0026*(chip-.5)*taper
      check=Math.max(check,clamp((width-edge)/.0017+.3)*taper*(across?.0115:.0034+.0052*size))
      // The free lip beside a tear has dried out and lifted a little.
      if(edge<.019)ledge+=taper*(gap>0?.0011:-.0005)*(1-edge/.019)
    }
  }
  const cut=Math.max(depth,inner,check)
  // Sheets of cork flake off the worn face in low terraces and leave
  // a crumbling, finely split surface between the open fissures.
  const sheet=noise(39*x+.9*torn,14*y)+.45*noise(118*x,37*y)+.12*crumb
  const level=4.3*sheet,step=Math.floor(level),rim=clamp(1-(level-step)*5.5)
  const strand=noise(163*x+1.7*torn,19*y),slit=clamp(1-9*Math.abs(strand-.5))*clamp(3*torn-.9)
  // The ridges are domed. Their shoulders wear round and crumble, and
  // here and there a scale has dropped off beside the fissure.
  const inside=distance-Math.max(0,half),body=clamp(inside*85)
  const shoulder=clamp(1-inside/(.0075+.013*drift))**2*gate
  const bite=nick*clamp(1.4-inside*74)*(.35+.65*gate)
  const swell=noise(3*x+31*plate,5.5*y+9*plate)
  const face=.0011+.0026*body*(plate-.5)+.0027*(swell-.5)+.0048*body*p*(rare-.5)+ledge+
    .00135*(step-2.5)-.0011*rim+.0015*(crumb-.5)+.0013*(fine-.5)-.0012*slit-.0058*shoulder-.0036*bite
  const h=Math.max(-.0245,face-cut)*Math.min(1,(f.relief??.016)/.032)*(.21+.79*age)
  const {low,high,tint}=corkRamp,exposed=clamp((h-low)/(high-low))
  const tone=.95+.15*body*(plate-.5)+.16*(swell-.5)+.2*(fine-.5)+.22*(crumb-.5)+.13*(sheet-.75)-.13*rim-.12*slit-
    .07*bite
  c.r*=1.36*tone*(tint[0]+(1-tint[0])*exposed)
  c.g*=1.63*tone*(tint[1]+(1-tint[1])*exposed)
  c.b*=2.10*tone*(tint[2]+(1-tint[2])*exposed)
  return h
}

// Tangent distance and height in metres. The same cut supplies colour,
// displacement and the derivatives and cavity in the bark atlas.
const seamTint=new Color()
export function grain(f,x,y,c){
  const half=Math.PI*f.height*f.girth,width=Math.min(.085,half*.17)
  if(!(width>0)||Math.abs(x)<=half-width)return sampleGrain(f,x,y,c)
  // Match the angular edges and continue through the filter guard.
  const u=x-2*half*Math.floor((x+half)/(2*half))
  const blend=.5*clamp((Math.abs(u)-half+width)/width)
  seamTint.copy(c)
  const primary=sampleGrain(f,u,y,c)
  const other=sampleGrain(f,u-Math.sign(u)*2*half,y,seamTint)
  c.lerp(seamTint,blend)
  return primary+(other-primary)*blend
}
// The colour atlas spans a whole circumference. At arm's length its
// coarse vertical sampling rounds off a 5 mm shoulder. A single extra
// R8 plane spends the available near resolution on height alone.
export function oakHeight(f,data,side,x0,y0,size){
  const step=1024/size,circumference=f.height*f.girth*tau,c=new Color()
  for(let y=0;y<size;y++){
    const v=((y+.5)*step*.5-8)/barkRate-barkOrigin
    let j=(y0+y)*side+x0
    for(let x=0;x<size;x++){
      const u=((x+.5)*step-512)*circumference/1008
      const h=grain(f,u,v,c.setScalar(1))
      data[j++]=Math.round(255*clamp((h+.025)/.032))
    }
  }
}

// Staggered lenticels break along a horizontal band. The narrow end
// of each lens fades through a partial texel in the bark atlas.
function lenticel(x,y){
  const row=Math.floor(28*y)
  const u=x/(.09+.13*hash(row,18))+hash(row,27)
  const col=Math.floor(u),id=hash(col,row+37)
  if(id<.24)return 0
  const dx=(u-col-.33-.34*hash(row,col))/(.069+.263*id*id)
  if(Math.abs(dx)>=1)return 0
  const dy=28*y-row-.24-.52*hash(col+22,row)+.034*dx+.036*dx*dx
  const lip=(1-dx*dx)*(.074+.13*hash(row-15,col))
  return (.62+.38*id)*clamp(.5+(lip-Math.abs(dy))*.88*barkRate/28)
}

function sampleGrain(f,x,y,c){
  const across=x
  x+=f.grainPhase??0
  const a=noise(5*x,2*y),b=noise(19*x,7*y),fine=noise(95*x,46*y)
  const u=x+.048*(a-.5)+.019*(b-.5)+.004*(fine-.5)
  const v=y+.055*b+.018*fine
  let d=0,k=.94+.2*a+.29*(fine-.5)
  switch(f.skin){
    case 'smooth': {
      // Old sockets close from the cheeks inwards. A thin raised lip
      // surrounds the recessed eye, with small folds running off it.
      const row=Math.floor(y/.78),column=Math.floor(x+.37*row)
      const size=.072+.094*hash(column+12,row)
      const dx=(x+.37*row-column-.24-.52*hash(row,column+19))/size
      const dy=(y-.78*(row+.27+.46*hash(column,row+1))+.01*(b-.5))/size
      const eye=Math.abs(dx)**1.55+Math.abs(2.2*dy+.39*dx*dx+.15*dx+.069*(fine-.5))
      const scar=hash(column+91,row)>.29?clamp(2.5-eye):0
      const lip=scar*clamp(1-2.85*Math.abs(eye-.94))
      const core=scar*clamp(1-eye*1.72)
      const line=y+.021*(a-.5)+.008*(b-.5)+.003*(fine-.5)
      const ring=clamp(1-5*Math.abs(Math.sin(31*line+2*noise(x*1.8,y*2.7))))*(.48+.52*b)
      const crease=clamp(6*(noise(x*8.3,73*line)-.68))
      const ripple=clamp(1-5.3*Math.abs(noise(13*x+3,47*line)-.44))*
        clamp(1.7*noise(4*x,13*y)-.42)
      // Pale colonies have a broken, slightly raised rim. Keep their
      // outline separate from the vertically stretched wood grain.
      const X=x+.028*(noise(9*x,11*y)-.5),Y=y+.026*(noise(13*x+2,9*y)-.5)
      const patch=.54*noise(4.5*X,4.65*Y)+.26*noise(13*X,12*Y)+
        .14*noise(34*X,37*Y)+.06*noise(113*X,105*Y)
      const lichen=(f.moss??1)*clamp((patch-.582)*10.8)
      const rim=lichen*clamp(1-27*Math.abs(patch-.684))
      d=.0034*a+.0011*b+.0055*lip-.005*core-.0012*ring+.00096*lichen+
        .00072*rim-.00175*crease-.00146*ripple
      k=1+.096*(a-.5)+.083*(b-.5)+.095*(fine-.5)-.126*ring-.18*crease-.116*ripple+
        .091*lip-.52*core-.31*scar*clamp(1-5*Math.abs(eye-.65))+.12*rim
      const grey=noise(X*2.7+.3,Y*2.8)
      c.r*=k*(.976-.06*grey+.286*lichen)
      c.g*=k*(1+.035*grey+.286*lichen)
      c.b*=k*(1.053-.046*grey+.134*lichen)
      return d+.00036*fine
    }
    case 'diamonds': {
      // Papery bark separates along interrupted horizontal lips.
      const band=y+.023*(a-.5)+.007*(b-.5)+.0018*(fine-.5)
      const strip=noise(6*x,47*band)
      const pores=Math.max(lenticel(x,band),.71*lenticel(1.51*x+8.9,1.14*band+.57))
      const slit=clamp(9*(noise(18*x,103*band)-.762))
      const peel=clamp(1-12*Math.abs(strip-.57))*clamp(2.5*b-.51)
      k=(1.06+.13*(strip-.5)+.085*(fine-.5))*(1-.54*slit)*(1-.35*peel)*(1-.89*pores)
      d=.0028*strip+.0034*peel-.0014*slit-.0011*pores
      c.peel=peel
      let warm=0
      if(y<1.66){
        // A connected front of old cork climbs from the foot. The
        // remaining paper breaks into islands between the raised plates.
        const w=u+.019*(noise(8*u,4*v)-.5)+.004*(noise(47*u,18*v)-.5)
        const seam=noise(28*w,8*v)
        const edge=plates(17*w+.13*b,4.47*v+.39*a+.21*seam,c)
        const fracture=clamp(1-4.9*edge)*clamp(1.7*seam+.72*b-.23)
        const groove=clamp(1-8*Math.abs(noise(43*w,8*v)-.48))*clamp(2*b-.25)
        const sliver=clamp(1-6*Math.abs(Math.sin(91*w+1.6*seam+b)))*clamp(2.4*a-.6)
        const bark=.55*noise(5.8*w+4,2.16*v)+.31*noise(14*w,5*v)+.14*fine
        const age=clamp((f.age-22)/53)
        // Isolated plate fragments run well above the continuous
        // cork. Give the lower paper both ragged gaps and pale islands.
        const belt=clamp((y+.03)*2.1)*clamp((1.66-y)*2.7)
        const islands=.52*noise(26*w,11*v)+.31*noise(42*w,26*v)+.17*noise(118*w,73*v)
        const front=bark+.143*fracture+.074*sliver+.084*(b-.5)-.37-.29*Math.max(y,0)+
          .05*age+belt*(.62*(islands-.5)+.043)
        const cork=clamp(12.5*front+.5)*clamp((1.66-y)*3.2)*(.57+.43*age)
        const check=clamp(1-10*Math.abs(noise(24*w+3,4*v)+.19*(fine-.5)-.43))
        const chip=check*clamp(2.4*noise(13*u+5,23*v)-.73)
        const split=cork*Math.max(fracture,.68*groove,.83*sliver,.86*chip)
        const torn=clamp(1-21*Math.abs(front+.023))*clamp((1.6-y)*4)
        const flake=clamp((noise(32*w,13*v)+.32*fine-.84)*5)
        const scale=.057+.081*c.lip+.112*(fine-.5)+.039*b+.14*flake
        k=((1-cork)*k+cork*scale)*(1-.86*split)+.13*torn
        d=d*(1-cork)+cork*(.006+.009*c.lip+.004*flake)-.023*split+.0036*torn
        c.peel*=1-cork
        warm=cork*(.08+.22*a)
      }
      c.r*=k*(1+.47*warm);c.g*=k*(.99-.14*c.peel-.07*warm);c.b*=k*(.97-.29*c.peel-.54*warm)
      return d+.0005*fine
    }
    case 'plates': {
      // Exfoliation follows irregular islands. Resolve the peeled edge
      // in texture space so interpolation cannot blend adjacent ages.
      const plate=noise(4*u+.38*b,4*v+.31*a)+.24*(noise(13*u,14*v)-.5)+.1*fine
      const rim=clamp(1-26*Math.min(Math.abs(plate-.43),Math.abs(plate-.68)))
      k*=1-.32*rim
      c.set(plate<.43?0x79745b:plate<.68?0xb7aa86:0xe1dabd)
      if(f.plateTint)c.multiply(f.plateTint)
      d=(plate<.43?.006:plate<.68?.003:0)+.0016*rim
      break
    }
    case 'scales': {
      const edge=plates(13*u,8*v,c)
      const seam=clamp(1-6*edge)
      d=.015*(c.lip+.34*b-.67*seam)
      k*=1+.34*c.lip-.66*seam
      break
    }
    default: {
      if(f.stem?.cork&&f.skin==='furrows')return oakCork(f,x,y,a,b,fine,c)
      const old=clamp((f.age-32)/108),oak=f.relief>.02
      // Interrupt the long furrows where new clefts take over. Oblique
      // forks and short checks cut the ridges without outlining every cell.
      const flow=noise(x*3.1,y*1.52),wear=noise(x*13,y*4.2)
      const line=(oak?11:16)*x+.82*flow+.58*a+.24*b+.086*fine
      const valley=Math.abs(Math.sin(Math.PI*line))
      const cleft=clamp(1-valley/(.42+.26*b))*clamp(.24+1.48*wear+.22*old)
      const branch=Math.abs(Math.sin(Math.PI*((oak?8:13)*x+2.35*y+.94*a-.46*b+.08*fine)))
      const fork=clamp(1-branch*2.82)*clamp(2.4*flow+.62*b-.92)
      // The grain spreads over a buttress. Short, narrow checks open
      // between the main furrows as the circumference grows.
      const base=clamp(.65-y*2.1)
      const split=clamp(1-4.1*Math.abs(Math.sin(Math.PI*(line*2.48+.38*wear+.31*b))))*
        base*clamp(2.8*wear-1.08)
      const edge=plates((oak?25:32)*u,6.74*v,c)
      const seam=clamp(1-edge*5.3)*clamp(1.72*b-.23)
      const check=clamp(1-13*Math.abs(noise(21*u,72*v)-.47))*clamp(3*b-1.1)
      let groove=Math.max(cleft,(oak?.77:.38)*fork,(oak?.51:.43)*seam,.61*split)
      let lip=0
      // Short annular pressure ridges close over the old bud. The
      // longitudinal channels have already turned around it in the mesh.
      const bud=f.stem?.knots[0]
      if(bud){
        const R=f.stem.R,w=R*bud.width,dy=(y-R*bud.h)/(.82*w)
        if(Math.abs(dy)<1.9){
          const dx=Math.sin(across/R-bud.a)/(.38*bud.width)
          if(Math.abs(dx)<1.9&&Math.cos(across/R-bud.a)>0){
            const shift=dx+(.23+.25*f.stem.phase)*dy+.29*(b-.5)+.19*(fine-.5)
            const r=Math.hypot(shift,dy)+.22*(fine-.5)+.24*(wear-.5)+.12*shift*dy
            const intact=clamp(3.5*noise(x*28+2*dy,y*17)-.82)
            const ring=clamp(1-7.8*Math.abs(r-.84))*intact
            const split=shift+.068*Math.sin(6*dy+bud.a)
            const slit=clamp(1.36-5.1*Math.abs(split))*clamp(2.4-3.1*r)
            const turn=clamp(1-11*Math.abs(r-.48))*clamp(2*b-.26)
            groove=Math.max(groove*clamp(.38+r*.49),.93*ring,slit,.7*turn)
            lip=clamp(1-7*Math.abs(r-1.05))*intact+.55*clamp(1-7*Math.abs(r-.66))
          }
        }
      }
      const depth=Math.min(.05,(f.relief??.016)*(.99+old*.76))
      const ridge=valley*(1-.61*fork)*(1-.45*seam)
      d=depth*(.17*ridge+.081*c.lip+.062*b+.18*lip-.77*groove-.068*check)
      k=(.99+.13*ridge+.088*c.lip+.124*(b-.5)+.22*(fine-.5)+.15*lip)*
        (1-.72*groove)*(1-.31*check)
      c.r*=k;c.g*=k*(1.025-.057*groove);c.b*=k*(1.094-.16*groove)
      return d+.001*fine
    }
  }
  c.multiplyScalar(k*(.88+.22*noise(38*u,y)))
  return d+.001*fine
}

// A cylindrical field keeps the colonies and rain paths continuous
// across the cut of the bark chart. Heights and distances are metres.
export function oakWeather(f,u,y,h,c){
  const radius=f.height*f.girth,a=u/radius,x=radius*Math.sin(a),z=radius*Math.cos(a)
  const age=clamp((f.age-9)/85),ridge=clamp((h+.002)*210)
  const wash=noise(5*x+8*z,y*2.7),damp=noise(x*6-7*z,6*y+z)
  const grit=noise(x*97+z*79,y*113-z*19)
  // Silvering is diffuse across the high faces. The relief atlas, not
  // a broad paint mask around the crack, supplies the depth cue.
  const exposed=ridge*(wash-.42)
  c.r*=1+.17*exposed+.09*(grit-.5)
  c.g*=1+.22*exposed+.09*(grit-.5)
  c.b*=1+.33*exposed+.11*(grit-.5)
  if(!f.moss)return h
  // Only the pale crust is intrinsic to the chart. The aspect of a
  // limb changes after this strip of bark has wrapped around it.
  const s=x+.014*grit+.027*wash,t=y+.013*grit+.046*damp
  const colony=.48*noise(6.7*s,7.3*t-5*z)+.30*noise(26*s+11*z,22*t)+
    .14*noise(63*s-41*z,t*66)+.08*grit
  const patch=clamp((colony-.685+.036*age)*22)
  const crust=f.moss*patch*ridge*(.45+.55*age)*(.61+.64*grit)
  const lip=clamp(1-25*Math.abs(colony-.698))
  const ash=clamp(4.8*(noise(x*4.8+z*5.2,y*4.1)-.37))
  c.r+=crust*(.54+.53*lip+.12*ash)
  c.g+=crust*(.66+.67*lip+.22*ash)
  c.b+=crust*(.74+.86*lip+.51*ash)
  return h+crust*(.00068+.00079*lip)
}

// Use the placed normal for aspect. North stays on the negative X
// side of the grove even when neighbouring instances turn differently.
export function oakAspect(f,p,n,sky,c){
  const R=f.height*f.girth
  const side=clamp((-n.x-.31)*1.83)
  const ledge=clamp((n.y-.28)*1.92)*clamp((1.57-p.y/R)*1.39)
  const patch=noise(2.1*p.x-3.1*p.z,p.y*1.7)
  const grain=noise(8.7*p.x+6.6*p.z,p.y*9.3)
  const age=clamp(f.age/94)
  const moss=f.moss*Math.max(side,ledge)*clamp(.19+1.57*patch+grain-.89)*
    (.45+.35*age+.2*(1-sky))*clamp(1.09-1.6*p.y/f.height)
  const dry=clamp(1.7*(n.x-.21))*(.48+.38*sky+.14*grain)
  c.r*=1-.54*moss+.18*dry
  c.g*=1+.095*moss+.19*dry
  c.b*=1-.53*moss+.24*dry
}

function forkRain(c,u,y,roll,f,drips){
  for(const drip of drips){
    const t=(drip.y-y)/drip.length
    if(t<0||t>=1)continue
    const wander=noise(3*u,7*y)-.5
    const dx=Math.abs(roll(u-drip.u)+drip.width*.76*wander)
    const streak=clamp(1.45-1.64*dx/(drip.width*(1-.64*t)))
    if(!streak)continue
    const wet=streak*(1-t)*(.56+.44*noise(38*u,9*y))
    const moss=f.moss*wet*clamp(3.2*noise(23*u,19*y)-.79)
    c.r*=1-.14*wet-.43*moss
    c.g*=1-.12*wet+.11*moss
    c.b*=1-.16*wet-.48*moss
  }
}

// Fine drying checks end in the exposed fibres. Their depth is small
// enough to leave the worn surface of the main plate readable.
const splinters={lip:0}
export function oakFibre(x,y){
  const tuft=noise(x*93,y*51),pore=noise(x*348,y*312)
  const thread=noise(x*251+.72*tuft,y*127)
  const u=x+.0047*tuft+.0013*pore
  const line=plates(39*u,9*y+.12*tuft+.043*thread,splinters)
  const split=clamp(1.47-19*line)*clamp(4*noise(37*x-4,38*y)-1.44)
  const scratch=noise(187*x+tuft*1.6,48*y)
  // Dry cork crazes between the fibres and sheds small angular scales.
  const craze=plates(71*x+.8*tuft,46*y+.7*thread,splinters),scale=splinters.lip
  const hair=clamp(1-11*craze)*clamp(3.4*noise(17*x+9,29*y)-1.05)
  const tear=clamp(1-14*Math.abs(noise(x*21,y*76+.27*thread)-.47))*clamp(3*tuft-1.72)
  return .0013*(tuft-.5)+.00083*(thread-.5)+.00053*(pore-.5)+.0007*(scratch-.5)-
    .00195*split-.00112*tear-.00105*hair+.0011*(scale-.2)
}

// Millimetre-scale fibres and short checks below the mesh sampling
// interval. The corresponding Cycles material uses stretched noise.
export function barkFibre(x,y){
  const a=noise(91*x,22*y),b=noise(175*x,52*y),c=noise(374*x,262*y)
  const cut=noise(27*x,76*y+.44*b+.16*c)
  const check=clamp(1-10*Math.abs(cut-.47))*clamp(2*a-.22)
  return .49*a+.31*b+.2*c-.29*check
}

// Stitch loops of unequal resolution by walking both perimeters once.
export function bridge(a,b,faces,skip){
  let i=0,j=0
  while(i<a.length||j<b.length){
    const l=a[i%a.length],r=b[j%b.length]
    if(i===j&&a.length===b.length&&skip?.has(i)){i++;j++;continue}
    if((i+1)*b.length<=(j+1)*a.length)faces.push(l,a[++i%a.length],r)
    else faces.push(l,b[++j%b.length],r)
  }
}

// The chart wrapped from the trunk turns back on the two cheeks of
// the fork. Unroll those cheeks separately, measuring both coordinates
// on the relaxed surface. The two charts never turn at the same place.
function oakShoulders(points,faces,rings,divisions,radii){
  const patches=[]
  const metric=(a,b)=>points[a].distanceTo(points[b])*(grainScale(radii[a])+grainScale(radii[b]))*.5
  for(const {bands,u,v} of rings){
    const n=bands[0].length,rows=bands.length-1
    for(const centre of [0,n/2])for(const direction of [1,-1]){
      const arc=new Float64Array(rows+1)
      for(let j=0;j<=n/4;j++){
        const k=(centre+direction*j+n)%n,prev=(k-direction+n)%n
        let along=v
        for(let i=rows;i>=0;i--){
          const row=bands[i]
          if(i<rows)along-=metric(row[k],bands[i+1][k])
          if(j)arc[i]+=metric(row[k],row[prev])
          const side=clamp(2.15*Math.cos(tau*j/n)-.78)
          const strength=side*clamp(5*i/rows)*clamp(3.2*(1-i/rows))
          patches[row[k]]=[u+(centre?-direction:direction)*arc[i],along,strength]
        }
      }
    }
  }
  for(const [k,a,b] of divisions){
    const A=patches[a],B=patches[b]
    if(A&&B)patches[k]=[(A[0]+B[0])*.5,(A[1]+B[1])*.5,(A[2]+B[2])*.5]
  }
  // A row on the inside of a bend is shorter. Relax the two diagonals
  // as well as the rings so a tight crotch cannot stretch one texel
  // into a streak. Keep the two returns outside the weighted region.
  const edges=[]
  for(let j=0;j<faces.length;j++){
    const a=faces[j],b=faces[j%3===2?j-2:j+1]
    if(a>=b||!patches[a]||!patches[b]||!patches[a][2]&&!patches[b][2])continue
    edges.push({a:patches[a],b:patches[b],span:metric(a,b)})
  }
  for(let pass=0;pass<12;pass++)for(const {a,b,span} of edges){
    const u=b[0]-a[0],v=b[1]-a[1]
    const pull=.23*(1-span/Math.sqrt(u*u+v*v+1e-12))
    a[0]+=pull*u;b[0]-=pull*u
    a[1]+=pull*v;b[1]-=pull*v
  }
  return patches
}

// A side shoot takes over a sector of the parent wall. Its first loop
// is the boundary of the opening, including the two saddle edges.
export function treeSkin(nodes,f,level=-1,detail=2,limit){
  const offline=level<0,mid=level===1
  const R=f.height*f.girth
  const points=[],faces=[],radii=[],arc=[],run=[],compression=[],children=nodes.map(()=>[])
  const hero=f.skin==='furrows'||f.skin==='smooth'||f.skin==='diamonds'
  const keep=limit??(mid?205:offline?Infinity:hero?660:1150)
  const order=nodes.map((_,i)=>i).sort((a,b)=>nodes[b].radius-nodes[a].radius)
  const active=new Set(order.slice(0,keep))
  for(let i=1;i<nodes.length;i++){
    const n=nodes[i]
    if(n.root||n.rootBranch)continue
    if(active.has(i)||(!mid&&n.dead)||i<8)children[n.parent].push(i)
  }
  for(const list of children)list.sort((a,b)=>nodes[b].radius-nodes[a].radius)
  const add=(p,r)=>{radii.push(r);return points.push(p)-1}
  const roll=u=>u-tau*R*Math.floor(u/(tau*R)+.5)
  const trunkU=p=>R*Math.atan2(p.z,p.x)
  // Carry the visible circumference around the underside and both
  // cheeks of a bough. Compress the return on its upper, hidden side.
  function cheek(d,across,lower){
    const angle=Math.atan2(d.dot(across),d.dot(lower))
    const fold=clamp((Math.abs(angle)-1.81)/(Math.PI-1.81))
    return angle*(1-fold*fold*(3-2*fold))
  }
  // A paired socket starts on one cheek and turns exactly at the
  // opposite one. Both arcs have the same metres per radian.
  const pairedAngle=cos=>Math.asin(Math.max(-1,Math.min(1,cos)))
  function unwrap(index,u,v){
    arc[index]=roll(u)
    run[index]=v
    return index
  }
  // Track the two sides of the grain through edge subdivision.
  const socket=[],fibre=[],fit=1,back=2,neck=4,root=8
  const chart=f.stem.cork&&!offline?new Map():null
  const drips=[]
  const collars=chart&&!mid?[]:null,divisions=[]
  const ridge=f.profile==='linden'&&!mid?[]:null
  // The return starts in the crotch and widens to a half-circle on
  // the upper side of the bough. Keep it off the load-bearing cheeks.
  const returning=(under,t)=>under<-.001-.74*(1-t)**2?back:0
  const terminals=new Map(),breaks=new Map(),grown=!offline&&(mid||hero||f.mantle||f.seedBalls)?new Set():null
  function cap(ring,p,r,reverse){
    const k=add(p,r)
    if(!reverse)terminals.set(k,p.clone())
    if(reverse)ring=ring.slice().reverse()
    ring.forEach((v,i)=>faces.push(v,ring[(i+1)%ring.length],k))
  }
  function grow(i,prev,axis,flow,entrance=Infinity,capRadius=Infinity){
    grown?.add(i)
    const node=nodes[i],kids=children[i],main=kids[0],others=kids.slice(1)
    // Keep an opening for the thickest continuation when the detailed
    // skin stops partway along a living branch.
    let next=main
    if(chart&&flow&&!mid&&!node.snag&&main===undefined)for(const k of node.kids){
      const b=nodes[k]
      if(b.reach!==undefined&&!b.spent&&b.radius>.59*node.radius&&b.dir.dot(node.dir)>.31&&
        (next===undefined||b.radius>nodes[next].radius))next=k
    }
    const elbow=next!==main&&node.dir.dot(nodes[next].dir)<.92
    const dir=next===undefined?node.dir:node.dir.clone().addScaledVector(nodes[next].dir,elbow?.32:1).normalize()
    const x=axis.clone().addScaledVector(dir,-axis.dot(dir))
    if(x.lengthSq()<.001)x.set(0,0,1).cross(dir)
    x.normalize()
    const z=dir.clone().cross(x)
    const lower=flow?new V().crossVectors(dir,flow.across).normalize():null
    // Transport the fibres with the branch. The height difference
    // between top and underside fades over the first few radii.
    if(flow){
      flow.across.addScaledVector(dir,-flow.across.dot(dir)).normalize()
      const step=flow.p.distanceTo(node.p)
      flow.v+=chart?step*grainScale(node.radius):step
      flow.tilt*=Math.exp(-step/flow.decay)
      flow.p=node.p
    }
    // Continue the chart past the last solid fork. The cheaper terminal
    // sections pick up the parent's arc length, even on a level limb.
    const parent=nodes[node.parent]
    const carry=chart?.get(parent.p)
    const along=flow?.v??(carry?carry.v+node.p.distanceTo(parent.p):node.p.y)
    chart?.set(node.p,{u:flow?.u??trunkU(node.p),v:along})
    const sockets=hero&&!flow&&node.p.y<.46*f.height&&
      others.some(k=>!nodes[k].dead&&nodes[k].radius>.15*R)
    // A small spur can open right on the turn between the two
    // cheeks. Fit both rings of the bearing limb along with its lip.
    const bearing=!mid&&flow?.paired&&node.radius>.14*R&&node.p.y<.46*f.height&&
      others.some(k=>nodes[k].radius<.52*node.radius)
    const count=Math.max(others.length*6,node.snag?9:0,!flow&&node.p.y<6*R?(mid?12:32):0,
      sockets?(mid?10:40):0,flow?.paired?(mid?6:node.radius>.11?16:10):0,
      mid?(node.radius>.15?7:3):node.radius>.15?16:node.radius>.055?8:offline?6:3)
    // Load calculations can over-size the leader in a dense crown.
    // Match its first rings to the bole, keeping pollard heads swollen.
    const limit=flow?Infinity:Math.min(capRadius,1.04*R+.16*Math.max(0,node.p.y-.32*f.height))
    const r=Math.min(node.radius,limit)
    function ring(p,radius,omit){
      return Array.from({length:count},(_,j)=>{
        if(omit?.has(j)&&omit.has((j+count-1)%count))return -1
        const a=tau*j/count
        const d=x.clone().multiplyScalar(Math.cos(a)).addScaledVector(z,Math.sin(a))
        const scale=chart&&flow?grainScale(radius):1
        const flare=chart&&flow?.paired&&radius>.054?
          1+.041*Math.cos(3*a+along*1.73)+.028*Math.sin(5*a-along*2.7):1
        const key=add(p.clone().addScaledVector(d,radius*flare),radius)
        if(flow){
          if(flow.paired&&j>count/2)socket[key]=back
          if(bearing){
            socket[key]|=fit|neck
            fibre[key]=dir
          }
          const angle=flow.paired?pairedAngle(d.dot(flow.across)):cheek(d,flow.across,lower)
          const shift=p.clone().sub(node.p).dot(dir)-flow.tilt*d.dot(lower)
          unwrap(key,flow.u+scale*radius*angle,flow.v+scale*shift)
        }else{
          // A leaning leader can move more than its own radius away
          // from the foot. Keep azimuth in its transported ring frame.
          arc[key]=roll(-R*a)
          if(chart)run[key]=along+p.clone().sub(node.p).dot(dir)
        }
        return key
      })
    }
    const a=nodes[node.parent]?.p??node.p,span=node.p.distanceTo(a)
    const apertures=[],skip=new Set()
    const largest=others.length?nodes[others[0]].radius:0
    const reach=sockets?Math.min(span*.86,entrance*.83,1.76*largest):
      others.length?Math.min(span*.42,entrance*.31,Math.max(.018,largest*1.26)):0
    const top=sockets?Math.min(nodes[main].p.distanceTo(node.p)*.446,1.56*largest):reach*.62
    let upper=capRadius
    if(sockets){
      // A portion of the conducting area departs with each scaffold.
      let area=0
      for(const k of others)area+=nodes[k].radius**2
      upper=Math.min(upper,r*(1-Math.min(.09,.18*area/(r*r))))
    }
    if(others.length){
      const base=ring(node.p.clone().addScaledVector(node.dir,-reach),r*(sockets?1:1.02))
      bridge(prev,base,faces)
      prev=base
    }
    const nextRadius=main===undefined?r*.47:Math.min(nodes[main].radius,limit,upper)
    const cut=elbow?Math.min(r*.73,span*.23,node.p.distanceTo(nodes[next].p)*.23):0
    const centre=node.p.clone().addScaledVector(dir,Math.min(top,nextRadius))
    if(cut)centre.addScaledVector(node.dir,-cut)
    const end=ring(centre,others.length?
      nextRadius*(sockets?1:1.015):node.snag?r*.76:next===undefined?r*.47:r)
    for(const k of others){
      const branch=nodes[k],d=branch.dir
      const w=Math.min(Math.max(1,Math.floor(count/(others.length*2))-1),
        Math.max(1,Math.round(count*branch.radius*(sockets?1.48:1)/(r*Math.PI))))
      const target=Math.atan2(d.dot(z),d.dot(x))*count/tau
      let start=0,best=Infinity,length=w
      for(let width=w;width>=1&&best===Infinity;width--)for(let j=0;j<count;j++){
        let free=true
        for(let l=-1;l<=width;l++)if(skip.has((j+l+count)%count))free=false
        const score=1-Math.cos((j+width*.5-target)*tau/count)
        if(free&&score<best){best=score;start=j;length=width}
      }
      for(let l=0;l<length;l++)skip.add((start+l)%count)
      apertures.push({k,start,length,hole:[]})
    }
    // A vertex on each cheek lets the lower and upper arcs share an
    // exact boundary. No face has to cross the turn in the grain.
    const waist=sockets?ring(node.p,.5*(r+nextRadius),skip):null
    for(const {k,start,length,hole} of apertures){
      if(waist)hole.push(waist[start])
      for(let j=0;j<=length;j++)hole.push(prev[(start+j)%count])
      if(waist)hole.push(waist[(start+length)%count])
      for(let j=length;j>=0;j--)hole.push(end[(start+j)%count])
      if(!waist)continue
      // Round the corners of the opening. The shoulders project a
      // little farther than the wall and fade down into the stem.
      const b=nodes[k],width=Math.min(r,b.radius)
      for(let j=0;j<hole.length;j++){
        const key=hole[j],p=points[key],angle=tau*j/hole.length
        const radial=p.clone().sub(node.p)
        radial.addScaledVector(dir,-radial.dot(dir)).normalize()
        const side=Math.cos(angle),under=Math.sin(angle)
        // Follow a rounded opening on the wall as well as in elevation.
        if(j&&j!==hole.length/2){
          const column=1-2*(Math.min(j,hole.length-j)-1)/length
          const delta=(column-side)*Math.PI*length/count*.63
          p.sub(node.p).applyAxisAngle(dir,delta).add(node.p)
          arc[key]=roll(arc[key]-R*delta)
          const height=under>=0?reach:-top
          p.addScaledVector(dir,(1-Math.abs(under))*.79*height)
        }
        p.addScaledVector(radial,width*(.12+.053*under)*side**4)
      }
    }
    if(waist)bridge(prev,waist,faces,skip)
    bridge(waist??prev,end,faces,skip)
    if(next!==main){
      // A stand-alone skin remains closed. The grove transfers this cap
      // to the next terminal and stitches its rim to the lighter mesh.
      Object.assign(chart.get(node.p),{rim:end,centre,cut,cap:points.length,next})
      for(const k of end)terminals.set(k,points[k].clone())
    }
    if(node.snag){
      // Short, sound broken branches. A ragged exposed rim and a
      // recessed centre end the actual tube without a second cap.
      for(let j=0;j<count;j++){
        const k=end[j],a=tau*j/count
        const tear=.45*Math.sin(2*a+i)+.27*Math.cos(5*a-i)
        points[k].addScaledVector(dir,r*tear)
        breaks.set(k,.34+.21*tear)
      }
      breaks.set(points.length,.82)
      cap(end,node.p.clone().addScaledVector(dir,-r*.23),r,false)
    }else if(main===undefined)cap(end,centre.clone().addScaledVector(dir,r*.38),r,false)
    if(main===undefined&&flow)unwrap(points.length-1,flow.u,flow.v)
    if(main!==undefined){
      const available=nodes[main].p.distanceTo(node.p)-Math.min(top,nextRadius)
      grow(main,end,x,flow,flow||!hero?Infinity:available,nodes[main].p.y<.34*f.height?upper:Infinity)
    }
    for(const {k,hole} of apertures){
      if(waist)for(let j=0;j<hole.length;j++){
        socket[hole[j]]=fit|returning(Math.sin(tau*j/hole.length),0)
        fibre[hole[j]]=dir
      }
      const b=nodes[k],start=new V()
      if(chart&&waist&&b.radius>.15*R){
        const toe=hole[Math.round(hole.length*.25)]
        drips.push({u:arc[toe],y:points[toe].y,width:.36*b.radius,length:3.3*b.radius})
      }
      const spur=bearing&&b.radius<.52*r
      for(const j of hole)start.add(points[j])
      start.divideScalar(hole.length)
      // Fit the child frame to the complete rim. A frame taken at one
      // corner twists a tilted oval sharply as it becomes round.
      const branch=b.p.clone().sub(start).normalize().lerp(b.dir,.43).normalize()
      const across=branch.clone().cross(node.dir)
      const u=new V(),offset=new V(),cross=new V()
      if(waist){
        u.subVectors(points[hole[0]],points[hole[hole.length/2]])
      }else for(let j=0;j<hole.length;j++){
        const a=tau*j/hole.length
        offset.subVectors(points[hole[j]],start)
        u.addScaledVector(offset,Math.cos(a)).addScaledVector(cross.crossVectors(branch,offset),-Math.sin(a))
      }
      u.addScaledVector(branch,-u.dot(branch)).normalize()
      if(waist||across.lengthSq()<1e-6)across.copy(u)
      across.normalize()
      // A rising linden limb carries two lips of compressed bark.
      // Keep local coordinates on the shared wall through refinement.
      const raised=ridge&&waist&&b.radius>.15*R&&b.dir.y>.15
      if(raised)for(let j=0;j<hole.length;j++){
        const a=tau*j/hole.length
        ridge[hole[j]]={t:0,under:Math.sin(a),side:Math.cos(a),axis:u,r:b.radius}
      }
      const origin=arc[hole[0]]??trunkU(start)
      let sum=0,height=0
      for(const j of hole){
        sum+=roll((arc[j]??trunkU(points[j]))-origin)
        height+=run[j]??points[j].y
      }
      const tilt=waist?.35*(reach+top):0
      const child={p:start,across,u:roll(origin+sum/hole.length),v:height/hole.length,
        paired:!!waist,tilt,decay:Math.max(.05,b.radius*4)}
      const v=branch.clone().cross(u),lower=branch.clone().cross(across),span=start.distanceTo(b.p)
      const fork=children[k].length>1
      const extension=waist?span*(fork?.5:.67):Math.min(span*(fork?.39:.55),b.radius*1.58)
      const centre=start.clone().lerp(b.p,extension/(span||1))
      const rows=mid?1:waist?6:b.radius>.065&&extension>b.radius*.4?3:1
      const bands=collars&&waist&&b.radius>.15*R?[hole]:null
      const fine=chart?grainScale(b.radius):1
      if(bands)collars.push({bands,u:child.u,v:child.v+extension*fine})
      let collar=hole
      for(let row=1;row<=rows;row++){
        const t=row/rows
        const loop=hole.map((key,j)=>{
          const a=tau*j/hole.length,d=u.clone().multiplyScalar(Math.cos(a)).addScaledVector(v,Math.sin(a))
          const under=d.dot(lower),side=d.dot(across)
          const shear=d.dot(node.dir)
          const s=b.radius*(waist?1+.026*side*side+.013*Math.sin(3*a+k):
            1.018+.12*(1-shear*shear)-.064*shear+.049*Math.sin(3*a+k))
          const target=centre.clone().addScaledVector(d,s)
          const p=points[key].clone().lerp(target,t)
          if(waist){
            // A cubic enters along the parent wall and leaves parallel
            // to the branch. Two shallow ridges flank the saddle.
            const q=points[key],normal=q.clone().sub(node.p)
            normal.addScaledVector(dir,-normal.dot(dir)).normalize()
            const handle=start.clone().sub(q)
            handle.addScaledVector(normal,-handle.dot(normal)).normalize()
            const l=Math.min(q.distanceTo(target),b.radius*1.45)
            const c1=q.clone().addScaledVector(handle,l*(.33+.14*under)).addScaledVector(normal,.114*l)
            const c2=target.clone().addScaledVector(branch,-(.31+.1*under)*l)
            p.copy(q).multiplyScalar((1-t)**3).addScaledVector(c1,3*t*(1-t)**2)
              .addScaledVector(c2,3*t*t*(1-t)).addScaledVector(target,t**3)
            p.addScaledVector(d,b.radius*t*(1-t)*(.03+.21*side**6))
            if(bands){
              const lip=under+.18+.92*t-.6*t*t
              const height=.071*Math.exp(-12*lip*lip)-.016*Math.exp(-37*(lip+.29)**2)
              p.addScaledVector(d,b.radius*height*(4*t*(1-t)))
            }
            if(raised)ridge[points.length]={t,under,side,axis:u,r:b.radius}
            socket[points.length]=fit|neck|returning(under,t)
            fibre[points.length]=dir.clone().lerp(branch,t).normalize()
          }else{
            p.addScaledVector(d,s*t*(1-t)*(.43-.31*shear))
            if(spur){
              socket[points.length]=socket[key]
              fibre[points.length]=dir.clone().lerp(branch,t).normalize()
            }
          }
          compression[points.length]=waist?.008+.021*(1-under)*t*(1-t):
            (.07+.13*Math.max(0,shear))*(row===rows?1:.32)
          const angle=waist?pairedAngle(side):cheek(d,across,lower)
          const from=arc[key]??trunkU(points[key]),to=child.u+fine*s*angle
          const h=run[key]??points[key].y
          const tail=child.v+fine*(extension-tilt*under*Math.exp(-extension/child.decay))
          return unwrap(add(p,s),from+t*roll(to-from),h+t*(tail-h))
        })
        bands?.push(loop)
        bridge(collar,loop,faces)
        collar=loop
      }
      grow(k,collar,u,child,waist?span-extension:span)
    }
  }
  // The foot and bole share a boundary. All caps are underground.
  const {next,top}=f.stem
  let rim
  const shelter=[]
  function foot({p,u,v,shade,flow}){
    if(f.stem.roots&&!flow&&p.y>.425*R&&p.y<.85*R)flow=new V(-p.x,.94*R,-p.z).normalize()
    if(flow&&p.y>-.3*R){
      socket[points.length]=fit|root
      fibre[points.length]=flow
    }
    shelter[points.length]=shade
    return unwrap(add(p,R),u,v)
  }
  stemRings(f,level,(ring,reserve)=>{
    const row=ring.map(foot)
    if(rim)bridge(rim,row,faces)
    else if(reserve)rootCollar(f,level,ring,row,reserve,foot,faces,barkOrigin)
    else cap(row,new V(0,-.52*R,0),R,true)
    rim=row
  })
  const foundation=points.length
  for(let i=0;i<next;i++)grown?.add(i)
  grow(next,rim,new V(1,0,0),null,nodes[next].p.y-top*R)
  // Thick, old limbs need more ring vertices. Reserve space for
  // foliage by reducing whole terminal subtrees before subdivision.
  // The oak spends the last 4,000 triangles of this allowance on the
  // bends, joints and closed ends of the wood beyond the detailed skin.
  const budget=mid?3900:f.tiers?30500:chart?32000:36000
  if(!offline&&faces.length>3*budget&&keep>8){
    const smaller=Math.max(8,Math.floor(keep*budget*3/faces.length*.94))
    return treeSkin(nodes,f,level,detail,smaller)
  }
  // Relax the cage before displacing it. Refine both sides of each
  // selected edge, including the transition to unrefined outer limbs.
  function relax(weight){
    const sum=points.map(()=>new V()),degree=new Uint32Array(points.length)
    for(let i=0;i<faces.length;i+=3)for(let j=0;j<3;j++){
      const a=faces[i+j],b=faces[i+(j+1)%3]
      sum[a].add(points[b]);degree[a]++
    }
    for(let i=foundation;i<points.length;i++)
      points[i].lerp(sum[i].multiplyScalar(1/degree[i]),weight*clamp(radii[i]*24))
  }
  relax(.42);relax(.23);relax(-.27)
  const passes=offline?6:mid?0:detail+2
  for(let pass=0;pass<passes;pass++){
    // On a closed mesh every new edge midpoint adds exactly two faces.
    // Keep a partial final pass in growth order, starting at the trunk.
    const remaining=offline?Infinity:Math.floor((budget-faces.length/3)/2)
    if(!remaining)break
    const cache=new Map(),old=faces.splice(0),N=points.length
    function split(a,b){
      if(!offline&&a<foundation&&b<foundation)return -1
      if(chart&&terminals.has(a)&&terminals.has(b))return -1
      const key=Math.min(a,b)*N+Math.max(a,b)
      if(cache.has(key))return cache.get(key)
      if(cache.size>=remaining)return -1
      const thick=Math.min(radii[a],radii[b])
      const y=Math.max(points[a].y,points[b].y),low=y<f.height*.31
      let limit=low ? .16 : .36
      if(!mid&&y<3.6&&thick>.15)limit=.049
      const l=ridge?.[a],r=ridge?.[b]
      const same=l&&r&&l.axis===r.axis
      const lip=same&&l.t+r.t<1.17&&l.under+r.under<.33
      if(lip&&!offline)limit=.024
      else if(!offline&&hero){
        // Spend the fine passes where a viewer can see the outline of
        // the stem. An old oak has enough thick crown wood to consume
        // an entire subdivision pass by itself.
        if(y<-.03||y>Math.max(3.9,f.height*.36))return -1
        if(pass>=1&&y>3.22||pass>=2&&(y<.8*R||thick<.41*R))return -1
        if(pass===3&&(y<.72||y>2.2||f.relief<=.02||!f.relief))return -1
        if(y<.75*R)limit=.144
        else if(y<3.18&&thick>.42*R)limit=f.relief>.02?.031:.053
        else limit=.31
      }
      if(offline){
        limit=thick>.075 ? .165 : .46
        if(low&&thick>.15)limit=.033
        if(low&&y<2.05)limit=.012
      }
      if((!offline&&pass>=detail&&y>3.6)||(!low&&pass>0)||thick<(offline?.05:lip?.06:.13)||points[a].distanceToSquared(points[b])<limit*limit)return -1
      const m=add(points[a].clone().lerp(points[b],.5),(radii[a]+radii[b])*.5)
      if(same)ridge[m]={t:.5*(l.t+r.t),side:.5*(l.side+r.side),under:.5*(l.under+r.under),axis:l.axis,r:l.r}
      if(socket[a]||socket[b]){
        if(collars)divisions.push([m,a,b])
        socket[m]=socket[a]|socket[b]
        fibre[m]=fibre[a]&&fibre[b]?fibre[a].clone().lerp(fibre[b],.5):fibre[a]??fibre[b]
      }
      compression[m]=.5*((compression[a]??0)+(compression[b]??0))
      if(shelter[a]||shelter[b])shelter[m]=.5*((shelter[a]??0)+(shelter[b]??0))
      if(arc[a]!==undefined||arc[b]!==undefined){
        const u=arc[a]??trunkU(points[a])
        arc[m]=roll(u+.5*roll((arc[b]??trunkU(points[b]))-u))
        if(run[a]!==undefined||run[b]!==undefined)run[m]=.5*((run[a]??points[a].y)+(run[b]??points[b].y))
      }
      cache.set(key,m)
      return m
    }
    // Prioritise the low crotches within the existing wood budget.
    if(ridge&&!pass&&!offline)for(let i=0;i<old.length;i++){
      const a=old[i],b=old[i%3===2?i-2:i+1]
      if(ridge[a]&&ridge[b]&&ridge[a].under+ridge[b].under<.33)split(a,b)
    }
    for(let i=0;i<old.length;i+=3){
      const a=old[i],b=old[i+1],c=old[i+2],x=split(a,b),y=split(b,c),z=split(c,a)
      if(x>=0&&y>=0&&z>=0)faces.push(a,x,z,x,b,y,z,y,c,x,y,z)
      else if(x<0&&y<0&&z<0)faces.push(a,b,c)
      else {
        const one=(a,b,c,x)=>faces.push(a,x,c,x,b,c)
        const two=(a,b,c,x,y)=>faces.push(a,x,c,x,b,y,x,y,c)
        if(x>=0&&y>=0)two(a,b,c,x,y)
        else if(y>=0&&z>=0)two(b,c,a,y,z)
        else if(z>=0&&x>=0)two(c,a,b,z,x)
        else if(x>=0)one(a,b,c,x)
        else if(y>=0)one(b,c,a,y)
        else one(c,a,b,z)
      }
    }
    // A flat export has 27 numbers per face. Preserve room for the
    // sprays under the single-string limit of common JS engines. Roll
    // back a complete refinement pass so both sides of each edge agree.
    if(faces.length>3*(offline?875000:36000)){
      points.length=radii.length=N
      faces.length=0
      for(const index of old)faces.push(index)
      break
    }
    relax(.36);relax(-.18)
  }
  // Relaxation can otherwise pull the terminal cap away from the
  // instance pivot. Keep a little overlap with the woody axis.
  for(const [i,p] of terminals)points[i].copy(p)
  if(ridge)for(let i=0;i<points.length;i++){
    const p=ridge[i]
    if(!p)continue
    const {t,under,side,axis,r}=p
    const ridgeLine=.12+1.59*t-1.13*t*t
    const band=(under+ridgeLine)/.22
    const fade=clamp(.24+5.9*t)*clamp(2.35-3.38*t)
    const swell=Math.exp(-.84*band*band)
    const cleft=Math.exp(-3.2*(Math.abs(band)-1.23)**2)
    points[i].addScaledVector(axis,r*side*fade*(.164*swell-.018*cleft))
    compression[i]=(compression[i]??0)+fade*(.125*cleft-.038*swell)
    // Classify the interpolated samples on the same curve as the rim.
    socket[i]=(socket[i]&~back)|returning(under,t)
  }
  // Project the bending grain onto each triangle. Fit the shared
  // chart to those edge lengths with cotangent weights, keeping the
  // parent and limb fixed just beyond the opening. This keeps the
  // grain from pinching on the narrow triangles of a rising branch.
  function fitSocketGrain(shift){
    const patch=[],active=[],cells=[]
    const u=new V(),v=new V(),normal=new V(),along=new V(),across=new V()
    for(let i=0;i<points.length;i++)if(socket[i]&fit)active.push(i)
    for(let i=0;i<faces.length;i+=3){
      const a=faces[i],b=faces[i+1],c=faces[i+2]
      const flags=socket[a]|socket[b]|socket[c]
      const base=flags&root
      if(!(flags&fit)||(mid&&!base))continue
      // The texture closes under the foot. Keep that fold from pulling
      // the bark in the visible hollows towards the buried centre.
      if(base&&Math.max(points[a].y,points[b].y,points[c].y)<.034*R)continue
      run[a]??=points[a].y;run[b]??=points[b].y;run[c]??=points[c].y
      u.subVectors(points[b],points[a]);v.subVectors(points[c],points[a])
      normal.crossVectors(u,v)
      const area=normal.length()
      if(area<1e-10)continue
      normal.divideScalar(area)
      along.setScalar(0)
      if(fibre[a])along.add(fibre[a])
      if(fibre[b])along.add(fibre[b])
      if(fibre[c])along.add(fibre[c])
      along.normalize().addScaledVector(normal,-along.dot(normal))
      along.divideScalar(Math.max(.31,along.length()))
      across.crossVectors(along,normal)
      if(!(flags&neck)||!(flags&back))across.negate()
      // Fix the side of the fold at a raised seam so adjacent cells
      // cannot alternate direction and make a sawtooth along the lip.
      const seam=ridge&&(ridge[a]||ridge[b]||ridge[c])
      const turn=base?-1:seam?(flags&neck&&flags&back?1:-1):0
      cells.push({a,b,c,area,turn,base})
      // The chart runs finer on the limb than on the wall it leaves.
      const fine=chart?(grainScale(radii[a])+grainScale(radii[b])+grainScale(radii[c]))/3:1
      const bu=fine*u.dot(across),bv=fine*u.dot(along),cu=fine*v.dot(across),cv=fine*v.dot(along)
      const dot=u.dot(v)
      patch.push({a,b,u:bu,v:bv,w:Math.max(.05,(v.lengthSq()-dot)/area)})
      patch.push({a,b:c,u:cu,v:cv,w:Math.max(.05,(u.lengthSq()-dot)/area)})
      patch.push({a:b,b:c,u:cu-bu,v:cv-bv,w:Math.max(.05,dot/area)})
    }
    function adjust(i,u,v,w){
      if(!(socket[i]&fit))return
      shift[3*i]+=w*u;shift[3*i+1]+=w*v;shift[3*i+2]+=w
    }
    for(let pass=0;pass<24;pass++){
      for(const {a,b,u,v,w} of patch){
        const du=roll(arc[b]-arc[a])-u,dv=run[b]-run[a]-v
        adjust(a,du,dv,w)
        adjust(b,-du,-dv,w)
      }
      for(const i of active){
        if(!shift[3*i+2])continue
        const factor=.78/shift[3*i+2]
        arc[i]=roll(arc[i]+factor*shift[3*i])
        run[i]+=factor*shift[3*i+1]
        shift[3*i]=shift[3*i+1]=shift[3*i+2]=0
      }
    }
    // The grain turns back inside the crotch. A very flat UV triangle
    // there can drag a dark furrow across the fork. Open these few
    // triangles along the area gradient, preserving the local turn.
    // A broad root turns further than a socket. Finish the extra
    // iterations on the base alone, with less pressure on coarse faces.
    const passes=ridge?8:4
    const roots=f.stem.roots?cells.filter(c=>c.base):null
    const count=roots?(mid?8:24):passes
    const footArea=mid ? .24:.435
    for(let pass=0;pass<count;pass++)for(const {a,b,c,area,turn,base} of pass<passes?cells:roots){
      const h=run[b]-run[a],k=run[c]-run[a]
      const u=roll(arc[b]-arc[a]),v=roll(arc[c]-arc[a])
      const signed=u*k-v*h
      const sign=turn||(signed>0?1:-1)
      const deficit=(base?footArea:turn ? .47:.31)*area-sign*signed
      if(deficit<=0)continue
      const w=((socket[a]&fit)?(h-k)**2+(u-v)**2:0)+
        ((socket[b]&fit)?k*k+v*v:0)+((socket[c]&fit)?h*h+u*u:0)
      const delta=sign*.83*deficit/Math.max(w,.48*area)
      if(socket[a]&fit){arc[a]=roll(arc[a]+delta*(h-k));run[a]+=delta*(v-u)}
      if(socket[b]&fit){arc[b]=roll(arc[b]+delta*k);run[b]-=delta*v}
      if(socket[c]&fit){arc[c]=roll(arc[c]-delta*h);run[c]+=delta*u}
    }
  }
  if(hero&&(f.stem.roots||!mid)){
    const shifts=new Float32Array(3*points.length)
    fitSocketGrain(shifts)
    // Keep the cheaper weighted interpolation on small twig sockets.
    for(let pass=0;!mid&&pass<4;pass++){
      shifts.fill(0)
      for(let j=0;j<faces.length;j++){
        const a=faces[j]
        if(!compression[a]||(socket[a]&fit))continue
        const b=faces[j%3===2?j-2:j+1]
        const w=1/Math.max(.001,points[a].distanceTo(points[b]))
        shifts[3*a]+=w*roll((arc[b]??trunkU(points[b]))-arc[a])
        shifts[3*a+1]+=w*((run[b]??points[b].y)-run[a])
        shifts[3*a+2]+=w
      }
      for(let i=0;i<points.length;i++){
        if(!shifts[3*i+2])continue
        const factor=.64/shifts[3*i+2]
        arc[i]=roll(arc[i]+factor*shifts[3*i])
        run[i]+=factor*shifts[3*i+1]
      }
    }
  }
  const normals=points.map(()=>new V()),ab=new V(),ac=new V()
  const clearance=new Float32Array(points.length).fill(Infinity)
  function measure(){
    for(let i=0;i<faces.length;i+=3){
      const a=faces[i],b=faces[i+1],c=faces[i+2]
      ab.subVectors(points[b],points[a]);ac.subVectors(points[c],points[a])
      const longest=Math.max(ab.lengthSq(),ac.lengthSq(),points[b].distanceToSquared(points[c]))
      ab.cross(ac)
      const altitude=ab.lengthSq()/(longest||1)
      clearance[a]=Math.min(clearance[a],altitude)
      clearance[b]=Math.min(clearance[b],altitude)
      clearance[c]=Math.min(clearance[c],altitude)
      ab.normalize()
      normals[a].add(ab);normals[b].add(ab);normals[c].add(ab)
    }
  }
  measure()
  // A tight saddle can fold a triangle against all three neighbouring
  // normals. Restore a small positive projected area along its gradient
  // without opening the shared wall or moving any terminal bud.
  const axis=new V(),da=new V(),db=new V(),dc=new V()
  for(let pass=0;pass<2;pass++){
    let folded=false
    for(let i=0;i<faces.length;i+=3){
      const a=faces[i],b=faces[i+1],c=faces[i+2]
      ab.subVectors(points[b],points[a]).cross(ac.subVectors(points[c],points[a]))
      if(ab.dot(normals[a])>=0||ab.dot(normals[b])>=0||ab.dot(normals[c])>=0)continue
      axis.copy(normals[a]).add(normals[b]).add(normals[c]).addScaledVector(ab,-3/ab.length()).normalize()
      da.subVectors(points[b],points[c]).cross(axis)
      db.subVectors(points[c],points[a]).cross(axis)
      dc.subVectors(points[a],points[b]).cross(axis)
      if(terminals.has(a))da.setScalar(0)
      if(terminals.has(b))db.setScalar(0)
      if(terminals.has(c))dc.setScalar(0)
      const sum=da.lengthSq()+db.lengthSq()+dc.lengthSq()
      const step=Math.min(.4,.01-ab.dot(axis)/(sum||1))
      points[a].addScaledVector(da,step);points[b].addScaledVector(db,step);points[c].addScaledVector(dc,step)
      folded=true
    }
    if(!folded)break
    for(const n of normals)n.setScalar(0)
    clearance.fill(Infinity)
    measure()
  }
  if(chart)for(const {rim,centre} of chart.values()){
    if(rim)for(const k of rim)normals[k].subVectors(points[k],centre)
  }
  const colors=[],scratch=new Color(),coords=[],direction=[],displacement=new Float32Array(points.length)
  const damp=new Color(0x48532d),pale=new Color(0xa6a477)
  for(let i=0;i<points.length;i++){
    const p=points[i],n=normals[i].normalize(),y=p.y
    const u=arc[i]??trunkU(p),along=run[i]??y,v=chartHeight(along,f.skin)
    const c=new Color(f.bark),d=grain(f,u,v,c),strength=clamp(radii[i]*6)
    if(!offline){
      // Fold the repeating upper chart per fragment. Folding vertices
      // first draws large chevrons where a triangle straddles the turn.
      coords.push([u,along< -barkOrigin?v:along])
      // The atlas resolves individual fissures. Interpolating a second
      // sample across coarse wood triangles prints large, unrelated stains.
      if(f.skin!=='scales')c.set(f.bark)
      if(f.skin==='plates')c.setScalar(.78)
    }
    // At the soil line keep the fissures in the relief map. Full
    // displacement on a shallow slope would lift buried bark back out.
    const collar=f.stem.roots||f.stem.cork
    const toe=collar?clamp((y/R-.24)/.19):1
    const margin=collar?clamp((Math.abs(y)/R-.04)/.1):1
    displacement[i]=d*strength*(.11*margin+.89*toe)
    if(offline)direction.push(n.clone())
    const shade=clamp(-n.x*.63+.36*noise(u*6,y*6)-Math.max(0,y)*.29)*clamp(.94+n.y)
    const moss=f.skin==='smooth'?f.moss*.13:f.moss
    if(chart)forkRain(c,u,y,roll,f,drips)
    else{
      c.lerp(damp,shade*moss*clamp(1.42-1.17*noise(12*u,v*8)))
      c.lerp(pale,shade*f.moss*clamp(7*(noise(24*u,27*v)-.73)))
    }
    if(y<1.38*R){
      // Keep weathering on the bark. Its edge climbs higher on the
      // shaded faces between crests and on upward-facing ledges.
      const base=clamp(1-y/(1.38*R))
      const margin=(y-bankHeight(f.stem,p))/R+.1*(noise(15*u,18*v)-.67)
      const contact=clamp(1-margin/.23)
      const pocket=clamp(.47-.34*n.x+.39*n.y+.54*(noise(4*u,5*v)-.5))
      const patch=clamp(5*(noise(9*u,11*v)+.28*noise(31*u,26*v)-.69))
      if(!chart){
        c.lerp(damp,base*pocket*patch*moss*.89)
        c.lerp(damp,.16*contact*f.moss)
      }
      c.multiplyScalar((1-.65*contact*contact)*(1-(f.skin==='diamonds'?.52:.16)*base))
    }
    c.multiplyScalar(1-(compression[i]??0)-(shelter[i]??0))
    if(breaks.has(i))c.lerp(new Color(0xbb8b57),breaks.get(i))
    colors.push(c)
    if(!offline)continue
    const du=(grain(f,u+.008,v,scratch.setScalar(1))-grain(f,u-.008,v,scratch.setScalar(1)))*32*strength
    const dv=(grain(f,u,v+.008,scratch.setScalar(1))-grain(f,u,v-.008,scratch.setScalar(1)))*32*strength
    n.addScaledVector(ab.set(-n.z,0,n.x),-du);n.y-=dv;n.normalize()
  }
  // Filter the height signal before moving the vertices. A single
  // undersampled fissure must not pull a point through its neighbours.
  const sum=new Float32Array(points.length),weight=new Float32Array(points.length)
  for(let i=0;i<faces.length;i++){
    const a=faces[i],b=faces[i%3===2?i-2:i+1]
    const w=1/(.00008+points[a].distanceToSquared(points[b]))
    sum[a]+=w*displacement[b];weight[a]+=w
  }
  for(let i=0;i<points.length;i++){
    // Measure the tightest incident triangle before splitting UV seams.
    // Limit the relief at a saddle without flattening the whole trunk.
    // On flat ground a ridge just under grade must not resurface as
    // an isolated fleck. With explicit offsets the host sets the grade.
    const height=f.rootOffsets?Infinity:Math.abs(points[i].y)*.8
    const safe=Math.min(height,.38*Math.sqrt(clearance[i]))
    const filtered=chart?Math.max(-safe,Math.min(safe,.15*displacement[i]+.28*sum[i]/weight[i])):
      Math.max(-safe,Math.min(safe,.68*displacement[i]+.32*sum[i]/weight[i]))
    if(offline)points[i].addScaledVector(direction[i],filtered)
    else coords[i].push(filtered)
  }
  const shoulders=collars?oakShoulders(points,faces,collars,divisions,radii):null
  return {points,normals,colors,faces,coords,grown,chart,shoulders,radii}
}
