// Storage at the lowest outlet of each basin, in metres. The grid has
// the same diagonal as the road triangles (upper right to lower left).
// All four sides drain freely. No artificial dam at a street junction.
// A priority flood only runs when a deck is built, never per camera.
export function depressionStorage(level,columns){
  const n=level.length;
  if(!Number.isInteger(columns)||columns<2||n<columns*2||n%columns)throw Error('Invalid road section');
  const heap=new Uint32Array(n),spill=new Float64Array(n);
  spill.fill(Infinity);
  let count=0;
  function push(i,water){
    if(spill[i]!==Infinity)return;
    const h=spill[i]=Math.max(water,level[i]);
    if(!Number.isFinite(h))throw Error('Missing ground elevation');
    let slot=count++;
    while(slot){
      const parent=(slot-1)>>1;
      if(spill[heap[parent]]<=h)break;
      heap[slot]=heap[parent];
      slot=parent;
    }
    heap[slot]=i;
  }
  function take(){
    const next=heap[0],last=heap[--count];
    let slot=0;
    for(;;){
      let child=slot*2+1;
      if(child>=count)break;
      if(child+1<count&&spill[heap[child+1]]<spill[heap[child]])child++;
      if(spill[last]<=spill[heap[child]])break;
      heap[slot]=heap[child];
      slot=child;
    }
    heap[slot]=last;
    return next;
  }
  for(let i=0;i<columns;i++){
    push(i,-Infinity);
    push(n-1-i,-Infinity);
  }
  for(let i=columns;i<n-columns;i+=columns){
    push(i,-Infinity);
    push(i+columns-1,-Infinity);
  }
  // With the lowest escape elevation popped first, the first visit
  // already gives the minimum over every route to a free edge.
  while(count){
    const i=take(),water=spill[i],x=i%columns;
    if(x>0)push(i-1,water);
    if(x<columns-1)push(i+1,water);
    if(i>=columns){
      push(i-columns,water);
      if(x<columns-1)push(i-columns+1,water);
    }
    if(i<n-columns){
      push(i+columns,water);
      if(x>0)push(i+columns-1,water);
    }
  }
  for(let i=0;i<n;i++)spill[i]-=level[i];
  return spill;
}

// Two wet corners linked by an edge have the same outlet elevation.
// If the third corner is dry its elevation can be much higher. Blend
// the water level only over the wet vertices, then intersect that level
// with the entire sloping triangle. Blending clamped depths instead would
// flood the dry part of the triangle and trace the rectangular mesh.
export function triangleStorage(a,b,c,ha,hb,hc,x,y,z){
  if(!(a>0||b>0||c>0))return 0;
  const u=a>0?x:0,v=b>0?y:0,w=c>0?z:0;
  if(u+v+w<=1e-6)return 0;
  const plane=(u*(ha+a)+v*(hb+b)+w*(hc+c))/(u+v+w);
  return Math.max(0,plane-(x*ha+y*hb+z*hc));
}

// Retained film after absorption. Smoothly expose only the deepest part
// of a hollow while the rain starts or the road dries out. Share these
// thresholds between the game and the visible water pass.
const absorb={bitumen:.00064,earth:.0028};
const ramp=t=>{t=Math.min(1,Math.max(0,t));return t*t*(3-2*t);};
export function filledDepth(depth,wet,sealed){
  const floor=sealed?absorb.bitumen:absorb.earth;
  const rain=ramp((wet-.19)/.70);
  return rain*Math.max(0,depth-floor*(1+5*(1-rain)));
}
export const retainedFilm=/*glsl*/`
  float heldWater(float depth, float rain, float sealed){
    float retention=mix(${absorb.earth},${absorb.bitumen},sealed);
    return rain*max(0.,depth-retention*(1.+5.*(1.-rain)));
  }
`;
