import {blade,tuft,floret,planeFrame,fanLeaf,berry} from './botany.js'

const pi=Math.PI,turn=pi*2,golden=2.39996323

export function gardenFlowerShape(kind,b,rng,h,variant=0){
  if(kind==='lavender')return lavender(b,rng,h,variant)
  if(kind==='shrubRose'||kind==='redCurrant')return shrub(b,rng,h,variant,kind==='shrubRose')
  if(kind==='calendula'||kind==='dahlia')return border(b,rng,h,variant,kind==='dahlia')
  return balcony(b,rng,h,variant,kind)
}

// The upper pair carry a longer, cupped lip. A second, smaller set of
// petals opens out of the same throat only on the double blooms.
const upper=[[.55,-.48],[.94,-.39],[1.046,-.06],[.96,.32],[.55,.47]]
const lower=[[.62,-.54],[1,-.23],[.98,.24],[.57,.54]]
const short=[[.72,-.55],[1.04,.01],[.69,.55]]
const curled=[[.31,-.315],[.67,-.488],[.964,-.34],[1.048,-.067],[1.014,.06],
  [1,.228],[.835,.424],[.564,.457],[.302,.302]]
function petal(b,p,frame,r,angle,mat,level,outline,inner=false){
  const {n,ray}=frame,d=ray(angle),edge=ray(angle+pi*.5)
  const lean=.153*Math.sin(angle*3.1)
  const cup=(inner?.32:.163)+.117*Math.sin(angle*2.7+.61)
  const lift=inner?.321:.0
  const k=b.point(p,n,mat,0,0,.319,p,level,.23)
  let last
  for(const [t,s] of outline){
    const height=lift*t+cup*t*t+.36*s*s+lean*t*s
    const v=p.clone().addScaledVector(d,r*t).addScaledVector(edge,r*s).addScaledVector(n,r*height)
    const face=n.clone().addScaledVector(d,-lift-2*cup*t-lean*s)
      .addScaledVector(edge,-.72*s-lean*t).normalize()
    const j=b.point(v,face,mat,t,s*2,.41+.729*t,p,level,.23)
    if(last!==undefined)b.triangle(k,last,j,level)
    last=j
  }
}

// Orient each anther to the floret. The central style stays visible in
// the middle tier while the outer filaments retract into the receptacle.
function pollen(b,p,{n,ray},size,phase,eye,tier){
  for(let i=0;i<5;i++){
    const angle=phase+i*golden,level=i?2:Math.max(1,tier)
    const spread=i?.114+.041*Math.cos(angle):0
    const height=i?.19+.034*Math.sin(angle):.221
    const width=i?.058:.079
    const d=ray(angle)
    const end=p.clone().addScaledVector(d,spread*size).addScaledVector(n,height*size)
    const base=b.point(p,p.clone().sub(end).normalize(),eye,0,0,.29,p,level,.23)
    const tip=i?base:b.point(end.clone().addScaledVector(n,width*size),n,eye,1,0,1.08,p,level,.23)
    for(let j=0;j<3;j++){
      const side=ray(angle+j*turn/3),v=end.clone().addScaledVector(side,width*size)
      b.point(v,side.addScaledVector(n,.22).normalize(),eye,.82,0,.84,p,level,.23)
    }
    for(let j=0;j<3;j++){
      const u=tip+1+j,v=tip+1+(j+1)%3
      b.triangle(base,v,u,level)
      if(!i)b.triangle(tip,u,v,level)
    }
    if(i)b.triangle(base+1,base+2,base+3,level)
  }
}

function pelargoniumHead(b,h,center,r,normal,colors,level,phase){
  const {paint,flower}=h,{n,ray}=planeFrame(h,normal)
  const eye=paint(0xffcb93,0x90472c,.59,flower)
  const base=center.clone().addScaledVector(n,-r*.09)
  tuft(b,h,base,.63*r,.53*r,colors[0],level,phase,7)
  for(let i=0;i<9;i++){
    const a=phase+i*golden,spread=i===0?0:i<6?.61:.82
    const tier=i<6?level:Math.max(level,i<8?1:2)
    const p=center.clone().addScaledVector(ray(a),r*spread).addScaledVector(n,r*(i===0?.45:i<6?.24:.01))
    const face=n.clone().addScaledVector(ray(a),spread*.94).normalize()
    const size=r*(i<6?.48:.35)
    const disc=planeFrame(h,face)
    for(let j=0;j<5;j++){
      const angle=turn*j/5+a
      const length=size*(j<2?1.06:.86)*(.984+.071*Math.sin(angle*1.72))
      const mat=colors[(j===2||i%3===0)?1:0]
      const outline=tier===2?curled:j<2?upper:j===2?lower:short
      petal(b,p,disc,length,angle,mat,tier,outline)
    }
    if(i<6&&i%3!==2)for(let j=0;j<3;j++){
      petal(b,p,disc,size*(.628+.091*j),a+.52+j*turn/3,colors[j%2],2,curled,true)
    }
    pollen(b,p,disc,size,a,eye,tier)
  }
}

function nasturtiumHead(b,h,center,r,normal,colors,tier,phase){
  const {paint,flower}=h,{n,ray}=planeFrame(h,normal)
  const throat=paint(0xa63616,0x853724,.52,flower),anther=paint(0xffd66a,0xc89042,.71,flower)
  const tail=center.clone().addScaledVector(n,-r*.83)
  b.stalk([tail,center],[.0014,r*.27],colors[0],tier,5,.22,center)
  for(let i=0;i<5;i++){
    const a=turn*i/5+phase,d=ray(a).addScaledVector(n,i<2?.08:.3).normalize()
    b.petal(center,d,n,r*(i<2?1.14:.94),colors[i<2?0:1],tier,.22,center)
    const vein=center.clone().addScaledVector(d,r*.52).addScaledVector(n,r*.083)
    b.thread(center,vein,.0037,a,throat,Math.max(1,tier),.22,.21,center)
  }
  tuft(b,h,center.clone().addScaledVector(n,.005),.007,.007,anther,tier,phase,5,.22)
}

function balcony(b,rng,h,v,kind){
  const {vec,paint,step,leaf,flower,direction}=h
  const trail=kind==='trailingPelargonium',orange=kind==='nasturtium'
  const root=vec(),up=vec(0,1,0),stem=paint(0x648047,0x886b3c,.42)
  const tones=orange?[0x519046,0x609548,0x428252]:[0x305b31,0x517c38,0x4a793d]
  const leaves=tones.map(c=>paint(c,0x968150,.73,leaf))
  const band=paint(0x434d28,0x76513b,.68,leaf)
  const palette=orange?[0xe7611e,0xff9f28]:trail?
    [[0xc53333,0xea6854],[0xbd2736,0xe44945],[0xd6454c,0xf17275]][v]:
    [[0xc33f52,0xf08b90],[0xc03033,0xdf5942],[0xe67b80,0xffb4a1]][v]
  const colors=palette.map(c=>paint(c,0x91513e,.82,flower))
  const phase=v*.61+1.14
  const stems=trail?5:orange?4:6
  const rim=orange?{lobes:0}:{lobes:5,pleat:.112}
  for(let i=0;i<stems;i++){
    const hanging=trail&&i!==1||orange&&i===0
    const q=(i/(stems-1)-.5)*2
    const a=phase+golden*i+(rng()-.5)*.24
    const d=direction(a)
    let path
    if(hanging){
      // Climb clear of the rim, then fall in loose curves along its face.
      const x=q*.133,drop=(orange?.15:.138+.174*rng())*(i===2?1.12:.9)
      const reach=.17+.045*rng()
      path=[root,vec(x*.38,.073,.064),vec(x*.76,.099+.047*rng(),.115),
        vec(x*.88,.079,reach),vec(x,.011,reach+.028),
        vec(x+.034*Math.cos(a),-drop*.32,reach+.037),
        vec(x+.042*Math.cos(a+1.5),-drop*.67,reach+.056),
        vec(x+.047*Math.cos(a+2.6),-drop,reach+.063)]
    }else{
      const height=(trail?.163:orange?.19:.213)+.066*rng()
      const span=.055+.052*rng()
      path=[root]
      for(let j=1;j<=6;j++){
        const t=j/6
        path.push(step(root,d,span*(1.31*t-.31*t*t),height*t,.027*Math.sin(t*3+i)-.027*Math.sin(i)))
      }
    }
    b.stalk(path,path.map((_,j)=>.0052-.0035*j/(path.length-1)),stem,0,3)
    for(let j=1;j<path.length;j++){
      const p=path[j],tone=leaves[(i+j+v)%3],t=j/(path.length-1)
      const angle=hanging?(j%2?.13:pi-.13)+.34*Math.sin(i+j):a+j*golden
      const len=.027+.029*rng()
      const center=step(p,direction(angle),len,(rng()-.22)*.039)
      center.z+=hanging?.035:.011
      const tilt=(hanging&&j>=3?.99:.29)+.38*rng()
      const n=vec(.44*Math.cos(angle),Math.cos(tilt),Math.sin(tilt)+.38*Math.sin(angle)).normalize()
      const radius=(orange?.073:trail?.068:.073)*(1-.29*t)*(.93+.24*rng())
      const tier=j%3===1&&i%2?1:0,stamp=b.mark()
      b.thread(p,center,.0042,angle+pi*.5,stem,tier,-.2,.69,p)
      fanLeaf(b,h,center,n,radius,tone,tier,angle,{...rim,band:!trail&&!orange&&j%3===0?band:null,
        fold:.21+.17*rng(),teeth:orange?.03:.091,count:orange?11:15})
      b.attach(stamp,tier,p)
      if(hanging&&j>2){
        const trailingLeaf=b.mark()
        const extra=p.clone().lerp(center,-.58).addScaledVector(up,-.021+.025*rng())
        extra.z+=.033
        b.thread(p,extra,.0038,angle+pi*.5,stem,1,-.2,.53,p)
        fanLeaf(b,h,extra,n.clone().addScaledVector(d,-.64),radius*.93,leaves[(i+j)%3],
          1,a,{...rim,fold:.28})
        b.attach(trailingLeaf,1,p)
      }else if(j%2===1){
        const extra=p.clone().lerp(center,.22).addScaledVector(up,.025)
        fanLeaf(b,h,extra,n.clone().addScaledVector(d,-.52),radius*.78,leaves[(i+j)%3],2,a,orange?rim:{...rim,count:30})
      }
    }
    const count=hanging&&i%2===0?2:1
    for(let j=0;j<count;j++){
      const origin=path[hanging?j?path.length-2:3:path.length-1]
      const normal=vec(.68*Math.sin(i*2.35+v),hanging?.47:.79,1).normalize()
      const height=hanging?.047+.046*rng():.049+.04*rng()
      const center=step(origin,direction(a),.02,height)
      center.z+=hanging?.082:.057
      if(j)center.y-=.036
      const bend=origin.clone().lerp(center,.57);bend.y+=.018
      const tier=i%3===1?1:0,stamp=b.mark()
      b.stalk([origin,bend,center],[.0025,.0019,.001],stem,tier,3,.12)
      if(orange)nasturtiumHead(b,h,center,.043+.011*rng(),normal,colors,tier,a)
      else pelargoniumHead(b,h,center,(trail?.051:.057)*(.91+.17*rng()),normal,colors,tier,a)
      b.attach(stamp,tier,origin)
    }
  }
}

function lavender(b,rng,h,v){
  const {vec,paint,direction,step,leaf,flower}=h
  const root=vec(),wood=paint(0x7d6745,0x68472c,.2),stalk=paint(0x809253,0x9b8651,.36)
  const greens=[0x577861,0x78966d,0x8caa86,0x698865].map(c=>paint(c,0x89895e,.76,leaf))
  const violet=paint([0x563697,0x513d99,0x7450a3][v],0x725884,.79,flower)
  const lilac=paint([0x9b6bca,0x8d79db,0xb28eda][v],0x916588,.85,flower)
  const calyx=paint(0x564578,0x79704e,.47,flower)
  const phase=.58*v+.79
  function spray(base,a,len,rise,w,mat,level){
    const d=direction(a),side=vec(-d.z,0,d.x)
    const n=vec(-rise*d.x,len,-rise*d.z).normalize()
    const mid=step(base,d,len*.53,rise*.59+len*.17)
    const tip=step(base,d,len,rise)
    const k=b.point(base,n,mat,0,0,.61,base,level,-.2)
    for(const sign of [-1,1]){
      const p=mid.clone().addScaledVector(side,sign*w)
      b.point(p,n.clone().addScaledVector(side,.4*sign).normalize(),mat,.52,sign,.95,base,level,-.2)
    }
    b.point(tip,n,mat,1,0,1.13,base,level,-.2)
    const fold=mid.clone();fold.y+=w*.41
    b.point(fold,n,mat,.63,0,1.13,base,level,-.2)
    for(const [l,r] of [[0,1],[1,3],[3,2],[2,0]])b.triangle(k+4,k+l,k+r,level)
  }
  // Short, woody forks support a broad mound. The inside of the mound is
  // made of folded sprays. Narrow opposite leaves break its silhouette.
  for(let i=0;i<22;i++){
    const stamp=b.mark(),a=phase+i*golden,d=direction(a)
    const outer=Math.sqrt((i+.5)/22),level=i%3===2?1:0
    const base=step(root,d,.098*outer,.049+.033*rng())
    const end=step(root,d,.223*outer,.26-.124*outer*outer+.044*rng())
    const bend=base.clone().lerp(end,.49)
    bend.y+=.038
    const start=step(root,d,.039*outer,-.004)
    b.stalk([start,base,bend,end],[.009,.0063,.004,.0024],i%3?wood:stalk,level,3)
    for(let j=0;j<20;j++){
      const side=j%2?1:-1,offset=.17+1.24*rng()
      const p=base.clone().lerp(end,.017+j*.048)
      const tier=j%3===0?level:Math.max(level,j%3===1?1:2)
      const rise=.032+.067*rng()-.074*outer*(1-j/20)
      spray(p,a+side*offset,.049+.078*rng(),rise,tier?.009:.017,greens[(j+i)%4],tier)
      if(j%2===1){
        const az=a-side*(1.11+.42*rng())
        spray(p,az,.051+.047*rng(),rise*.87,.0097,greens[(i+j+1)%4],Math.max(level,j%3?1:0))
      }
    }
    const tip=step(root,d,(.227+.098*rng())*outer,.568-.127*outer**2+.149*(rng()-.46),.056*Math.cos(i))
    const lower=end.clone().lerp(tip,.63+.075*rng())
    b.stalk([end,lower,tip],[.0025,.0019,.001],stalk,level,3)
    for(let j=0;j<3;j++){
      const p=end.clone().lerp(lower,(j+1)*.177)
      for(const sign of [-1,1])spray(p,a+sign*1.35,.032,.035,.0065,greens[(i+j)%4],1)
    }
    for(let j=0;j<7;j++){
      const q=lower.clone().lerp(tip,(j+.46)/7)
      const tier=Math.max(level,j%2?1:0),angle=a+j*golden
      const size=(.009+.0032*rng())*(1-.53*(j/7)**3)
      tuft(b,h,q,size,size*1.28,j===6?calyx:violet,tier,angle,5)
      const point=step(q,direction(angle),size*.81,size*.35)
      tuft(b,h,point,size*.7,size*.77,lilac,Math.max(1,tier),angle,4)
      if(j%2===0)floret(b,h,point,direction(angle),size*1.02,lilac,2,angle,null,4)
      if(j<5){
        const side=step(q,direction(angle+pi),size*.73,size*.3)
        tuft(b,h,side,size*.78,size*.61,j%2?lilac:violet,1,angle,4)
      }
    }
    b.attach(stamp,level,start)
  }
}

function basket(b,h,base,normal,radius,colors,level,phase,double){
  const {paint,flower}=h,{n,ray}=planeFrame(h,normal)
  const ocher=paint(double?0xe7a342:0xac5516,0x904832,.49,flower)
  const gold=paint(0xffc337,0xb77331,.76,flower)
  const face=base.clone().addScaledVector(n,radius*.14)
  const layers=double?5:3
  for(let ring=0;ring<layers;ring++){
    const count=double?12-ring:15-ring*3
    const lift=double?.03+.39*ring:-.19+.28*ring
    const length=radius*(1-(double?.132:.23)*ring)
    const tier=Math.max(level,ring===0?0:ring===1||double&&ring===3?1:2)
    for(let i=0;i<count;i++){
      const a=turn*i/count+phase+ring*.36
      const dir=ray(a).addScaledVector(n,lift+.086*Math.sin(i*2.7+phase)).normalize()
      const color=colors[(ring+(i%6===0?1:0))%colors.length]
      const anchor=base.clone().addScaledVector(n,ring*radius*.072)
      b.petal(anchor,dir,n,length*(.94+.08*Math.sin(1.71*i)),color,tier,.29,base,tier!==2)
    }
  }
  tuft(b,h,face,radius*.306,radius*.23,ocher,level,phase,8,.29)
  for(let j=0;j<13;j++){
    const center=face.clone().addScaledVector(ray(j*golden),radius*.247).addScaledVector(n,radius*.13)
    tuft(b,h,center,radius*.067,radius*.095,gold,2,j,4,.29)
  }
}

function border(b,rng,h,v,double){
  const {vec,direction,step,paint,leaf,flower,grain}=h
  const stem=paint(double?0x487034:0x728a3d,0x977738,.4)
  const bud=paint(0x708036,0x895f33,.42,grain)
  const greens=(double?[0x346436,0x538134,0x40733c]:[0x5d8436,0x749d3f,0x85a743]).map(c=>paint(c,0x98814a,.74,leaf))
  const palette=double?[[0xa51d41,0xe74154,0xc52948],[0x9f245e,0xe36c87,0xcb3b65],[0xdc4137,0xee7573,0xba2429]][v]:
    [[0xffab22,0xf48211],[0xef7714,0xff9326],[0xfbb824,0xffce3e]][v]
  const colors=palette.map(c=>paint(c,0x9e5323,.84,flower))
  const root=vec(),phase=.51+v*.74,height=double?.81:.43
  for(let i=0;i<(double?7:6);i++){
    const a=phase+i*golden,d=direction(a)
    const span=(i===0?.025:.112+.084*rng())*(double?1.09:.69)
    const rise=height*(i===0?.94:.58+.29*rng())
    const top=step(root,d,span,rise,.032*Math.sin(i+v))
    const tier=i<4?0:i===4?1:2,stamp=b.mark()
    const path=[root]
    for(let k=1;k<6;k++){
      const t=k/6
      path.push(step(root,d,span*(1-(1-t)**1.43),rise*t,.034*Math.sin(i+v)*t))
    }
    path.push(top)
    b.stalk(path,path.map((p,j)=>(double?.0074:.0049)*(1-j*.111)),stem,tier,3)
    for(let j=1;j<=4;j++){
      const origin=path[j],len=height*(.18+.035*rng())*(1.3-.125*j)
      for(const sign of [-1,1]){
        const theta=a+sign*(.53+.21*j)+j*.66
        const part=Math.max(tier,sign===1||j===1?0:1),leafStart=b.mark()
        const pole=direction(theta)
        const hinge=step(origin,pole,len*.29,len*.24)
        b.thread(origin,hinge,.0039,theta+pi*.5,stem,part,-.2,.53,origin)
        blade(b,h,hinge,theta,len,len*(.16-.43*rng()),len*(double?.58:.57),greens[(i+j)%3],
          part,len*.27,theta,double?.133:.035,part?6:4)
        if(double)for(const s of [-1,1]){
          blade(b,h,hinge,theta+s*.92,len*.63,len*.03,len*.39,greens[(i+j+1)%3],
            Math.max(part,1),len*.173,theta+.2*s,.151,5)
        }
        b.attach(leafStart,part,origin)
      }
    }
    const r=(double?.092:.046)*(.89+.18*rng())
    if(i===5){
      berry(b,h,top,r*.35,1.42,bud,tier,.14)
      b.attach(stamp,tier,root)
      continue
    }
    const normal=direction(a);normal.y=.53+.76*rng()
    if(i===0)normal.set(.26,.64,.78)
    const face=normal.normalize()
    tuft(b,h,top,r*.32,r*.21,greens[0],tier,phase,6,-.18)
    basket(b,h,top,face,r,colors,tier,phase,double)
    b.attach(stamp,tier,root)
  }
}

function roseBloom(b,h,base,normal,r,colors,tier,phase){
  const {paint,flower}=h,{n,ray}=planeFrame(h,normal)
  const pollen=paint(0xffbf4b,0x96673b,.56,flower)
  for(let j=0;j<3;j++){
    const count=j===2?4:5
    for(let i=0;i<count;i++){
      const a=i*turn/count+phase+.62*j
      const d=ray(a).addScaledVector(n,.13+.38*j+.11*Math.cos(i*3+phase)).normalize()
      const origin=base.clone().addScaledVector(n,.056*r*j)
      b.petal(origin,d,n,r*(1-.18*j),colors[(i+j)%3],Math.max(tier,j===2?1:0),.26,base)
    }
  }
  const center=base.clone().addScaledVector(n,r*.41)
  tuft(b,h,center,r*.216,r*.149,pollen,tier,phase,7,.26)
  for(let i=0;i<11;i++){
    const p=center.clone().addScaledVector(ray(i*golden),r*.235)
    tuft(b,h,p,r*.067,r*.073,pollen,2,i,4,.26)
  }
}

function currantSpray(b,h,joint,d,v,tier,phase,ripening){
  const {paint,step,direction,pod,flower}=h
  // One clock per raceme controls ripening and harvest, including its
  // pedicels. The cane and the dormant bud belong to the woody scaffold.
  const link=paint(0x86a33c,0x974d23,.37,pod)
  const flesh=paint([0xaac755,0x98c440,0xb7d15e][v],0xe00e25,.82,pod)
  const scar=paint(0x665637,0x561820,.29,pod)
  const bloom=paint(0xc5c877,0xd4a180,.64,flower)
  let last=joint
  const n=8+v
  for(let j=0;j<n;j++){
    const t=(j+1)/n,theta=phase+j*golden
    const p=step(joint,d,.032*t+.009*Math.sin(pi*t),-.183*t,.019*Math.sin(t*2.7))
    const offset=direction(theta)
    const center=step(p,offset,.017+.005*Math.cos(j),-.009)
    const level=Math.max(tier,j%4===3?1:0)
    b.stalk([last,p],[.00159,.00148],link,tier,3,ripening,joint)
    b.stalk([p,center],[.00128,.00104],link,level,3,ripening,joint)
    const radius=.0168*(1-.20*t)*(.93+.12*Math.sin(j+phase))
    berry(b,h,center,radius,1.04,flesh,level,ripening,joint,tier===2?14:tier===1?10:7)
    const style=step(center,offset,radius*.14,-radius*1.04)
    tuft(b,h,style,radius*.174,radius*.13,scar,2,theta,5,ripening,joint)
    if(j%2===0)floret(b,h,p,offset,.0086,bloom,2,phase,null,5,.15)
    last=p
  }
}

function shrub(b,rng,h,v,rose){
  const {vec,paint,step,direction,leaf,flower,pod,grain}=h
  const bark=paint(rose?0x5b6331:0x684a2e,0x68412a,.25)
  const twig=paint(rose?0x78813b:0x77693e,0x775134,.31)
  const terminal=paint(0x8a6c38,0x654329,.38,grain)
  const hip=paint(0xb56321,0xc4321c,.64,pod)
  const greens=(rose?[0x294e26,0x416934,0x527335,0x5d8747]:[0x356432,0x548035,0x5f973a,0x497638])
    .map(c=>paint(c,0xa28237,.74,leaf))
  const colors=[[0xe68487,0xffbbad,0xb63b59],[0xbe3753,0xe76576,0xf78e8b],[0xe48289,0xe95572,0xffc7b1]][v]
    .map(c=>paint(c,0xb56853,.79,flower))
  const height=rose?.88:1.10,phase=.42+.31*v,root=vec()
  const count=rose?9:10
  for(let i=0;i<count;i++){
    const a=phase+i*golden+.27*rng(),d=direction(a)
    const span=(.096+.28*Math.sqrt(i/count))*height
    const rise=height*(.98-.43*(i/count)**1.39-.16*rng())
    const tier=i%4===3?1:0,stamp=b.mark()
    const path=[root]
    for(let j=1;j<=6;j++){
      const t=j/6
      path.push(step(root,d,span*(.7*t+.3*t*t),rise*t+.063*Math.sin(t*pi),.058*Math.sin(t*5+a)*t))
    }
    b.stalk(path,path.map((p,j)=>(.012+.004*(i%2))*(1-.132*j)),bark,tier,4)
    for(let j=1;j<=5;j++){
      const p=path[j],theta=a+(j%2?.97:-1.12),out=direction(theta)
      const reach=(.108+.093*rng())*height
      const end=step(p,out,reach,.094+.068*rng(),.025)
      const mid=p.clone().lerp(end,.58);mid.y-=.03
      const level=Math.max(tier,j%3===0?1:0),twigStart=b.mark()
      b.stalk([p,mid,end],[.0044,.003,.0018],twig,level,3)
      tuft(b,h,end,.0058,.012,terminal,level,theta,4,-.17)
      if(rose&&j%2===1){
        const barb=step(p,out,-.017,-.015)
        b.stalk([p,barb],[.0036,.00034],twig,2,3)
      }
      const mass=(.94+.16*rng())*height
      for(let k=0;k<4;k++){
        const angle=theta+(k===0?.12:k===1?1.27:k===2?-1.31:2.08)
        const branch=k===0?end:k===1?mid:k===2?mid.clone().lerp(end,.53):p
        const pigment=greens[(i+j+k)%4]
        const leafTier=Math.max(level,k<2?0:k<3?1:2),leafStart=b.mark()
        const ray=direction(angle)
        if(rose){
          const hinge=step(branch,ray,.046*mass,.026*mass)
          b.thread(branch,hinge,.003,angle+pi*.5,twig,leafTier,-.2,.65,branch)
          for(let l=-1;l<=1;l++){
            const start=l?branch.clone().lerp(hinge,.73):hinge
            const length=(l?.075:.097)*mass
            blade(b,h,start,angle+1.07*l,length,.037*mass*(rng()-.52),length*.58,
              l?pigment:greens[(i+j+1)%4],leafTier,.027*mass,angle+l,.109,leafTier?5:3)
          }
        }else{
          const base=step(branch,ray,.048*mass,.021*mass)
          b.thread(branch,base,.0027,angle+pi*.5,twig,leafTier,-.2,.59,branch)
          const normal=ray.clone().multiplyScalar(.41+.59*rng())
          normal.y=.62+.5*rng()
          fanLeaf(b,h,base,normal,.079*mass,pigment,leafTier,angle,
            {lobes:5,fold:.32,point:.11,teeth:.093,count:leafTier?20:12})
        }
        b.attach(leafStart,leafTier,branch)
      }
      if(!rose&&j===4&&i!==1){
        const point=step(end,d,.092,-.002)
        b.stalk([end,point],[.0023,.00163],twig,level,3)
        const cluster=i===8||i===5?2:i===2||i===6?1:tier
        const base=b.mark()
        currantSpray(b,h,point,d,v,cluster,a,.19+(i*7%11)*.047)
        b.attach(base,cluster,point)
      }
      if(rose&&(j===2||j===4)&&i%2===0){
        const center=step(end,out,.012,.014)
        berry(b,h,center,.019,1.31,hip,level,.31+.017*i,end,6)
      }
      b.attach(twigStart,level,p)
    }
    const tip=path.at(-1)
    if(rose&&i!==2&&i!==7){
      const n=d.clone();n.y=.4+.81*rng()
      roseBloom(b,h,tip,n,.073+.022*rng(),colors,tier,phase+i)
    }else{
      tuft(b,h,tip,.008,.015,terminal,tier,phase,5,-.2)
      if(rose)berry(b,h,tip,.021,1.44,hip,tier,.46,tip)
    }
    b.attach(stamp,tier,root)
  }
}
