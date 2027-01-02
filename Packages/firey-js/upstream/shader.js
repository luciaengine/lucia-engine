import { DoubleSide, Matrix4, MeshPhysicalMaterial, ShaderMaterial, Vector3, Vector4 } from 'three'

// Kernels use one straight-line subset of GLSL. Only constructor spelling,
// local declarations and texture access differ. No shader compiler ships in
// the browser. The browser suite renders the same sources on both backends.
export function fragmentKernel(name, body, inputs, volume, native, fuel=false) {
  const values = ['localPos', 'detail', ...Object.keys(inputs)]
  if (!native) {
    const params = values.map(v => 'vec4 ' + v)
    // Both Three.js backends declare sampler precision in their prelude.
    // The TSL GLSL parser expects a type followed by a single name.
    if (volume) params.push('sampler' + volume + ' fieldMap')
    if(fuel)params.push('sampler3D fuelMap')
    return 'vec4 ' + name + '(' + params + '){\n' +
      body.replaceAll('fuelAt(', 'textureLod(fuelMap,').replaceAll('fieldAt(', 'textureLod(fieldMap,').replaceAll('atan2(', 'atan(') + '\n}'
  }
  const params = values.map(v => v + ':vec4f')
  if (volume) params.push('fieldMap:texture_' + volume.toLowerCase() + '<f32>', 'fieldSampler:sampler')
  if(fuel)params.push('fuelMap:texture_3d<f32>','fuelSampler:sampler')
  const types = { float: 'f32', vec2: 'vec2f', vec3: 'vec3f', vec4: 'vec4f' }
  const code = body
    .replaceAll('for(int ', 'for(var ').replaceAll('float(i)', 'f32(i)')
    .replace(/\b(float|vec[234])\s+(\w+)\s*=/g, (_, t, v) => 'var ' + v + ':' + types[t] + ' =')
    .replace(/\b(vec[234])\(/g, (_, t) => types[t] + '(')
    .replaceAll('fuelAt(', 'textureSampleLevel(fuelMap,fuelSampler,')
    .replaceAll('fieldAt(', 'textureSampleLevel(fieldMap,fieldSampler,')
    .replaceAll('dFdx(', 'dpdx(').replaceAll('dFdy(', 'dpdy(')
    .replaceAll('inversesqrt(', 'inverseSqrt(')
  return 'fn ' + name + '(' + params + ') -> vec4f {\n' + code + '\n}'
}

// A compact luminous source can be evaluated directly on its receiver.
// Intersect the reflected view in that mesh's local coordinates, where
// the dimensions of the burner or wick are known. No scene colour copy.
export async function reflectiveSurface(kit,renderer,props,name,kernel,values){
  const fyViewer=new Vector4()
  const uniforms={fyViewer,...values}
  const keys=Object.keys(uniforms)
  const native=!!renderer?.backend?.isWebGPUBackend
  const code=fragmentKernel(name,kernel,uniforms,null,native)
  let material
  if(renderer?.isWebGPURenderer){
    const [{MeshPhysicalNodeMaterial},tsl]=await Promise.all([import('three/webgpu'),import('three/tsl')])
    material=kit.own(new MeshPhysicalNodeMaterial(props))
    const {positionLocal,normalLocal,materialEmissive,vec4,uniform,wgslFn,glslFn}=tsl
    const sample=(native?wgslFn:glslFn)(code)(vec4(positionLocal,1),vec4(normalLocal,0),
      ...Object.values(uniforms).map(value=>uniform(value)))
    material.emissiveNode=materialEmissive.add(sample.rgb)
  }else{
    material=kit.own(new MeshPhysicalMaterial(props))
    material.customProgramCacheKey=()=>name
    material.onBeforeCompile=shader=>{
      for(const [k,value] of Object.entries(uniforms))shader.uniforms[k]={value}
      const link='varying vec3 fyPoint; varying vec3 fyNormal;\n'
      shader.vertexShader=link+shader.vertexShader.replace('#include <begin_vertex>',
        '#include <begin_vertex>\n fyPoint=position; fyNormal=normal;')
      shader.fragmentShader=link+'uniform vec4 '+keys.join(',')+';\n'+code+'\n'+
        shader.fragmentShader.replace('#include <emissivemap_fragment>',`
          #include <emissivemap_fragment>
          totalEmissiveRadiance+=${name}(vec4(fyPoint,1.),vec4(fyNormal,0.),${keys.join(',')}).rgb;
        `)
    }
  }
  const viewer=new Vector3(),inverse=new Matrix4()
  function view(_,scene,camera){
    inverse.copy(this.matrixWorld).invert()
    if(camera.isOrthographicCamera){
      camera.getWorldDirection(viewer).negate()
      viewer.transformDirection(inverse)
      fyViewer.set(viewer.x,viewer.y,viewer.z,0)
    }else{
      viewer.setFromMatrixPosition(camera.matrixWorld).applyMatrix4(inverse)
      fyViewer.set(viewer.x,viewer.y,viewer.z,1)
    }
  }
  return {material,view}
}

// On a classic WebGL canvas, Three applies the display transform before
// blending transparent layers. Bright, thin slices would all be clamped
// to white before contributing their small alpha. Estimate a full chord
// of similar slices, map its energy once, then split the coverage back
// into equal layers. The HDR pass always receives the original radiance.
const displayOutput=`
  float coverage=.0;
  if(fyLayers>.0){
    coverage=1.-pow(max(.0,1.-gl_FragColor.a),fyLayers);
    gl_FragColor.rgb*=coverage;
  }
  #include <tonemapping_fragment>
  #include <colorspace_fragment>
  if(fyLayers>.0){
    vec3 rgb=gl_FragColor.rgb;
    float peak=max(rgb.r,max(rgb.g,rgb.b));
    float cover=clamp(max(coverage,peak),.0000001,.992);
    float boost=fyLayers>1.0 ? 1.+.179*smoothstep(.21,.93,peak):1.;
    gl_FragColor=vec4(clamp(rgb/cover,.0,1.)*boost,1.-pow(1.-cover,1./fyLayers));
  }
`

// Depth of a point in front of the eye, in whatever buffer the host uses.
const glEyeDepth=`
#ifdef USE_LOGARITHMIC_DEPTH_BUFFER
  uniform float logDepthBufFC;
#endif
  uniform mat4 projectionMatrix;
  void writeEyeDepth(float z){
    vec4 clip=projectionMatrix*vec4(0.,0.,-z,1.);
    float depth=clip.z/clip.w;
    #ifndef USE_REVERSED_DEPTH_BUFFER
      depth=.5*depth+.5;
    #endif
    #ifdef USE_LOGARITHMIC_DEPTH_BUFFER
      if(isOrthographic==false)depth=log2(1.+z)*logDepthBufFC*.5;
    #endif
    gl_FragDepth=clamp(depth,0.,1.);
  }
`
function eyeDepth({viewZToLogarithmicDepth,viewZToOrthographicDepth,select,cameraNear,cameraFar,cameraProjectionMatrix,vec4},renderer,z){
  // Opaque node materials keep linear depth for orthographic cameras.
  if(renderer.logarithmicDepthBuffer)return select(cameraProjectionMatrix.element(2).element(3).equal(-1),
    viewZToLogarithmicDepth(z,cameraNear,cameraFar),viewZToOrthographicDepth(z,cameraNear,cameraFar))
  const clip=cameraProjectionMatrix.mul(vec4(0,0,z,1)),depth=clip.z.div(clip.w)
  const half=!renderer.backend?.isWebGPUBackend&&!renderer.reversedDepthBuffer
  return (half?depth.mul(.5).add(.5):depth).clamp(0,1)
}

// Effects placed by the vertex stage follow a logarithmic depth buffer, the
// same way the host's opaque materials do. Without one the chunks are empty.
const logVertex=`
#ifdef USE_LOGARITHMIC_DEPTH_BUFFER
  vFragDepth=1.+gl_Position.w;
  vIsPerspective=float(projectionMatrix[2][3]==-1.);
#endif
`

// A marching kernel returns light amounts, coverage and the eye depth of
// what it found. march.body colours that sum from the uniforms in march.keys.
// The depth lets opaque parts cover the volume without a depth texture.
export async function makeMaterial({ renderer, name, uniforms, field, fuel, sceneDepth, nozzle=false, display=false, march, body, glVertex, nodeVertex, options = {} }) {
  const keys = Object.keys(uniforms)
  const inputsForKernel={...uniforms}
  if(nozzle)inputsForKernel.fyNozzle=null
  if(sceneDepth||march)inputsForKernel.fyDepth=null
  const paint=native=>fragmentKernel(name+'Colour',march.body,Object.fromEntries(march.keys.map(k=>[k,null])),null,native)
  const dimension = field && (field.isData3DTexture ? '3D' : '2D')
  const base = { name, transparent: true, depthWrite: false, side: DoubleSide, fog: false, ...options }
  let material
  if (renderer?.isWebGPURenderer) {
    const [{NodeMaterial}, tsl] = await Promise.all([import('three/webgpu'), import('three/tsl')])
    const native = !!renderer.backend?.isWebGPUBackend
    const code = fragmentKernel(name, body, inputsForKernel, dimension, native, !!fuel)
    const inputs = Object.fromEntries(keys.map(k => [k, tsl.uniform(uniforms[k], 'vec4')]))
    material = new NodeMaterial()
    const { point, detail, position, clip, viewDepth } = nodeVertex(tsl, inputs)
    const args = [tsl.varying(point), tsl.varying(detail), ...Object.values(inputs)]
    if(nozzle)args.push(tsl.varying(tsl.attribute('fyLean','vec4')))
    if(sceneDepth||march){
      const sample=sceneDepth?tsl.textureLoad(sceneDepth,tsl.screenCoordinate.xy,0).r:1
      args.push(tsl.vec4(sample,viewDepth?tsl.varying(viewDepth):tsl.positionView.z.negate(),march?tsl.screenCoordinate.xy:tsl.vec2(0)))
    }
    if (field) {
      const map = dimension === '3D' ? tsl.texture3D(field) : tsl.texture(field)
      // WebGL has combined samplers. Build the actual texture reference
      // there, as requesting a sampler would create a separate WGSL binding.
      if(native)args.push(map,tsl.sampler(map))
      else args.push(map.convert(dimension==='3D'?'texture3D':'texture'))
    }
    if(fuel){
      const f=tsl.texture3D(fuel)
      if(native)args.push(f,tsl.sampler(f))
      else args.push(f.convert('texture3D'))
    }
    if (position) material.positionNode = position
    if (clip) material.vertexNode = clip
    const shade=native ? tsl.wgslFn : tsl.glslFn
    let result=shade(code)(...args)
    if(march){
      result=result.toVar()
      if(!sceneDepth)material.depthNode=eyeDepth(tsl,renderer,result.w.negate())
      result=shade(paint(native))(result,result,...march.keys.map(k=>inputs[k]))
    }
    material.fragmentNode = result
    Object.assign(material, base)
  } else {
    const header = keys.map(k => 'uniform vec4 ' + k + ';').join('\n') + '\nvarying vec4 vLocal, vDetail;\n'+(nozzle?'varying vec4 vNozzle;\n':'')
    const code = fragmentKernel(name, body, inputsForKernel, dimension, false, !!fuel)
    const args = ['vLocal', 'vDetail', ...keys]
    const refs = Object.fromEntries(keys.map(k => [k, { value: uniforms[k] }]))
    if(display)refs.fyLayers={value:0}
    if(nozzle)args.push('vNozzle')
    if(sceneDepth)refs.fyOccluders={value:sceneDepth}
    if(sceneDepth||march)args.push(`vec4(${sceneDepth?'texelFetch(fyOccluders,ivec2(gl_FragCoord.xy),0).r':'1.'},vEyeZ,${march?'gl_FragCoord.xy':'0.,0.'})`)
    if (field) { refs.fyField = { value: field }; args.push('fyField') }
    if(fuel){refs.fyFuel={value:fuel};args.push('fyFuel')}
    // A march writes its own depth, so it needs none of these.
    const depthChunk=part=>march?'':'#include <logdepthbuf_'+part+'>\n'
    material = new ShaderMaterial({
      ...base, uniforms: refs,
      vertexShader: header + (sceneDepth||march ? 'varying float vEyeZ;\n' : '') +
        (march ? glVertex : depthChunk('pars_vertex') + glVertex.trimEnd().slice(0,-1) + logVertex + '}'),
      fragmentShader: depthChunk('pars_fragment') + header + (display?'uniform float fyLayers;\n':'') + (sceneDepth||march ? 'varying float vEyeZ;\n' : '') + (sceneDepth ? 'uniform highp sampler2D fyOccluders;\n' : '') + (field ? 'uniform highp sampler' + dimension + ' fyField;\n' : '') +
        (fuel ? 'uniform highp sampler3D fyFuel;\n' : '') + code +
        (march ? '\n' + paint(false) + (sceneDepth ? '' : glEyeDepth) : '') +
        '\nvoid main(){\n gl_FragColor = ' + name + '(' + args + ');\n' +
        (march ? (sceneDepth ? '' : 'writeEyeDepth(gl_FragColor.w);\n') +
          'gl_FragColor = ' + name + 'Colour(' + ['gl_FragColor','gl_FragColor',...march.keys] + ');\n' : '') +
        (display?displayOutput:'#include <tonemapping_fragment>\n#include <colorspace_fragment>\n')+depthChunk('fragment')+'}'
    })
  }
  material.forceSinglePass = true
  return material
}
