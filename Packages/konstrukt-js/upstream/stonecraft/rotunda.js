import { Color, Vector3 } from 'three';
import { assembler, clamp, dimension, hash } from './solid.js';

const TAU=2*Math.PI;
const stoneTones={limestone:0xe1d6be,sandstone:0xcfa17a};
const direction=a=>({x:Math.cos(a),y:0,z:Math.sin(a)});
const onCircle=(c,r,a,y)=>({x:c.x+r*Math.cos(a),y,z:c.z+r*Math.sin(a)});
const shade=(seed,range=.11)=>1+range*(hash(seed)/4294967296-.5);
const rise=.165, tread=.345;

// Specify the floor, shaft bearings, clearance and planting guides once.
// A half-bay rotation keeps the entrance centred for every column count.
function layout(points,o,ground) {
  if(points.length!==2)throw new RangeError('Give the rotunda a centre and one entrance direction.');
  const [center,handle]=points, dx=handle.x-center.x, dz=handle.z-center.z;
  if(Math.hypot(dx,dz)<1e-6)throw new RangeError('Move the entrance handle away from the centre.');
  const {columns:count=8,steps=2,stone='limestone',roof='verdigris',detail='full',seed=1}=o;
  if(![6,8,10].includes(count))throw new RangeError('Choose 6, 8 or 10 columns.');
  if(![1,2,3].includes(steps))throw new RangeError('Choose one to three steps.');
  if(!Object.hasOwn(stoneTones,stone))throw new RangeError('Choose limestone or sandstone.');
  if(!['none','slate','verdigris'].includes(roof))throw new RangeError('Choose no roof, slate or verdigris.');
  if(!['full','low'].includes(detail))throw new RangeError('Choose full or low detail.');
  const radius=dimension(o.radius,2.25,1.65,4.5),height=dimension(o.height,2.55,2,3.8);
  const angle=Math.atan2(dz,dx), pitch=TAU/count, span=2*radius*Math.sin(pitch/2);
  const bearing=Math.min(.315,Math.max(height*.102,radius*.057),(span-.68)/2);
  const deckRadius=radius+bearing+.135,outerRadius=deckRadius+tread*(steps-1);
  const segments=count*16;
  const level=(p)=>ground(p.x,p.z);
  const edge=Array.from({length:segments},(_,i)=>onCircle(center,outerRadius-.018,angle+i*TAU/segments,0));
  const contact=edge.map(p=>({...p,y:level(p)}));
  const terrain=contact.map(p=>p.y);
  terrain.push(level(center));
  for(let i=0;i<segments;i++)terrain.push(level(onCircle(center,outerRadius,angle+i*TAU/segments,0)));
  const rings=Math.ceil(outerRadius/.28);
  for(let i=1;i<rings;i++) {
    const n=Math.ceil(segments*i/rings);
    for(let j=0;j<n;j++)terrain.push(level(onCircle(center,outerRadius*i/rings,angle+j*TAU/n,0)));
  }
  const axes=Array.from({length:count},(_,i)=>angle+(i+.5)*pitch);
  for(const a of axes)terrain.push(level(onCircle(center,radius,a,0)));
  const base=Math.min(...terrain)-.1, datum=Math.max(...terrain);
  const stepHeights=Array.from({length:steps},(_,i)=>datum+rise*(i+1));
  const stepRadii=stepHeights.map((_,i)=>deckRadius+tread*(steps-i-1));
  const deckY=stepHeights.at(-1), origin={...center,y:deckY};
  const geometry={center:origin,radius,deckRadius,outerRadius,stepRadii,height,roof,stone,entrance:direction(angle)};
  const plan={kind:'rotunda',anchors:points,closed:false,parts:[],detail,seed,deckY,stepHeights,rotunda:geometry,
    surfaces:[],columns:[],guides:[],connectors:[],footings:contact.map(position=>({position,embed:position.y-base}))};
  const perimeter=(r,y)=>Array.from({length:segments},(_,i)=>onCircle(center,r,angle+i*TAU/segments,y));
  for (const [j,y] of stepHeights.entries()) {
    const outer=perimeter(stepRadii[j],y);
    if(j===steps-1) {
      plan.surfaces.push({id:'deck',role:'deck',points:outer.reverse()});
      continue;
    }
    const inner=perimeter(stepRadii[j+1],y);
    for(let i=0;i<segments;i++) {
      const k=(i+1)%segments;
      plan.surfaces.push({id:'step-'+(j+1)+'-'+i,role:'step',points:[inner[i],inner[k],outer[k],outer[i]]});
    }
  }

  const shaftBase=deckY+height*.094, shaftTop=deckY+height*.882;
  const shaft=[[.69,0],[.69,.2],[.664,.5],[.621,.8],[.59,1]]
    .map(([r,t])=>[r*bearing,shaftBase+t*(shaftTop-shaftBase)]);
  for(const [i,a] of axes.entries()) {
    const id='column-'+(i+1), position=onCircle(center,radius,a,deckY);
    plan.columns.push({id,position,radius:bearing,height});
    plan.guides.push({id,radius:.012,points:shaft.slice(1,-1).map(([r,y])=>onCircle(position,r,a,y))});
    const opening=angle+i*pitch;
    plan.connectors.push({id:i ? 'bay-'+(i+1) : 'entrance',direction:direction(opening),
      position:onCircle(center,radius*Math.cos(pitch/2),opening,deckY),width:span-2*bearing});
  }
  return {plan,angle,axes,base,segments,shaft,shaftBase,shaftTop,bearing,
    entablature:clamp(height*.147,.32,.49),low:detail==='low'};
}

// Profile samples are [radius, absolute elevation, tone]. Start at the lower
// axis and end on the upper axis for solid bodies, or close the cross-section
// of a ring. Angular seams always reuse the exact first vertex.
function revolve(batch,center,azimuth,profile,segments,faceTint,folds=0) {
  const spokes=Array.from({length:segments},(_,i)=>{
    const rib=folds ? i%folds : 0;
    const s=rib===1 ? i-1+.017*folds : rib===folds-1 ? i+1-.017*folds : i;
    const a=azimuth+s*TAU/segments;
    return direction(a);
  });
  const rows=profile.map(([r,y,tone=1,raised=false])=>spokes.map(({x,z},i)=>{
    const lift=folds && raised && i%folds===0 ? .013*Math.min(1,r/.16) : 0;
    const p=new Vector3(center.x+r*x,y+lift,center.z+r*z);
    p.tone=tone;
    return p;
  }));
  const closed=profile[0][0]>0 && profile.at(-1)[0]>0;
  for(let j=0;j<rows.length-(closed?0:1);j++) {
    const k=(j+1)%rows.length, a=rows[j],b=rows[k];
    const dr=profile[k][0]-profile[j][0],dy=profile[k][1]-profile[j][1];
    // Smooth only around the circumference. Profile edges are authored
    // shoulders, including the underside of the overhanging cornice.
    for(let i=0;i<segments;i++) {
      const d=spokes[i];
      a[i].normal=b[i].normal=new Vector3(d.x*dy,-dr,d.z*dy).normalize();
    }
    for(let i=0;i<segments;i++) {
      const next=(i+1)%segments, color=faceTint ? faceTint(i,j) : 1;
      if(profile[j][0]===0) batch.tri(a[i],b[i],b[next],color);
      else if(profile[k][0]===0) batch.tri(a[i],b[i],a[next],color);
      else {
        const seam=folds && (profile[j][3] || profile[k][3]) && (!(i%folds) || !(next%folds));
        batch.quad(a[i],b[i],b[next],a[next],color,seam ? .06 : .94);
      }
    }
  }
}

function paving(layout,make) {
  const {plan,base,angle,segments,low}=layout;
  const {center,stepRadii}=plan.rotunda;
  for(const [i,y] of plan.stepHeights.entries()) {
    const r=stepRadii[i], bottom=i ? plan.stepHeights[i-1] : base;
    const deck=i===stepRadii.length-1, landing=deck ? r-.19 : stepRadii[i+1];
    const profile=[[0,bottom,.68],[r-.018,bottom,.76],[r-.018,y-.054,.89]];
    if(!low)profile.push([r-.012,y-.044,.71],[r-.003,y-.041,.85]);
    profile.push([r,y-.032],[r,y],[landing,y]);
    // A restrained inlaid ring frames the central paving. Keep the centre
    // free of fan-shaped colour changes and run the border under the bases.
    if(deck && !low)profile.push([landing-.049,y],[r-.65,y],[r-.684,y]);
    profile.push([0,y]);
    const part=make(deck?'deck':'step',{bottomY:bottom,topY:y,radius:r,level:i+1},deck?1.01:.95);
    revolve(part,center,angle,profile,low ? segments/2 : segments,(s,j)=>{
      const d=profile.length-2-j;
      if(deck && (d===1 || (!low && d===3)))return .7;
      if(deck && !d)return .995;
      return shade(plan.seed+i*1781+Math.floor(s/(low ? 2 : 4)),.15);
    });
  }
}

function colonnade(layout,make) {
  const {plan,shaft,shaftBase,shaftTop,low,axes,bearing}=layout;
  const {deckY}=plan, top=deckY+plan.rotunda.height;
  const sides=low ? 12 : 28;
  // A torus, scotia and fillet lead into the gently tapered shaft.
  const base=[[0,0],[.985,0],[1,.09],[1,.26],[.94,.32],[.842,.32],[.911,.396],
    [.922,.51],[.876,.588],[.756,.63],[.72,.715],[.735,.8],[.8,.85],[.8,.945],[.69,1],[0,1]];
  const cap=[[0,0],[.59,0],[.64,.045],[.69,.06],[.69,.121],[.62,.147],[.605,.225],
    [.635,.37],[.704,.4],[.704,.46],[.76,.49],[.879,.603],[.919,.704],[.93,.758],
    [1,.778],[1,.962],[.975,1],[0,1]];
  const bed=low ? [0,1,3,5,7,10,14,15] : base.map((_,i)=>i);
  const collar=low ? [0,1,4,6,9,12,14,16,17] : cap.map((_,i)=>i);
  for(const [i,column] of plan.columns.entries()) {
    const {id,position}=column;
    function component(role,bottomY,topY,profile,tone) {
      const batch=make(role,{columnId:id,position,bottomY,topY},tone);
      revolve(batch,position,axes[i],profile,sides);
    }
    const baseCourse=bed.map(i=>[base[i][0]*bearing,deckY+base[i][1]*(shaftBase-deckY),.79+.21*base[i][1]]);
    const capital=collar.map(i=>[cap[i][0]*bearing,shaftTop+cap[i][1]*(top-shaftTop)]);
    component('column-base',deckY,shaftBase,baseCourse,.98);
    component('shaft',shaftBase,shaftTop,[[0,shaftBase],...shaft,[0,shaftTop]],1);
    component('capital',shaftTop,top,capital,1.045);
  }
}

// A load-bearing annulus closes on itself even with the dome turned off.
function cornice(layout,make) {
  const {plan,angle,bearing,entablature:h,segments,low}=layout;
  const {center,radius,height}=plan.rotunda;
  const lower=plan.deckY+height;
  const inside=radius-bearing-.027, outside=radius+bearing+.015;
  const course=[
    [inside,0,.8],[outside,0,.8],[outside,.14],[outside-.024,.19],
    [outside-.024,.25,.82],[outside-.054,.298,.9],[outside-.054,.56],
    [outside-.038,.625],[outside+.007,.65,.79],[outside+.007,.72],
    [outside+.036,.78],[outside+.079,.82,.86],[outside+.079,.923],
    [outside+.06,1],[inside-.03,1],[inside-.03,.82],[inside+.031,.77,.8],
    [inside+.031,.246],[inside,.16]
  ];
  const rings=low ? [0,1,2,5,6,9,11,13,14,16,17] : course.map((_,i)=>i);
  const profile=rings.map(i=>[course[i][0],lower+h*course[i][1],course[i][2]]);
  const part=make('cornice',{bottomY:lower,topY:lower+h,innerRadius:inside-.03,outerRadius:outside+.079});
  revolve(part,center,angle,profile,low ? segments/2 : segments,
    (i,j)=>shade(plan.seed+191+Math.floor(i/(low ? 4 : 8)),rings[j]===5?.15:.04));
}

function dome(layout,make) {
  const {plan,angle,bearing,entablature,segments,low}=layout;
  const {center,radius,height,roof}=plan.rotunda;
  if(roof==='none')return;
  const copper=roof==='verdigris', bottom=plan.deckY+height+entablature;
  const rim=radius+bearing+.117, throat=radius-.86*bearing;
  const rise=clamp(rim*.329,.65,1.45), crown=bottom+.086+rise;
  const material=copper ? 'metal' : 'roof';
  const rgb=copper ? 0x4d9585 : 0x515963;
  const n=low ? 6 : Math.max(12,Math.ceil(rim/.2));
  const profile=[];
  // The interior soffit has its own curvature and a flat seat on the cornice.
  for(let i=0;i<=n;i++) {
    const t=i/n;
    profile.push([throat*t,bottom+rise*(1-t*t),.78]);
  }
  // The sheltered side has a light stone lining. Its backing follows the
  // same meridians as the roof, with concentric reveals on the visible face.
  const meridians=low ? segments/2 : segments, folds=copper ? low ? 4 : 8 : 0;
  const relief=low ? [[0,.09],[.15,.095],[.175,.07],[.46,.07],[.75,.07],[.90,.085]] :
    [[0,.115],[.085,.102],[.12,.084],[.132,.101],[.15,.102],[.173,.073],
      [.3,.073],[.45,.073],[.6,.073],[.73,.073],[.82,.073],[.85,.092],
      [.875,.092],[.884,.067],[.916,.065],[.93,.085]];
  const ceiling=relief.map(([t,drop])=>[throat*t,bottom+rise*(1-t*t)-drop]);
  const lining=make('soffit',{bottomY:bottom,topY:bottom+rise},1.06);
  revolve(lining,center,angle,[...ceiling,...profile.slice().reverse()],meridians,
    (i,j)=>shade(plan.seed+Math.floor(i/(low ? 4 : 8)),.125)*(j===3 || j===11 ? .78 : 1),folds);
  profile.push([rim-.029,bottom,.68],[rim,bottom+.027,.7],[rim,bottom+.066,.8]);
  const start=profile.length;
  for(let i=0;i<=n;i++) {
    const t=1-i/n, y=crown-rise*t*t;
    if(!low && !copper && i>0 && i<n) profile.push([rim*t,y-.013,.8]);
    profile.push([rim*t,y,1,copper]);
  }
  const part=make('dome',{bottomY:bottom,topY:crown},1,material,rgb);
  const tint=(i,j)=>{
    if(j<start)return 1;
    if(copper)return shade(plan.seed+71+Math.floor(i/(low ? 4 : 8)),.13);
    const count=Math.max(1,Math.round(.225*meridians/(TAU*profile[j][0])));
    return shade(plan.seed+Math.floor((i+Math.floor(j/2)%2*count*.5)/count)+97*j,.23);
  };
  revolve(part,center,angle,profile,meridians,tint,folds);
  const r=clamp(rim*.043,.086,.16);
  const knob=[[0,-.17],[1,-.17],[1,0],[.85,.19],[.48,.29],[.43,.5],[.32,.56],[.1,1.98],[0,2.1]];
  const head=make('roof-cap',{bottomY:crown-.17*r,topY:crown+2.1*r},.86,'metal',copper?rgb:0x566169);
  revolve(head,center,angle,knob.map(([x,y])=>[x*r,crown+y*r]),low?10:20);
}

export function build(kind,points,options={},heightAt=()=>0) {
  const site=layout(points,options,heightAt);
  const {plan}=site, {center,stone}=plan.rotunda;
  const builder=assembler(plan,new Vector3(center.x,center.y,center.z));
  const make=(role,data,tone=1,material='stone',rgb=stoneTones[stone])=>
    builder.member(role,data,new Color(rgb).multiplyScalar(tone*shade(plan.seed+plan.parts.length,.062)),material);
  paving(site,make);
  colonnade(site,make);
  cornice(site,make);
  dome(site,make);
  return builder.finish();
}
