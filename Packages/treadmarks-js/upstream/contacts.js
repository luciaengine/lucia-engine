// The host supplies the chart and its inverse. Neither the projection nor
// particle motion assumes that a particular world axis points upwards.
export function createGroundContacts({ground,project,place}){
  if(typeof ground?.surfaceAt!=='function'||typeof ground.stamp!=='function'||
      typeof project!=='function'||typeof place!=='function')
    throw TypeError('Expected a surface, project(hit, mark) and place(hit, sample)');
  const point={normal:[0,1,0]};
  const mark={x:0,z:0,dx:0,dz:0,fromX:undefined,fromZ:undefined,kind:'foot',
    width:undefined,length:undefined,pressure:1,impact:0,side:1,drag:false,travel:0,slip:0};

  function read(hit){
    const s=ground.surfaceAt(mark.x,mark.z,point);
    if(!s)return false;
    hit.material=s.material;
    hit.hard=s.hard;
    hit.cover=s.cover;
    hit.wet=s.wet;
    hit.depth=s.waterDepth;
    hit.sinkDepth=s.sinkDepth;
    hit.resistance=s.resistance;
    hit.slide=s.slide;
    hit.grip=s.grip;
    place(hit,s);
    return true;
  }
  function chart(hit){
    mark.fromX=mark.fromZ=undefined;
    mark.dx=0;mark.dz=-1;
    project(hit,mark);
  }
  // Sample before pickup. The contact streams then apply the coating to
  // each boot or rubber sector independently.
  function sample(hit){
    chart(hit);
    hit.excavated=0;
    return read(hit);
  }
  // Apply pressure once, then put the support point at the new bottom.
  // Keep the incoming water level for splash and sound even if squeezed out.
  function press(hit){
    if(hit.submerged||hit.hard||hit.pressure<=0)return false;
    chart(hit);
    mark.kind=hit.tyre||hit.kind==='tyre'?'tyre':hit.kind==='body'||hit.kind==='sledge'?hit.kind:'foot';
    mark.side=hit.side<0?-1:1;
    mark.pressure=hit.pressure??1;
    mark.impact=hit.landing?1:hit.impact??0;
    mark.width=hit.width;
    mark.length=hit.length??(mark.kind==='tyre'&&hit.pitch?hit.pitch+.037:undefined);
    mark.drag=!!hit.drag;
    mark.travel=hit.travel??0;
    mark.slip=hit.slip??0;
    const before=hit.sinkDepth??0,water=hit.depth??0;
    hit.excavated=0;
    if(!ground.stamp(mark)||!read(hit))return false;
    hit.excavated=Math.max(0,hit.sinkDepth-before);
    hit.depth=Math.max(water,hit.depth);
    return true;
  }
  return {sample,press};
}
