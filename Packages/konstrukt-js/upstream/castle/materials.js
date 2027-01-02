import { canopyMaterial } from './avenue.js'
import { revetmentMaterial } from './revetment.js'
import { DoubleSide, MeshStandardMaterial } from 'three'
import * as T from './textures.js'

/** One weathered material for every name the parts use. Needs a browser canvas. */
export function createCastleMaterials() {
  const w = T.weathered, ash = T.masonry({ seed: 1 }), rub = T.masonry({ seed: 2, course: [.13, .27], block: [.18, .5], wobble: .5, joint: .014, relief: .014, tones: [[176, 152, 114], [160, 136, 102], [188, 166, 128], [146, 128, 100]] })
  const dr = T.masonry({ seed: 4, course: [.3, .36], block: [.5, .9], wobble: .03, joint: .006, relief: .004, tones: [[206, 184, 146], [196, 172, 134]] }), rough = 1
  return {
    scarp: revetmentMaterial(),
    canopy: canopyMaterial(),
    leaf: new MeshStandardMaterial({ color: 0x667339, side: DoubleSide, roughness: 1 }),
    grass: turf(), track: turf(true),
    water: ditchWater(),
    stone: w(ash, { color: 0xfff1da, stain: .46, moss: .5, patch: .4 }), rubble: w(rub, { stain: .35, moss: .7, patch: .2 }), dressed: w(dr, { color: 0xfff4e2, stain: .35, moss: .35, patch: .15 }),
    brick: w(T.brickwork(), { stain: .42, moss: .4, patch: .3 }), tiles: w(T.slates({ metres: 2.4, row: .16, width: [.16, .18], tones: [[158, 84, 58], [142, 72, 52], [170, 98, 68], [126, 68, 54]], moss: .35, seed: 33 }), { stain: 0, moss: .3, patch: .1 }),
    paving: w(T.masonry({ seed: 6, course: [.4, .6], block: [.45, .9], wobble: .12, tones: [[168, 150, 120], [152, 136, 110]] }), { stain: 0, moss: .5 }),
    cobbles: w(T.cobbles(), { stain: 0, moss: .25 }), slate: w(T.slates(), { stain: 0, moss: .25, patch: .1 }), lead: w(T.lead(), { stain: 0, moss: .12, patch: 0, metalness: .25 }),
    thatch: w(T.thatch(), { stain: 0, moss: .4, patch: .2 }), plaster: w(T.plaster(), { stain: .5, moss: .35, patch: .1 }), timber: w(T.boards({ width: .4, tone: [142, 116, 84] }), { stain: 0, moss: 0, patch: 0 }),
    core: w(T.masonry({ seed: 12, course: [.12, .3], block: [.14, .4], wobble: 1, joint: .03, relief: .03, tones: [[172, 152, 120], [150, 132, 104], [186, 168, 136]] }), { stain: 0, moss: .75, patch: 0 }), earth: w(T.plaster({ tone: [122, 98, 66], seed: 21 }), { stain: 0, moss: .5, patch: 0 }),
    door: w(T.boards({ width: .2, tone: [148, 114, 78], seed: 8 }), { stain: 0, moss: 0, patch: 0, side: DoubleSide }), glass: glass(), void: new MeshStandardMaterial({ color: 0x0b0907, roughness: rough }), iron: new MeshStandardMaterial({ color: 0x1b1a19, roughness: .6, metalness: .6 })
  }
}
function glass() {
  const m = new MeshStandardMaterial({ color: 0x2a3230, roughness: .22, metalness: .1 })
  m.customProgramCacheKey = () => 'konstruktjs-castle-glass-v1'
  m.onBeforeCompile = s => {
    s.vertexShader = s.vertexShader.replace('#include <common>', '#include <common>\nvarying vec2 vQ;').replace('#include <begin_vertex>', '#include <begin_vertex>\nvQ=uv;')
    s.fragmentShader = s.fragmentShader.replace('#include <common>', '#include <common>\nvarying vec2 vQ;').replace('#include <map_fragment>', 'vec2 q=vec2(vQ.x+vQ.y*.62,vQ.x-vQ.y*.62)/.13;vec2 e=abs(fract(q)-.5);float c=fract(sin(dot(floor(q),vec2(12.99,78.2)))*4375.5);diffuseColor.rgb*=.6+.9*c;diffuseColor.rgb=mix(diffuseColor.rgb,vec3(.06),smoothstep(.43,.47,max(e.x,e.y)));')
  }
  m.defines = { USE_UV: '' }
  return m
}

function turf(track = false) {
  // The shader replaces this colour; it shows where renderers ignore onBeforeCompile.
  const mat = new MeshStandardMaterial({ roughness: 1 })
  if (track) mat.color.setRGB(.24, .17, .1)
  else mat.color.setRGB(.11, .13, .042)
  mat.customProgramCacheKey = () => track ? 'fort-track' : 'fort-turf'
  mat.onBeforeCompile = shader => {
    if (track) shader.vertexShader = 'varying float verge;\n' + shader.vertexShader.replace('#include <begin_vertex>', '#include <begin_vertex>\nverge=uv.y;')
    shader.fragmentShader = shader.fragmentShader.replace('#include <common>', `
      ${track ? 'varying float verge;' : ''}
      #include <common>
      float turfHash(vec2 p){
        uvec2 v=uvec2(ivec2(p));
        uint h=(v.x*1597334677u)^(v.y*3812015801u);
        h=(h^(h>>16u))*2246822519u;
        return float(h^(h>>13u))/4294967296.;
      }
      float turfNoise(vec2 p){
        vec2 i=floor(p), f=fract(p);
        f=f*f*(3.-2.*f);
        return mix(mix(turfHash(i),turfHash(i+vec2(1,0)),f.x),
                   mix(turfHash(i+vec2(0,1)),turfHash(i+1.),f.x),f.y);
      }
      float fb(vec2 p){
        mat2 r=mat2(1.61,1.34,-1.34,1.61);
        return .48*turfNoise(p)+.31*turfNoise(r*p)+.21*turfNoise(r*r*p);
      }`).replace('#include <color_fragment>', `
      vec3 world=cameraPosition-(vec4(vViewPosition,0.)*viewMatrix).xyz;
      vec2 p=world.xz+world.y*.31;
      float shade=.56*fb(p*.053)+.44*fb(p*.168+11.), thatch=fb(p*2.7);
      vec2 grain=mat2(.825,.565,-.565,.825)*p;
      float detail=1.-smoothstep(.009,.17,length(fwidth(p)));
      float tuft=fb(grain*3.1+thatch*1.6);
      float fleck=turfNoise(grain*42.+vec2(tuft,thatch)*8.)+.7*turfNoise(p*31.+vec2(thatch,tuft)*7.);
      float blade=mix(.5,fleck*.59,detail);
      vec3 sod=mix(vec3(.054,.103,.025),vec3(.255,.244,.079),smoothstep(.26,.79,shade));
      sod*=.28+.58*thatch+.8*blade;
      sod*=1.+detail*(.62*(tuft-.5)+.34*(blade-.5));
      ${track ? `
        float edge=min(verge,7.-verge)+shade*.7+thatch*.56;
        vec3 mud=mix(vec3(.135,.084,.047),vec3(.39,.293,.177),thatch*.63+shade*.37);
        mud*=.61+.56*blade+.26*fb(p*6.+thatch);
        mud*=.75+.25*smoothstep(.0,.44,abs(abs(verge-3.5)-.8));
        sod=mix(sod,mud,smoothstep(1.05,2.1,edge));` : ''}
      float toe=1.-smoothstep(-4.,-3.1,world.y);
      ${track ? 'sod*=1.+toe*.43;' : 'sod=mix(sod,vec3(.183,.205,.059)*(.64+.76*shade+.13*thatch),toe);'}
      diffuseColor.rgb=sod;`)
  }
  return mat
}

// Non-reflecting fallback for scenes without a planar reflection pass.
function ditchWater() {
  const mat = new MeshStandardMaterial({ roughness: .35 })
  mat.color.setRGB(.06, .12, .14) // replaced by the WebGL shader
  mat.onBeforeCompile = shader => {
    shader.fragmentShader = shader.fragmentShader.replace('#include <common>', `
      #include <common>
      ${T.NOISE}`).replace('#include <color_fragment>', `
      vec2 shore=(cameraPosition-(vec4(vViewPosition,0.)*viewMatrix).xyz).xz;
      float wave=fb(shore*vec2(.5,2.5)+fb(shore*.47));
      float fresnel=pow(1.-abs(dot(normalize(vViewPosition),normalize(vNormal))),3.);
      diffuseColor.rgb=mix(vec3(.021,.071,.074),vec3(.265,.356,.385),fresnel)*(.6+wave*.88);`)
  }
  return mat
}
