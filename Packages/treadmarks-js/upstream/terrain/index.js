import { terrain, install } from './tracks.js'
import { grainMaterial } from './grain.js'

const number = x => x.toFixed(5)

function attach(material, bed) {
  if (!material?.isMeshStandardMaterial || material.isNodeMaterial)
    throw TypeError('Expected a standard ground material')
  const compile = material.onBeforeCompile, key = material.customProgramCacheKey
  const p = grainMaterial(bed)
  const varyings = 'varying vec4 tmLoad; varying vec3 tmWorld;' + (bed.pools ? ' varying vec2 tmSlopeXZ;' : '')
  return install(material, {
    // The grain map is unique to this attachment, including its baked
    // constants and uniforms. The host material can outlive that map.
    customProgramCacheKey() { return key.call(this) + ':relief:' + bed.kind + ':' + p.map.id },
    onBeforeCompile(shader, renderer) {
      compile.call(this, shader, renderer)
      shader.uniforms.tmPhase = { value: p.phase }
      if (p.leaves || p.sand) shader.uniforms.tmWarp = { value: p.warp }
      shader.uniforms.tmAggregate = { value: p.map }
      if (bed.wake) shader.uniforms.tmWake = { value: bed.wake.waves }
      if (bed.environment) shader.uniforms.tmEnvironment = { value: bed.environment }
      if (bed.occluder) shader.uniforms.tmOccluder = { get value() { return p.occluder() } }
      shader.vertexShader = shader.vertexShader
        .replace('#include <common>', '#include <common>\nattribute vec4 tmBed; ' + varyings +
          (bed.pools ? ' attribute vec2 tmClay;' : ''))
        .replace('#include <project_vertex>', '#include <project_vertex>\ntmLoad = tmBed; tmWorld = transformed;' +
          (bed.pools ? ' tmSlopeXZ = tmClay;' : ''))
      shader.fragmentShader = shader.fragmentShader
        .replace('#include <common>', '#include <common>\nuniform sampler2D tmAggregate; uniform vec4 tmPhase; ' + varyings +
          (p.leaves || p.sand ? ' uniform vec2 tmWarp;' : '') +
          (bed.wake ? ' uniform vec4 tmWake[8];' : '') + (bed.occluder ? ' uniform mat4 tmOccluder;' : '') +
          (bed.environment ? ' uniform samplerCube tmEnvironment;' : ''))
        .replace('#include <lights_physical_fragment>', `
          ${bed.pools ? `
            vec3 tmN = normalize(vec3(tmSlopeXZ.x, 1., tmSlopeXZ.y));
            vec3 tmBedNormal = mat3(viewMatrix)*tmN;
          ` : `
            vec3 tmN = inverseTransformDirection(nonPerturbedNormal, viewMatrix);
            vec3 tmBedNormal = nonPerturbedNormal;
          `}
          vec3 tmAxis = tmN * tmN;
          float tmWall = 1. - tmAxis.y;
          tmAxis *= tmAxis;
          tmAxis /= max(dot(tmAxis, vec3(1.)), .001);
          vec3 tmP = tmWorld * ${number(p.frequency)} + vec3(tmPhase.x, 0., tmPhase.y);
          ${p.mud ? 'tmP.y -= max(tmLoad.z,0.) * '+number(p.frequency)+';' : ''}
          vec2 tmChart = tmP.xz;
          ${p.leaves ? 'tmChart += .026 * sin(tmWorld.zx * vec2(3.12, 2.45) + tmWarp);' : ''}
          ${p.sand ? 'tmChart += .064 * sin(tmWorld.zx * vec2(13.71, 19.8) + tmWarp);' : ''}
          vec4 tmY = texture2D(tmAggregate, tmChart);
          vec3 tmDx = dFdx(tmP), tmDy = dFdy(tmP);
          vec4 tmX = vec4(.5), tmZ = vec4(.5);
          if (tmAxis.y < .998) {
            tmX = textureGrad(tmAggregate, tmP.zy, tmDx.zy, tmDy.zy);
            tmZ = textureGrad(tmAggregate, tmP.xy, tmDx.xy, tmDy.xy);
          }
          vec4 tmChip = tmX*tmAxis.x + tmY*tmAxis.y + tmZ*tmAxis.z;
          vec3 tmSlope = vec3(0., tmX.g-.5, tmX.r-.5) * tmAxis.x +
            vec3(tmY.r-.5, 0., tmY.g-.5) * tmAxis.y + vec3(tmZ.r-.5, tmZ.g-.5, 0.) * tmAxis.z;
          float tmBasin = tmLoad.z, tmPress = tmLoad.x;
          float tmMoved = clamp(tmWall + abs(tmLoad.y)*2.1, 0., 1.);
          float tmCrack = (1.-tmChip.a) * max(0., tmMoved - .85*tmPress) * ${number(p.fracture)} * (1.-tmBasin);
          float tmWeight = ${number(p.host)} * (1. - .86*tmWall) * (1. - .62*tmPress);
          ${p.second ? `
            vec3 tmFine = tmP * ${number(p.second)} + vec3(.34,.14,.71) + vec3(tmPhase.z, 0., tmPhase.w);
            vec4 tmFy = texture2D(tmAggregate,tmFine.xz);
            vec4 tmFx = vec4(.5), tmFz = vec4(.5);
            if (tmAxis.y < .998) {
              tmFx = textureGrad(tmAggregate,tmFine.zy,tmDx.zy*${number(p.second)},tmDy.zy*${number(p.second)});
              tmFz = textureGrad(tmAggregate,tmFine.xy,tmDx.xy*${number(p.second)},tmDy.xy*${number(p.second)});
            }
            vec4 tmGrit = tmFx*tmAxis.x + tmFy*tmAxis.y + tmFz*tmAxis.z;
            vec3 tmPoreSlope = vec3(0.,tmFx.g-.5,tmFx.r-.5)*tmAxis.x +
              vec3(tmFy.r-.5,0.,tmFy.g-.5)*tmAxis.y + vec3(tmFz.r-.5,tmFz.g-.5,0.)*tmAxis.z;
          ` : ''}
          ${p.snow ? `
            tmWeight *= 1.-smoothstep(.064,.46,tmWall);
            tmSlope *= .86-.39*tmWall;
            tmSlope += tmPoreSlope*(.64+.62*tmWall);
          ` : ''}
          ${p.mud ? `
            float tmDepth = max(tmLoad.z,0.);
            tmBasin = smoothstep(.00004,.0046,tmDepth);
            float tmBand = ${bed.pools ? 'smoothstep(-.011,.0006,tmLoad.z) * smoothstep(.046,.37,tmLoad.y)' : '0.'};
            float tmSeep = smoothstep(-.19,.47,tmLoad.y)*(.24+.76*tmWall);
            float tmMoist = clamp(${number(p.moisture)} * (.075 + .4*tmPress +
              .492*smoothstep(.04,.77,tmLoad.y) + .36*tmBand + .054*tmMoved + .357*tmSeep - .14*tmWall) + .45*tmBasin, 0., 1.);
            float tmDry = (1.-smoothstep(.18,.75,tmMoist)) * (1.-smoothstep(.07,.53,tmWall));
            float tmFirm = tmPress * (1.-tmWall);
            float tmTear = (1.-tmChip.a)*smoothstep(.15,.83,tmWall)*(1.-.43*tmMoist);
            tmCrack = (1.-tmChip.a)*.71*tmDry + .73*tmTear;
            tmWeight *= (1.-smoothstep(.09,.46,tmWall)) * tmDry;
            tmSlope *= .86 + .16*tmDry - .31*tmFirm + .44*tmTear;
            tmSlope += tmPoreSlope*(.64+.47*tmWall-.23*tmMoist);
          ` : ''}
          vec3 tmMicro = mat3(viewMatrix)*tmSlope;
          ${p.leaves ? `
            vec3 tmSoil = texture2D(tmAggregate, (tmP.xz+.46*tmP.y) * 4.71 + tmPhase.zw).rgb;
            tmMicro *= 1. - .53*smoothstep(.08,.68,tmPress);
            tmMicro += mat3(viewMatrix)*vec3(tmSoil.r-.5,0.,tmSoil.g-.5)*.49;
          ` : ''}
          normal = normalize(mix(tmBedNormal, normal, tmWeight*(1.-tmBasin)) +
            tmMicro * ${number(p.scale)} * (1.-.94*tmBasin));
          vec3 tmUp = mat3(viewMatrix)*vec3(0.,1.,0.);
          ${p.mud ? `
            vec2 tmWaves = vec2(0.);
            ${bed.wake ? `
              // Approximate shoaling over a submerged rib. Shallow
              // wave fronts slow and lose energy as they meet the clay.
              float tmChannel = smoothstep(.001,.023,tmDepth);
              if (tmDepth > 0.) for (int i=0; i<8; i++) {
                vec4 wake = tmWake[i];
                vec2 d = tmWorld.xz - wake.xy;
                float r = sqrt(dot(d,d) + .000001);
                float life = wake.w < 0. ? ${number(bed.wake.impactDuration)} : ${number(bed.wake.duration)};
                float tail = smoothstep(0.,.019,wake.z) * (1.-smoothstep(.068,life,wake.z));
                float front = r-(.452+.074*tmChannel)*wake.z;
                float crest = 1.-smoothstep(.005,.102,abs(front));
                tmWaves += d/r * ((.016+.032*tmChannel)*abs(wake.w)*tail*crest * cos(178.*front));
              }
            ` : ''}
            vec3 tmWaterNormal = mat3(viewMatrix)*vec3(tmWaves.x,1.,tmWaves.y);
            // The liquid climbs a little along the edge of the cavity.
            tmWaterNormal = normalize(tmWaterNormal + (.021*(1.-smoothstep(.0006,.0023,tmDepth)))*(tmBedNormal - tmUp));
            // The liquid has its own reflected direction. Keep lighting
            // the submerged clay with its own normal through the shoals.
          ` : 'normal = normalize(mix(normal, tmUp, tmBasin*.77));'}
          float tmShade = (1. + (tmChip.b-.5)*${number(p.contrast)}*(1.-tmBasin)) * (1.-tmCrack);
          vec3 tmCut = vec3(${p.cut.map(number).join(',')});
          float tmUnder = clamp(.27*tmWall + .565*tmPress + .3*tmMoved, 0., .886);
          ${p.leaves ? `
            float tmPacked = smoothstep(.016,.345,tmPress);
            vec3 tmLitter = vec3(.039,.019,.011) + vec3(.464,.242,.094) * tmChip.b * tmChip.b;
            diffuseColor.rgb = mix(diffuseColor.rgb, tmLitter,
              (.863+.12*tmChip.a) * (1.-.76*tmPacked) * (1.-.61*tmWall));
            tmUnder = clamp(.846*tmPacked + .117*tmWall + .16*max(0.,tmLoad.y), 0., .947);
            tmShade *= (.66 + .83*tmSoil.b) * (1.-.19*tmPacked);
          ` : ''}
          ${p.snow ? `
            tmUnder = max(tmUnder, .879*smoothstep(.096,.72,tmWall));
            tmShade *= 1.+(tmGrit.b-.5)*(.147+.272*tmWall);
          ` : ''}
          ${p.sand ? 'tmUnder = .16*tmWall + .32*tmPress + .14*tmMoved;' : ''}
          ${p.mud ? `
            tmUnder = max(tmUnder, .926*smoothstep(.096,.69,tmWall));
            float tmMineral = .31 + .69*max(tmWall,.88*tmPress);
            float tmPores = 1.-smoothstep(.179,.38,tmGrit.b);
            tmShade *= (1. + ((tmGrit.b-.5)*${number(p.mud.grit)}-.28*tmPores)*tmMineral) *
              (1.-.52*tmMoist) * (1.-.243*tmSeep-.165*tmBand);
          ` : ''}
          diffuseColor.rgb = mix(diffuseColor.rgb, tmCut, tmUnder) * (tmLoad.w * tmShade);
          float tmWetRoughness = mix(max(${number(p.floor)}, roughnessFactor), ${number(p.rough)}, tmMoved);
          roughnessFactor = mix(max(.21, tmWetRoughness), .087, tmBasin);
          ${p.leaves ? `
            float tmDew = smoothstep(.71,.91,tmSoil.b) * tmPacked * ${number(p.moisture)};
            roughnessFactor = mix(roughnessFactor, .31, min(1.,tmDew*2.7));
          ` : ''}
          ${p.mud ? `
            roughnessFactor = mix(.892, .431, tmMoist) + .127*tmWall*tmMoist;
            roughnessFactor = mix(roughnessFactor, .584, tmBasin);
          ` : ''}
          ${p.snow ? `
            float tmCrystal = smoothstep(.78,.97,tmChip.b) * (1.-tmWall) * (1.-.72*tmPress);
            float tmIce = smoothstep(.34,.82,tmPress) * smoothstep(.26,.79,tmLoad.y) *
              (1.-smoothstep(.26,.72,tmWall));
            roughnessFactor = mix(mix(roughnessFactor,.267,tmIce),.185,tmCrystal);
            diffuseColor.rgb *= mix(vec3(1.),vec3(.76,.895,1.),tmIce);
          ` : ''}
          ${p.sand ? `
            float tmQuartz = smoothstep(.78,.955,tmChip.b) * (1.-.56*tmWall);
            roughnessFactor = mix(roughnessFactor,.21,tmQuartz);
          ` : ''}
          #include <lights_physical_fragment>
        `)
      if (p.snow) shader.fragmentShader = shader.fragmentShader.replace('#include <opaque_fragment>', `
        float tmFacet = clamp(dot(normalize(vViewPosition), normalize(normal + .75 * tmMicro)), 0., 1.);
        outgoingLight += min(outgoingLight, vec3(1.)) * tmCrystal * (.22 + .76 * pow(tmFacet, 8.));
        outgoingLight += vec3(.012,.036,.076) * smoothstep(.18,1.,tmLoad.y) * tmLoad.w;
        outgoingLight += vec3(.023,.055,.092) * tmIce * tmLoad.w;
        #include <opaque_fragment>
      `)
      if (p.sand) shader.fragmentShader = shader.fragmentShader.replace('#include <opaque_fragment>', `
        float tmFacet = clamp(dot(normalize(vViewPosition),normalize(normal + 1.31*tmMicro)),0.,1.);
        outgoingLight += min(outgoingLight,vec3(1.)) * tmQuartz * (.14 + .93 * pow(tmFacet,13.));
        #include <opaque_fragment>
      `)
      if (bed.wake) shader.fragmentShader = shader.fragmentShader.replace('#include <opaque_fragment>', `
        vec3 tmView = normalize(vViewPosition);
        // A meniscus reflects a narrow lobe around the water normal.
        // Mixing the bank normal here would drag an entire horizon across a pixel.
        vec3 tmReflect = inverseTransformDirection(reflect(-tmView, tmWaterNormal), viewMatrix);
        float tmNV = clamp(dot(tmWaterNormal, tmView), 0., 1.);
        ${bed.environment ? `
          vec3 tmDir = tmReflect * vec3(${bed.environment.isRenderTargetTexture ? '1.' : '-1.'},1.,1.);
          vec3 tmT = vec3(-tmDir.y,tmDir.x,0.) * .009;
          vec3 tmB = cross(tmDir,tmT);
          vec3 tmSky = textureCube(tmEnvironment, tmDir).rgb * .32 +
            (textureCube(tmEnvironment, tmDir + tmT).rgb + textureCube(tmEnvironment, tmDir - tmT).rgb +
             textureCube(tmEnvironment, tmDir + tmB).rgb + textureCube(tmEnvironment, tmDir - tmB).rgb) * .17;
        ` : `
          vec3 tmSky = mix(vec3(.86,.875,.896),vec3(.34,.459,.601),smoothstep(.03,.89,tmReflect.y));
          tmSky = mix(vec3(.096,.117,.086),tmSky,smoothstep(.012,.177,tmReflect.y));
        `}
        // Dielectric interface, then the refracted path through silt.
        // Only the submerged substrate carries its mineral texture.
        float tmFresnel = .02037 + .97963 * pow(1.-tmNV,5.);
        // A bank facing away from the sky ray shelters the thin film
        // beside it. Its tangent plane stops occluding at greater depth.
        float tmShelter = mix(smoothstep(-.17,.54,dot(tmN,tmReflect)),1.,smoothstep(.001,.009,tmDepth));
        float tmAccess = smoothstep(-.04,.18,tmReflect.y) * mix(.74,1.,tmLoad.w) * tmShelter;
        float tmPath = tmDepth / sqrt(.4375 + .5625*tmNV*tmNV);
        float tmThrough = exp(-tmPath * 68.);
        float tmGrazing = 1. - clamp(dot(tmView,normal),0.,1.);
        float tmCoat = tmMoist*(1.-tmBasin)*tmLoad.w;
        float tmFacing = dot(reflect(-tmView, normal), tmUp);
        float tmLobe = smoothstep(-.16,.71,tmFacing);
        vec3 tmGlaze = vec3(.575,.594,.615) * (.019+.068*pow(tmGrazing,3.));
        vec3 tmBank = outgoingLight + tmGlaze * tmCoat * mix(.26,1.,tmLobe) + diffuseColor.rgb * (.25*tmMoved);
        vec3 tmSilt = vec3(.061,.036,.018) * (.46 + .54*tmLoad.w);
        vec3 tmBody = mix(tmSilt,tmBank,tmThrough);
        tmSky = mix(vec3(dot(tmSky,vec3(.2126,.7152,.0722))),tmSky,.14);
        ${bed.occluder ? `
          // Angular coverage of a nearby object missing from the distant probe.
          vec3 tmEye = (tmOccluder*vec4(tmWorld,1.)).xyz;
          vec3 tmRay = (tmOccluder*vec4(tmReflect,0.)).xyz;
          float tmRange = max(0.,-dot(tmEye,tmRay)/max(.000001,dot(tmRay,tmRay)));
          float tmClear = length(tmEye+tmRay*tmRange);
          float tmBlur = .071+.23*min(1.7,tmRange);
          tmSky *= .133 + .867 * smoothstep(1.-tmBlur,1.+tmBlur,tmClear);
        ` : ''}
        outgoingLight = mix(tmBody,tmSky*2.96,tmFresnel*tmBasin*tmAccess);
        #include <opaque_fragment>
      `)
      else if (p.sky > 0) shader.fragmentShader = shader.fragmentShader.replace('#include <opaque_fragment>', `
        vec3 tmView = normalize(vViewPosition);
        vec3 tmReflect = inverseTransformDirection(reflect(-tmView, normal), viewMatrix);
        float tmFresnel = .035 + .61 * pow(1. - clamp(dot(normal, tmView), 0., 1.), 4.);
        float tmOpen = smoothstep(-.05, .39, tmReflect.y) * mix(.2, 1., tmLoad.w);
        vec3 tmSky = mix(vec3(1.31,1.08,.94), vec3(.43,.64,.91), max(0.,tmReflect.y));
        outgoingLight += tmSky * tmFresnel * tmOpen * (${number(p.sky)} * (.33+.44*tmPress) + .99*tmBasin);
        #include <opaque_fragment>
      `)
    },
  })
}

export const createTerrainTracks = options => terrain(options, attach)
