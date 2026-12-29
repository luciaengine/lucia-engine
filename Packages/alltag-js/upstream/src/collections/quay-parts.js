import { Color } from 'three'
import { rnd, TAU, limit, smooth, noise } from '../skin.js'

// Water marks, rubbing and bruises of the quay collection.
const {sin,cos,abs,hypot}=Math
const band=(x,c,r)=>smooth(r,0,abs(x-c))
const peat=new Color(0x403528),reed=new Color(0xc79c69),algae=new Color(0x56532e)
const rubbed=new Color(0xb49873),grey=new Color(0x918675),russet=new Color(0x92502a)
const oil=new Color(0x522f1a),tar=new Color(0x463724),bruise=new Color(0x612b17)
const straw=new Color(0xceaa71),chalk=new Color(0xc3b89e),hemp=new Color(0x705238)
const dot=(x,y)=>Math.exp(-x*x-y*y)
const tide=(x,z,s)=>.061+.009*sin(33*x+15*z+s)+.0043*cos(81*z-46*x+s)
const noiseAt=(x,y,z,s,f)=>noise(x+.51*z+s,z*.34+y-.23*x+s*.41,f,f)

// Pigments are driven by local contact and abrasion, independent of the
// camera and host transform. Every released fruit keeps its own surface.
/** Ages the vertex colours of one skin where water, hands and bruises reach it. */
export function usage({id,name,rig,nu},g) {
  const {color,position:p,normal,uv}=g.attributes
  const seed=name==='fruit'?this.fruitSeed:this.seed,level=1-(1-this.level)**1.46
  const base=color.array,c=new Color(),was=new Color()
  const phase=rnd(seed,322)*TAU
  const r=.0333+.00165*rnd(seed,26)
  const a=phase+.72,h=.55*rnd(seed,23)-.32
  const side=rnd(seed,45)<.5?-1:1
  const mag=.20+.54*rnd(seed,43)
  const off=uv.getX(0)
  const head=id.startsWith('crossbit.'),sole=id.startsWith('sole.')
  const post=id.startsWith('post.'),joint=id.startsWith('ear.')||id.startsWith('knuckle')
  const bind=id.startsWith('grip'),root=id.startsWith('warp.')||id.startsWith('weft.')
  for(let i=0;i<p.count;i++){
    const x=p.getX(i),y=p.getY(i),z=p.getZ(i),ny=normal.getY(i)
    const n=noiseAt(x,y,z,phase,17),f=noiseAt(x,y,z,phase,109)
    const worn=.5+.62*n+.38*f
    c.fromArray(base,3*i)
    if(name==='oak'){
      const mark=tide(x,z,phase),wet=smooth(mark+.036,mark-.016,y)
      const splash=band(y,mark+.007*n,.022)*(.52+.70*f)
      const corner=post?smooth(.063,.079,Math.min(abs(x),abs(z))):0
      const angle=Math.atan2(x,z)
      // The two bearing tracks follow the pitch of the two wraps.
      const track=.148+.065*((angle/TAU+1)%1)/2
      const contact=post?Math.max(band(y,track,.020),band(y,track+.0325,.020)):0
      const bright=smooth(.20,1,contact)
      const groove=post?smooth(.075,.025,abs(y-.183)):0
      const end=id.includes('.end.')
      const sun=limit(.24+.42*ny+.24*worn+.1*Number(end))
      c.multiplyScalar(.81+.18*n+.18*f).lerp(grey,sun*.66)
      c.multiplyScalar(1-.48*wet).lerp(peat,.57*wet)
      c.lerp(algae,limit((wet*.47+splash*.51)*(.70+.62*n+.5*f)))
      c.lerp(chalk,limit(splash*.31))
      if(post){
        c.multiplyScalar(1-.35*groove-.28*band(y,.304,.027))
        c.lerp(rubbed,limit(bright*(.55+.28*worn)+.23*groove*corner))
        c.lerp(tar,.77*band(y,.35,.025)*smooth(.036,.004,abs(x)))
      }
      if(sole){
        const socket=band(hypot(abs(x)-.184,z),.018,.018)
        c.multiplyScalar(1-.55*socket-.48*dot(x/.108,z/.105))
        if(ny>.7)c.lerp(grey,.17*worn).lerp(peat,.13+.24*limit(.65+n-.29*cos(46*x-41*z)))
      }
      if(head){
        const rub=band(abs(x),.135,.059)*(.8-.5*ny)
        c.lerp(oil,limit(rub*.56)).lerp(rubbed,limit(rub*(.13+.48*f)))
        c.multiplyScalar(1-.32*band(abs(x),.087,.026))
      }
      if(id.includes('lock.')||id.includes('key.')||id.startsWith('end.check.'))c.multiplyScalar(.53)
    }else if(name==='hemp'){
      const length=(uv.getX(i)-off)*.28/.45
      const a=TAU*(i%(nu+1))/nu
      const ridge=.5+.5*cos(3*(a-length*TAU/.105))
      const tracked=.5+noise(length+.3,phase,5,4)
      const soak=limit(.9*smooth(.031,.002,y)+.32*n+.41*(tracked-.5))
      const dirt=limit(.12+.46*(1-ridge)+.31*soak+.28*f)
      const wrapped=smooth(.103,.146,y)*smooth(.26,.205,y)
      const salt=ridge*smooth(.05,.46,f+.32*n)
      if(id==='three.lay'){
        c.multiplyScalar(.87+.22*f+.07*sin(42*length+phase))
        c.lerp(hemp,.25+.14*tracked).lerp(tar,dirt).multiplyScalar(1-.36*soak)
        c.lerp(straw,limit((.36*wrapped+.31*salt+.20*tracked)*ridge))
        c.multiplyScalar(1-.44*wrapped*smooth(.102,.08,Math.max(abs(x-.74),abs(z))))
      }else if(id.startsWith('cut.'))c.lerp(grey,.46).multiplyScalar(.60+.25*worn)
      else c.lerp(tar,.59).multiplyScalar(.61+.29*worn)
    }else if(name==='willow'){
      const bow=rig==='bail',edge=limit(.5+.5*ny)
      const wet=bow?0:smooth(.071+.018*n,.004,y)
      const hand=bow?band(x,0,.088):smooth(.129,.166,y)*(.4+.55*band(x,0,.11))
      const foot=id==='foot'?1:0
      const abrasion=limit(.14+.24*edge+.41*f+.24*n)
      const warp=sin(402*x+231*z+103*y+phase)
      const juice=root?dot((x+.024)/.058,(z-.025)/.043)+.6*dot((x-.073)/.043,(z+.04)/.029):0
      c.multiplyScalar(.76+.18*n+.13*f+.04*warp)
      c.lerp(peat,limit(wet*(.46+.33*worn)+.27*foot+.49*juice))
      c.lerp(oil,limit(.56*hand+.37*Number(joint)+.28*juice))
      c.multiplyScalar(1-.34*wet-.36*hand-.23*Number(joint))
      c.lerp(reed,limit((bind?.37:.25)*abrasion*edge+.16*hand*band(x,-.017,.041)*edge))
      if(joint)c.lerp(peat,.4*band(y,.158,.035))
    }else if(name==='fruit'){
      if(id.endsWith('peel')){
        const X=x/r,Y=y/r,Z=z/r,R=hypot(X,Z)
        const b=noise(X*.4+phase+Y*.23,Z*.57+Y*.54,9,13)
        const mottling=noiseAt(x,y,z,phase,316)
        // Russeting gathers around the stalk. A small pressure mark is
        // strongest on one cheek, with a much slighter rub at the base.
        const shoulder=smooth(.74,.08,R)*smooth(.32,.68,Y)
        const cup=smooth(.71,.10,R)*smooth(-.36,-.79,Y)
        const scar=dot((X-sin(a)+.045*b)/.239,(Z-cos(a))/.235)*band(Y,h+.051*b,.33)*(.89+.57*mottling+.29*b)
        const bruise2=dot((X+.64*side)/.25,(Y+.47)/.24)*smooth(.39,.66,Z)
        const bloom=limit(.07+.07*b+.11*mottling+.07*cup)
        c.multiplyScalar(.89+.11*b+.14*mottling).lerp(grey,bloom)
        c.lerp(russet,limit(shoulder*(.90+1.65*b+1.2*mottling)+.43*cup+.48*smooth(.28,.50,mottling+.23*b)))
        c.lerp(bruise,limit(scar*(.54+.62*mag+.5*b)+bruise2*mag*.78))
        c.lerp(peat,limit(.37*cup+.10*band(Y,-.66,.25)*worn))
        c.multiplyScalar(1-.32*scar-.18*shoulder-.19*cup)
      }else c.lerp(peat,.28).multiplyScalar(.68+.24*worn)
    }
    was.fromArray(base,3*i).lerp(c,level).toArray(base,3*i)
  }
}
