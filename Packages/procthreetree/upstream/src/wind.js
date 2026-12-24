// Standalone Three.js WebGL shader adapter. Also shipped in the studio ZIP.
// _WIND (normalised RGBA8) = base-to-tip weight, phase, flexibility, span in metres.
import * as T from 'three'

export function windUniforms() {
  const zoneCount = { value: 0 }
  const zones = { value: new Float32Array(8 * 8) }
  const clock = { value: 0 },
    force = { value: 0 },
    breeze = { value: new T.Vector2(1, 0) },
    flutter = { value: 1 },
    flutterHz = { value: 0 },
    period = { value: 0 }
  return {
    clock,
    force,
    breeze,
    flutter,
    flutterHz,
    period,
    zoneCount,
    zones,
    update(
      seconds,
      strength = 0.5,
      {
        direction = 0,
        speed = 1,
        flutter: amount = 1,
        flutterHz: hz = 0,
        loopSeconds = 0,
        fields = [],
      } = {},
    ) {
      if (
        ![seconds, strength, direction, speed, amount, hz, loopSeconds].every(Number.isFinite) ||
        loopSeconds < 0 ||
        hz < 0 ||
        hz > 12 ||
        strength < 0 ||
        strength > 2 ||
        amount < 0 ||
        amount > 2 ||
        speed < 0 ||
        speed > 4
      )
        throw RangeError('Invalid wind settings')
      const a = (direction * Math.PI) / 180
      clock.value = seconds * speed
      period.value = loopSeconds * speed
      force.value = strength
      breeze.value.set(Math.cos(a), Math.sin(a))
      flutter.value = amount
      flutterHz.value = hz
      zoneCount.value = Math.min(8, fields.length)
      for (let i = 0; i < zoneCount.value; i++) zones.value.set(fields[i], i * 8)
    },
  }
}

export function windShader(material, state, height, attribute = '', sway = true, pin = () => '') {
  const original = material.onBeforeCompile
  // Bark changes its key once the tree is cut. The stock key is the text of
  // onBeforeCompile, which is replaced here.
  const stock = material.customProgramCacheKey()
  const key = Object.hasOwn(material, 'customProgramCacheKey') ? material.customProgramCacheKey : () => stock
  material.customProgramCacheKey = () => key.call(material) + '-treewind-' + attribute + '-' + sway + pin()
  material.onBeforeCompile = function (shader, renderer) {
    original.call(this, shader, renderer)
    Object.assign(shader.uniforms, {
      tgTime: state.clock,
      tgPeriod: state.period,
      tgStrength: state.force,
      tgFlutter: state.flutter,
      tgFlutterHz: state.flutterHz,
      tgBreeze: state.breeze,
      tgHeight: height,
      tgZoneCount: state.zoneCount,
      tgZones: state.zones,
    })
    shader.vertexShader =
      `
      #define TG_TREE_WIND
      uniform float tgTime,tgStrength,tgFlutter,tgHeight,tgFlutterHz;
      uniform vec2 tgBreeze;
      uniform float tgPeriod;
      uniform int tgZoneCount;
      uniform vec4 tgZones[16];
      ${pin() ? 'attribute float ' + pin() + ';' : ''}
      // A sprite loop needs whole cycles of each oscillator, including the
      // secondary flutter harmonic. Ordinary viewport wind stays continuous.
      float tgAngle(float rate){
        if(tgPeriod <= 0.)return tgTime*rate;
        float cycles=max(1.,floor(.5+tgPeriod*rate/6.28318530718));
        return fract(tgTime/tgPeriod)*6.28318530718*cycles;
      }
      ${attribute ? 'attribute vec4 ' + attribute + ';' : ''}
      ${sway === 'hang' ? 'attribute vec4 _hang;' : ''}
    ` +
      shader.vertexShader.replace(
        '#include <begin_vertex>',
        `
      #ifdef TG_IMPOSTOR
        vec3 transformed=vec3(0.,tgHeight,0.);
      #else
        #include <begin_vertex>
      #endif
      if(tgStrength>0.){
        vec3 tgRest=transformed;
        mat4 tgMat=modelMatrix;
        #ifdef USE_INSTANCING
          tgMat=tgMat*instanceMatrix;
        #endif
        float tgOffset=dot(tgMat[3].xz,vec2(.21,.33));
        vec2 tgX=tgMat[0].xz,tgZ=tgMat[2].xz;
        float tgXL=length(tgX),tgZL=length(tgZ);
        // Invert the projected basis before applying local sway. Normalising
        // the solved vector keeps the authored amplitude under uniform scale.
        float tgDet=tgX.x*tgZ.y-tgX.y*tgZ.x;
        vec2 tgWind=tgBreeze;
        float tgForce=tgStrength;
        float tgLocalFlutter=tgFlutter;
        if(tgZoneCount>0){
            vec2 velocity=vec2(0.);
            float flutterSum=0.;
            for(int i=0;i<8;i++){
              if(i>=tgZoneCount)break;
              vec4 site=tgZones[2*i], flow=tgZones[2*i+1];
              float factor=site.w<=0.?1.:1.-smoothstep(0.,site.w,distance(site.xyz,tgMat[3].xyz));
              if(flow.w>0.)factor*=1.+.24*sin(tgTime*flow.w+tgOffset);
              velocity+=flow.xy*factor;
              flutterSum+=flow.z*length(flow.xy)*factor;
            }
            float magnitude=length(velocity);
            tgWind=magnitude>.00001?velocity/magnitude:tgBreeze;
            tgForce*=min(2.,magnitude);
            tgLocalFlutter=min(2.,flutterSum/max(.001,magnitude));
        }
        if(tgXL>1e-5 && tgZL>1e-5 && abs(tgDet)>1e-5*tgXL*tgZL){
          tgWind=normalize(vec2(dot(tgWind,vec2(tgZ.y,-tgZ.x)),
                                dot(tgWind,vec2(-tgX.y,tgX.x))))*sign(tgDet);
        }
        float tgGust=sin(tgAngle(1.72)+tgOffset+dot(tgRest.xz,vec2(.35,.22)));
        ${
          sway === 'hang'
            ? `
          // Hanging strands swing from the top. _HANG holds the free length / 4 m and a phase.
          float tgFree=_hang.x*4.;
          float tgSwing=tgFree*min(1.,.35+.4*tgFree)*min(2.,tgForce);
          float tgBeat=6.283185*_hang.y+tgOffset;
          transformed.xz+=tgWind*tgSwing*(.035+.05*tgGust+.028*sin(tgAngle(2.3)+tgBeat));
          transformed.xz+=vec2(-tgWind.y,tgWind.x)*tgSwing*.022*sin(tgAngle(1.37)+tgBeat*1.7);
        `
            : sway
            ? `
          float tgWeight=clamp(tgRest.y/max(.001,tgHeight),0.,1.);
          ${pin() ? 'tgWeight *= 1. - ' + pin() + ';' : ''}
          float tgSway=tgForce*tgWeight*tgWeight*min(1.,tgHeight*.55);
          transformed.xz+=tgWind*tgSway*(.084+.112*tgGust+.047*sin(tgAngle(2.45)+tgRest.y+tgOffset));
        `
            : ''
        }
        ${
          attribute
            ? `
          vec4 tgLeaf=${attribute};
          float tgPhase=6.283185*tgLeaf.y+tgOffset;
          float tgRate=tgFlutterHz>0.?6.283185*tgFlutterHz:(8.+tgLeaf.z*7.);
          float tgT=tgAngle(tgRate)+tgPhase;
          float tgTip=tgLeaf.x*tgLeaf.x*tgLeaf.w*tgForce*tgLocalFlutter*(.055+.13*tgLeaf.z);
          float tgWave=sin(tgT)+.34*sin(tgAngle(tgRate*1.71)+2.71*tgPhase);
          transformed+=tgTip*(.78+.27*tgGust)*(normal*tgWave+vec3(tgWind.x,.35,tgWind.y)*.48*cos(tgT));
        `
            : ''
        }
      }
    `,
      )
  }
  material.needsUpdate = true
  return () => {
    material.onBeforeCompile = original
    material.customProgramCacheKey = key
    material.needsUpdate = true
  }
}

export function windShadows(mesh, install) {
  mesh.customDepthMaterial = new T.MeshDepthMaterial({ depthPacking: T.RGBADepthPacking })
  mesh.customDistanceMaterial = new T.MeshDistanceMaterial()
  for (const mat of [mesh.customDepthMaterial, mesh.customDistanceMaterial]) {
    mat.map = mesh.material.map
    mat.alphaTest = mesh.material.alphaTest
    mat.side = mesh.material.side
    install(mat)
  }
}

// Use on a freshly loaded GLB. Skeletal meshes keep their own branch motion.
export function attachTreeWind(
  root,
  { height = new T.Box3().setFromObject(root).getSize(new T.Vector3()).y } = {},
) {
  const state = windUniforms(),
    undo = []
  root.traverse((mesh) => {
    if (!mesh.isMesh || Array.isArray(mesh.material)) return
    const attributes = mesh.geometry.attributes
    const attribute = attributes._wind ? '_wind' : attributes.wind ? 'wind' : ''
    if (mesh.isSkinnedMesh && !attribute) return
    const original = mesh.material,
      depth = mesh.customDepthMaterial,
      distance = mesh.customDistanceMaterial
    const material = (mesh.material = original.clone())
    const install = (m) =>
      windShader(m, state, { value: height }, attribute, attributes._hang ? 'hang' : !mesh.isSkinnedMesh, () =>
        attributes._rootpin ? '_rootpin' : attributes.rootPin ? 'rootPin' : '',
      )
    install(material)
    windShadows(mesh, install)
    undo.push(() => {
      material.dispose()
      mesh.customDepthMaterial.dispose()
      mesh.customDistanceMaterial.dispose()
      mesh.material = original
      mesh.customDepthMaterial = depth
      mesh.customDistanceMaterial = distance
    })
  })
  return {
    update: state.update,
    dispose() {
      for (const restore of undo.splice(0)) restore()
    },
  }
}
