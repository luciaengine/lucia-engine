// Build-time extraction from the package's MIT-licensed Shadeland source (Shikhar, 2026).
// The cook collects meshes, texture inputs and material bindings. No rasterization or frame capture.
import {mkdirSync,writeFileSync} from 'node:fs';
import {Program,setState} from '../src/core/gl.js';
import {lakes,waterfalls} from './InlandWater.mjs';
import {createIsland} from '../src/island.js';

const out=process.argv[2];
mkdirSync(out,{recursive:true});
const programs=[], textures=[], meshes=[], passes=[], blobs=[];
let bytes=0;
function blob(data) {
  const b=Buffer.from(data.buffer,data.byteOffset,data.byteLength);
  const range=[bytes,b.length];
  blobs.push(Buffer.from(b)); bytes+=b.length;
  return range;
}
let program, target=null, read=null, readIndex=0, texture, vao, rb, pass;
const buffers={}, caps={}, state={mask:15,depthWrite:true}, clear=[0,0,0,0];
const output={id:0,w:1,h:1,format:'rgba8',screen:true};
textures.push(output);

function begin() {
  if (!pass) {
    pass={mip:target?.mip||0,colors:target?target.colors.map(t=>t.id):[0],depth:target?.depth?.id??-1,draws:[]};
    passes.push(pass);
  }
  return pass;
}
function attach(a,t) {
  if(a===gl.DEPTH_ATTACHMENT)target.depth=t;
  else target.colors[a-gl.COLOR_ATTACHMENT0]=t;
}
function draw(count,instances,mode,indexType,offsetBytes=0) {
  if(!instances||!count)return;
  const attributes=[];
  for(const [location,a] of Object.entries(vao.attrs)){
    const {size,divisor,stride,offset,buffer}=a;
    if(!buffer) continue;
    if(a.type!==gl.FLOAT&&a.type!==gl.SHORT)throw Error('Vertex format '+a.type);
    if(!divisor&&a.baked){attributes.push(a.baked);continue;}
    const src=a.type===gl.SHORT?new Int16Array(buffer.bytes.buffer):new Float32Array(buffer.bytes.buffer);
    const length=divisor?instances:Math.floor(src.length/size);
    const floats=new Float32Array(length*size);
    for(let i=0;i<length;i++)
      for(let j=0;j<size;j++)floats[i*size+j]=src[(offset>>>2)+i*((stride>>>2)||size)+j];
    attributes.push(a.baked={location:+location,size,divisor:divisor||0,range:blob(floats)});
  }
  const bindings={};
  for(const [k,v] of Object.entries({...program.shared,...program.args})){
    if(k.startsWith('_')) continue;
    if(v?.id!==undefined) bindings[k]=v.id;
    else if(typeof v==='number'||typeof v==='boolean')bindings[k]=+v;
    else if(v && v.length!==undefined)bindings[k]=Array.from(v);
  }
  const indices=vao.index?.bytes;
  const geometry={attributes,count,instances,strip:mode===gl.TRIANGLE_STRIP,points:mode===gl.POINTS};
  if(indices){geometry.wide=indexType===gl.UNSIGNED_INT; geometry.indices=blob(indices.subarray(offsetBytes,offsetBytes+count*(geometry.wide?4:2)));}
  const raster={mask:state.mask,depth:caps.DEPTH_TEST?state.func:'',write:state.depthWrite,
    cull:caps.CULL_FACE?state.cull:'',blend:caps.BLEND?state.blend:null,
    equation:caps.BLEND?state.eq:null,bias:caps.POLYGON_OFFSET_FILL?state.bias:null,a2c:!!caps.SAMPLE_ALPHA_TO_COVERAGE};
  begin().draws.push({name:program.key,mesh:meshes.length,bindings,raster});
  meshes.push(geometry);
}
const gl=new Proxy({
 COLOR_ATTACHMENT0:100,COLOR_ATTACHMENT1:101,COLOR_ATTACHMENT2:102,COLOR_ATTACHMENT3:103,COLOR_BUFFER_BIT:1,DEPTH_BUFFER_BIT:2,
 getParameter(){return 8192;},getInternalformatParameter(){return [4,2,1];},
 getExtension(key){return key.includes('anisotropic')?null:{};},
 checkFramebufferStatus(){return gl.FRAMEBUFFER_COMPLETE;},
 createTexture(){const t={id:textures.length};textures.push(t);return t;},
 createFramebuffer(){return {colors:[]};},
 createBuffer(){return {};},createVertexArray(){return {attrs:{}};},
 createRenderbuffer(){return gl.createTexture();},
 bindTexture(k,t){texture=t;},
 texStorage2D(k,levels,format,w,h){Object.assign(texture,{w,h,levels,internal:format});},
 texParameteri(k,p,v){texture[p]=v;},
 texSubImage2D(k,l,x,y,w,h,format,type,data){
   texture.range=blob(data);texture.type=type;
 },
 bindRenderbuffer(k,r){rb=r;},
 renderbufferStorage(k,format,w,h){Object.assign(rb,{internal:format,w,h});},
 renderbufferStorageMultisample(k,samples,format,w,h){Object.assign(rb,{samples,internal:format,w,h});},
 bindFramebuffer(k,t){pass=null;if(k!==gl.READ_FRAMEBUFFER)target=t;if(k!==gl.DRAW_FRAMEBUFFER)read=t;},
 framebufferTexture2D(k,a,kind,t,level){pass=null;target.mip=level;attach(a,t);},framebufferRenderbuffer(k,a,kind,t){attach(a,t);},
 readBuffer(a){readIndex=a-gl.COLOR_ATTACHMENT0;},
 blitFramebuffer(x,y,w,h,x0,y0,x1,y1,bits){
   pass=null;
   const copy=(a,b)=>{if(a.samples)a.resolve=b.id;else passes.push({copy:[a.id,b.id]});};
   if(bits&1)copy(read.colors[readIndex],target.colors[readIndex]||target.colors[0]);
   if(bits&2)copy(read.depth,target.depth);
 },
 generateMipmap(){pass=null;passes.push({mips:texture.id});},
 bindVertexArray(v){vao=v;},
 bindBuffer(k,b){buffers[k]=b;if(k===gl.ELEMENT_ARRAY_BUFFER)vao.index=b;},
 bufferData(k,d){buffers[k].bytes=typeof d==='number'?new Uint8Array(d):new Uint8Array(d.buffer,d.byteOffset,d.byteLength).slice();},
 bufferSubData(k,off,d){buffers[k].bytes.set(new Uint8Array(d.buffer,d.byteOffset,d.byteLength),off);},
 vertexAttribPointer(loc,size,type,norm,stride,offset){
   vao.attrs[loc]={...vao.attrs[loc],size,type,stride,offset,buffer:buffers[gl.ARRAY_BUFFER]};
 },
 vertexAttribDivisor(loc,divisor){vao.attrs[loc]={...vao.attrs[loc],divisor};},
 enable(k){caps[k]=true;},disable(k){caps[k]=false;},
 depthFunc(f){state.func=f;},depthMask(v){state.depthWrite=v;},cullFace(c){state.cull=c;},
 colorMask(...v){state.mask=v.reduce((m,b,i)=>m|(+b<<i),0);},
 blendFunc(a,b){state.blend=[a,b,a,b];},blendFuncSeparate(...v){state.blend=v;},
 blendEquation(e){state.eq=[e,e];},blendEquationSeparate(...v){state.eq=v;},
 polygonOffset(...v){state.bias=v;},
 clearColor(...v){clear.splice(0,4,...v);},
 clear(bits){if(bits&1)begin().clear=[...clear];if(bits&2)begin().clearDepth=true;},
 drawArrays(mode,start,n){draw(n,1,mode);},drawElements(mode,n,type,offset){draw(n,1,mode,type,offset);},
 drawArraysInstanced(mode,start,n,m){draw(n,m,mode);},drawElementsInstanced(mode,n,type,offset,m){draw(n,m,mode,type,offset);},
}, {get(obj,k){return obj[k]??=(/^[A-Z]/.test(k)?k:()=>{});}});
Program.prototype.finish=function(){
 if(!this.building)return;
 this.key=programs.includes(this.name)?this.name+'-'+programs.length:this.name;
 programs.push(this.key);
 for(const [stage,text] of [['vert',this.building.vsrc],['frag',this.building.fsrc]])writeFileSync(out+'/'+this.key+'.'+stage,text);
 this.building=null;
};
Program.prototype.use=function(){this.finish();program=this;this.args??={};return this;};
Program.prototype.set=function(values){Object.assign(this.args,values);return this;};
// Author a world-sized mesh library and its materials. No view or animation frame is saved.
const schools=[];
globalThis.swimSchool=(time,length,speed,phase,start,visibility,fixed,first,path,bend,habits) => {
  schools.push({length,speed,phase,start,visibility,fixed,first,
    path:blob(new Float32Array(path)),bend:blob(new Float32Array(bend)),habits:blob(new Float64Array(habits))});
};
const width=1021,height=787;
const {ctx,shadow,objectMap}=createIsland(gl,{width,height,clientWidth:width,clientHeight:height});
const {targets,terrain,camera}=ctx;
ctx.generateAssets=true;
ctx.rockShapes=new WeakMap();
ctx.editing=false;
camera.viewProj.fill(0);
camera.viewProj[0]=camera.viewProj[5]=camera.viewProj[10]=1/256;
camera.viewProj[15]=1;
camera.eye=[0,12,0];
camera.pose.target=[0,0,0];
camera.pose.dist=60;
ctx.frame.set('uShadowMat',[1/512,0,0,0, 0,1/512,0,0, 0,0,1/512,0, .5,.5,.5,1]);
const build=(hook)=>{for(const module of Object.values(ctx.modules))module[hook]?.(0);};
const fields=passes.length;
terrain.flush();
build('update');
objectMap.bind();
setState(gl);
gl.clearColor(-100,0,0,0);
gl.clear(3);
build('drawObjectMap');
build('prepass');
shadow.bind();
setState(gl,{offset:[1.6,3]});
gl.clear(2);
build('drawShadow');
targets.gbuffer.bind();
setState(gl);
gl.clearColor(0,0,0,0);
gl.clear(3);
build('drawOpaque');
const opaque=passes.pop();
targets.scene.bind();
build('drawInk');
targets.comp.bind();
build('drawWater');
build('drawOverlay');
const ocean=passes.pop();
const inland = [lakes, waterfalls].map(material => {
  targets.comp.bind();
  material(ctx);
  return passes.pop();
});
ctx.editing=true;
ctx.modules.editor.input({phase:'move',id:'raise',x:.5,y:.5});
ctx.modules.editor.update(0);
targets.comp.bind();
ctx.modules.editor.drawOverlay();
const cursor=passes.pop();
cursor.draws=cursor.draws.filter(item=>item.name==='brush-ring');
gl.bindFramebuffer(gl.FRAMEBUFFER,null);
build('drawFinal');
const final=passes.pop();
for(const t of textures)if(t.w===width&&t.h===height)t.screen=true;
const {gbuffer,scene,comp}=targets;
// Preserve source identities for editing all matching geometry, shadow and footprint batches.
const scatter = Object.entries(ctx.scatter.items).flatMap(([kind,items]) =>
  items.filter(item => !item.hidden && item.scale > 0).map(item => {
    const {x,z,scale,yaw,out=0,high=0,variant=0,squash=0}=item;
    // Buttress instance origins sit out from the rim that owns the rock.
    return [kind,x,z,scale,Math.fround(x+Math.sin(yaw)*out),Math.fround(z+Math.cos(yaw)*out),
      ctx.rockShapes.get(item)||1,high,variant,squash,item.traced!==undefined];
  }));
const resources={scatter,paint:gbuffer.color[0].id,info:gbuffer.color[1].id,opaqueDepth:gbuffer.depth.id,
  scene:scene.color[0].id,composite:comp.color[0].id,depth:comp.depth.id,height:ctx.shared.uHeightTex.id,
  cover:terrain.paintTex.id};
writeFileSync(out+'/programs.json',JSON.stringify(programs));
writeFileSync(out+'/assets.json',JSON.stringify({textures,meshes,passes,opaque,ocean,inland,cursor,final,schools,fields,...resources}));
writeFileSync(out+'/assets.bin',Buffer.concat(blobs));
console.log(programs.length,'programs',passes.length,'fields',meshes.length,'meshes',bytes,'bytes');
