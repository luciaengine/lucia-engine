"""Build native Lucia shader pairs and pack static Shadeland mesh and material data.
Shader source from xikhar/shadeland, MIT, Copyright 2026 Shikhar.
"""
import sys, struct
from pathlib import Path
import subprocess as sp,re,json,concurrent.futures
e=Path(sys.argv[1])
glslc,cross=sys.argv[2:4]
out=e/'vk'
out.mkdir(exist_ok=True)
def convert(name):
 stages=['vert','frag']
 params={}; textures={}; varying={}
 def read(stage):
  path=e/'gl'/(name+'.'+stage)
  src=path.read_text(encoding='utf-8').replace('#version 300 es','#version 450')
  if name == 'final':
   src=src.replace('#version 450','#version 450\n#define ISLAND_IMMERSED 1')
  if name == 'water' and stage == 'frag':
   src=src.replace('#version 450','#version 450\n#define ISLAND_SURFACE 1')
  src=re.sub(r'precision highp \w+;','',src)
  src=src.replace('gl_VertexID','gl_VertexIndex').replace('gl_InstanceID','gl_InstanceIndex')
  src=sp.check_output([glslc,'-fshader-stage='+stage,'-E','-'],input=src,encoding='utf-8')
  src=re.sub(r'^#.*','',src,flags=re.M)
  src=re.sub(r'layout\s*\(std140\)\s*uniform Frame','layout(std140,set=0,binding=0) uniform Frame',src)
  def uniform(m):
   typ,names=m.groups(); result=''
   for key in map(str.strip,names.split(',')):
    if typ.startswith('sampler'):
     slot=textures.setdefault(key,len(textures)+2)
     result+=f'layout(set=0,binding={slot}) uniform {typ} {key};\n'
    else:params[key]=typ
   return result
  src=re.sub(r'\buniform\s+(\w+)\s+([^;{]+);',uniform,src)
  mode='out' if stage=='vert' else 'in'
  def assign(m):
   flat,typ,names=m.groups();result=''
   for key in map(str.strip,names.split(',')):
    slot=varying.setdefault(key,len(varying))
    result+=f'layout(location={slot}) {flat or ""}{mode} {typ} {key};\n'
   return result
  src=re.sub(r'\b(flat\s+)?'+mode+r'\s+(\w+)\s+([\w,\s]+);',assign,src)
  if name=='final' and stage=='frag':
   src=re.sub(r"gl_FragDepth[^;]+;","",src)  # Lucia consumes the existing composite depth directly.
   src=src.replace('void main()', 'void finishIsland()')
   src+='\nvoid main(){finishIsland();o.rgb=mix(o.rgb/12.92,pow(max((o.rgb+.055)/1.055,vec3(0)),vec3(2.4)),step(vec3(.04045),o.rgb));}\n'
  if stage=='vert':
   src=re.sub(r'void main\s*\(\s*\)','void drawIslandVertex()',src)
   src+='\nvoid main(){drawIslandVertex();gl_Position.y=-gl_Position.y;gl_Position.z=(gl_Position.w+gl_Position.z)*0.5;}\n'
  return src
 try:
  srcs=[read(s) for s in stages]
  head='#version 450\n'
  if params:head+='layout(std140,set=0,binding=1) uniform DrawParams {\n'+''.join(t+' '+n+';\n' for n,t in params.items())+'};\n'
  layout={}; fields=[]; size=0; inputs=[]
  for stage,src in zip(stages,srcs):
   path=out/(name+'.'+stage)
   path.write_text(head+src,encoding='utf-8')
   r=sp.run([glslc,'-O','-fauto-map-locations','-o',str(path)+'.spv',path],text=True,capture_output=True)
   if r.returncode: raise ValueError(r.stderr)
   reflection=json.loads(sp.check_output([cross,str(path)+'.spv','--reflect']))
   if stage=='vert':inputs=[v['location'] for v in reflection.get('inputs',[]) if 'location' in v]
   for item in reflection.get('textures',[])+reflection.get('ubos',[]):
    slot=item['binding']
    layout[slot]=layout.get(slot,0) | (1 if stage=='vert' else 2)
    if slot==1:
     fields=reflection['types'][item['type']]['members']
     size=item['block_size']
  return name,dict(params=params,textures=textures,layout=layout,fields=fields,size=size,inputs=inputs)
 except Exception as x:raise RuntimeError(name) from x
with concurrent.futures.ThreadPoolExecutor(4) as pool:programs=dict(pool.map(convert,json.loads((e/'gl/programs.json').read_text())))
scene=json.loads((e/'gl/assets.json').read_text())
data=bytearray((e/'gl/assets.bin').read_bytes())
def store(block):
 start=len(data)
 data.extend(block)
 return [start,len(block)]
for tex in scene['textures']:
 if tex.get('internal')=='RGBA16F' and 'range' in tex:
  start,size=tex['range']
  floats=struct.unpack_from('<%df'%(size//4),data,start)
  tex['range']=store(struct.pack('<%de'%len(floats),*floats))
for p in scene['passes']+scene['inland']+[scene['opaque'],scene['ocean'],scene['final']]+([scene['cursor']] if scene['cursor'] else []):
 for draw in p.get('draws',[]):
  program=programs[draw['name']]
  values=draw.pop('bindings')
  if draw['name']=='shore-open':scene['access']=values['uAccess']
  if draw['name']=='ripples':
   scene['rippleFront']=values['uPrev']
   scene['rippleBack']=p['colors'][0]
  if draw['name']=='water':values['uRippleTex']=scene['rippleFront']
  draw['textures']=[[slot,values.get(name,2 if name=='uShadowTex' else 1)]
                    for name,slot in program['textures'].items() if slot in program['layout']]
  if program['size']:
   buf=bytearray(program['size'])
   for (name,typ),field in zip(program['params'].items(),program['fields']):
    value=values.get(name.split('[')[0],0)
    if not isinstance(value,list): value=[value]
    dim=int(typ[-1]) if typ.startswith('vec') else 1
    for i,v in enumerate(value):
     offset=field['offset']+i//dim*field.get('array_stride',0)+(i%dim)*4
     struct.pack_into('<i' if typ in ['int','bool'] else '<f',buf,offset,v)
   draw['params']=store(buf)
  mesh=scene['meshes'][draw['mesh']]
  mesh['attributes']=[a for a in mesh['attributes'] if a['location'] in program['inputs']]
  if len(mesh['attributes'])!=len(program['inputs']):raise ValueError((draw['name'],program['inputs'],mesh))
# Preserve the opaque info sampled by the water material; the second attachment
# starts as a copy so discarded fragments retain the visible land normal.
scene['surfaceInfo']=len(scene['textures'])
scene['textures'].append(dict(scene['textures'][scene['info']], id=scene['surfaceInfo']))
scene['ocean']['colors'].append(scene['surfaceInfo'])
scene['programs']={name:dict(layout=sorted(p['layout'].items()),vert=store((out/(name+'.vert.spv')).read_bytes()),frag=store((out/(name+'.frag.spv')).read_bytes())) for name,p in programs.items()}
sp.run([glslc,'-O','-o',out/'Resolve.spv',Path(__file__).resolve().parents[1]/'Resolve.frag'],check=True)
scene['programs']['island-resolve']=dict(vert=scene['programs']['ink-edges']['vert'],frag=store((out/'Resolve.spv').read_bytes()),layout=[[2,2],[3,2],[4,2]])
(e/'Island.bin').write_bytes(data)
(e/'Island.json').write_text(json.dumps(scene,separators=(',',':')))
print(len(programs),'Shadeland pipelines,',len(data),'bytes')
# Index bits match the active world attachments and the ambient occlusion input.
variants=['Fragment']
for bits in range(1,9):
 name='Composite'+str(bits)
 defines=['-D'+flag for i,flag in enumerate(('ISLAND_NORMALS','ISLAND_AO','ISLAND_BLEND','ISLAND_DEPTH')) if bits & (1<<i)]
 sp.run([glslc,'-I',sys.argv[4],*defines,'-O','-o',e/(name+'.spv'),Path(__file__).resolve().parents[1]/'Composite.frag'],check=True)
 variants.append(name)
with (e/'Composite.inl').open('w') as stream:
 for name in ['Vertex',*variants]:
  path=e/(name+'.spv')
  stream.write('static constexpr unsigned char k'+name+'[] = {'+','.join(map(str,path.read_bytes()))+'};\n')
 stream.write('static constexpr std::span<const uint8_t> kCompositeVariants[] = {'+','.join('k'+name for name in variants)+'};\n')
