import { nativeLeaf } from './plants/native-leaves.js'
import { setLeafOpacity, sortLeafDraw, leafShadow } from './leaf-opacity.js'
import { leafWind } from './leaf-wind.js'
import { windUniforms, windShader, windShadows } from './wind.js'
import { leafMapKeys, barkMapKeys, cutMapKeys } from './designer.js'
import { isRigid } from './nature/catalog.js'
import { produceLimits } from './nature/produce-catalog.js'
import { conditionMaterial } from './conditions.js'
import { isRock } from './rocks/catalog.js'
import { isMineral } from './rocks/minerals/catalog.js'
import { mineralShader, mineralUniforms } from './rocks/minerals/shader.js'
import { growthParameters } from './growth.js'
import * as T from 'three'
import { isTreeMesh, meshAtlas, plantKind, usesBranchCards } from './plants/catalog.js'
import { branchCardTiles } from './plants/gum-spray.js'
import { shootScale } from './plants/shrub-shoot.js'
import { createSpeciesPicker } from './catalog.js'
import { applyBarkShader } from './bark-shader.js'
import { cutEnds } from './cut-wood.js'
import { grow } from './grow.js'
import { treeFlower } from './tree-flowers.js'
import { foliageProfile } from './foliage.js'
import { organShape } from './designer.js'
import { rules } from './rules.js'
import { generateMaps } from './maps.js'
// Apply the key's shadow visibility before adding transmitted light.
const leafLight = T.ShaderChunk.lights_fragment_begin.replace(
  /(getDirectionalLightInfo\([\s\S]*?)(RE_Direct\()/,
  `$1
  reflectedLight.directDiffuse += leafTransmission * directLight.color * mix(diffuseColor.rgb,sqrt(max(vec3(0.),diffuseColor.rgb)),.33)
    * (.098 * max(0.,-dot(geometryNormal,directLight.direction))
      + .024 * pow(max(0.,-dot(geometryViewDir,directLight.direction)),4.));
  $2`,
)

// A needle shoot is a tuft, not a blade with an underside. Light both faces of
// its card from above, or half of a blue crown takes on the colour of the soil.
const bothFaces = (where) => T.ShaderChunk.normal_fragment_begin.replace(
  'gl_FrontFacing ? 1.0 : - 1.0',
  where === true ? '1.0' : `gl_FrontFacing || ${where} ? 1.0 : - 1.0`,
)
// So is the leafy shoot on a shrub's card. Its flowers have tiles of their own.
function shootFaces(p) {
  if (!usesBranchCards(p) || plantKind[p.species] !== 'shrub') return false
  const tiles = branchCardTiles(p, organShape(p))
  return tiles.includes(2) ? '(vMapUv.x > .5 || vMapUv.y > .5)' : tiles.includes(3) ? 'vMapUv.x > .5' : '(vMapUv.x > .5 && vMapUv.y < .5)'
}

const petalled = (p) => treeFlower(p) || (foliageProfile(p).axillary === 'ulmo' && organShape(p) === 'bloom')

// The graph preview and the generated mesh share the same thin-leaf lighting.
export function applyLeafLighting(shader, p) {
  // Petals show their own colour from behind, not the leaf's underside.
  const petals = petalled(p) ? ' && (vMapUv.y < .5' + (isTreeMesh(p) ? ' || vMapUv.x < .5' : '') + ')' : ''
  shader.uniforms.leafTransmission = {
    get value() {
      return p.transmission ?? (p.species === 'Bloodroot' && p.detail === 'closeup' ? 0 : 1)
    },
  }
  shader.uniforms.undersideMix = {
    get value() {
      return p.shader?.output?.unlit ? 0 : (p.undersideMix ?? 0)
    },
  }
  const under = new T.Color()
  shader.uniforms.underColour = {
    get value() {
      return under.set(p.underside ?? '#ffffff')
    },
  }
  shader.fragmentShader =
    'uniform float leafTransmission, undersideMix; uniform vec3 underColour;\n' +
    shader.fragmentShader
      .replace(
        '#include <map_fragment>',
        `#include <map_fragment>
   if(!gl_FrontFacing && undersideMix>0.${petals}) {
     float brightness=dot(diffuseColor.rgb,vec3(.2126,.7152,.0722));
     diffuseColor.rgb=mix(diffuseColor.rgb,underColour*pow(max(0.,brightness),.5-.24*undersideMix*undersideMix),undersideMix);
   }`,
      )
      .replace('#include <lights_fragment_begin>', leafLight)
      // Smoothed crown normals can point past the viewer even after
      // Three flips the back face. Fade only the direct highlight
      // as it crosses that horizon, leaving transmitted light intact.
      .replace(
        '#include <lights_fragment_end>',
        `#include <lights_fragment_end>
        reflectedLight.directSpecular *= smoothstep(0., .5, dot(geometryNormal, geometryViewDir));`,
      )
      .replace(
        '#include <alphatest_fragment>',
        `#include <alphatest_fragment>
        #ifdef USE_ALPHATEST
          diffuseColor.a = opacity;
        #endif`,
      )
}

export function nativePanel(p) {
  const native = nativeLeaf(p)
  if (!native) return ''
  if (native.herb) return 'vMapUv.x > .5 && vMapUv.x < .75 && vMapUv.y > .525 && vMapUv.y < .75'
  return usesBranchCards(p) && !p.legacyBranchCards ? 'true' : 'vMapUv.y < .5 || vMapUv.x < .5'
}

export class ThreeJSTreeGen extends T.Group {
  constructor(input = {}, prepared = {}) {
    super()
    this.recipe = rules(input)
    // Shaders retain this object across editor builds. The serialised recipe
    // stays at the user's unscaled dimensions for subsequent edits.
    const p = (this.parameters = { ...growthParameters(this.recipe) })
    this.name = p.species
    const { wood, foliage, leaves } = prepared.geometry ?? grow(this.recipe)
    this.stats = { leaves, triangles: (wood.index.count + foliage.index.count) / 3 }
    leafWind(foliage, leaves, p)
    const wind = windUniforms()
    const height = {
      get value() {
        return p.height
      },
    }
    this.bindImpostorWind = (mesh) => {
      windShader(mesh.material, wind, height)
      windShader(mesh.customDepthMaterial, wind, height)
    }
    this.updateWind = (seconds, amount = 0.5, options) =>
      wind.update(
        seconds,
        isRigid(p) ? 0 : amount * (p.asset === 'nature' ? Math.min(1, p.height * 0.55) : 1),
        options,
      )
    this.maps = {}
    // Bark with sawn or broken ends reads one more set of maps. A tree without
    // any keeps the plain program.
    this.setCutWood = (maps) => {
      const changed = !maps !== !this.maps.cut
      if (maps) this.maps.cut = maps
      else delete this.maps.cut
      if (changed) this.children[0].material.needsUpdate = true
    }
    this.rebuildGeometry = (next) => {
      const spec = rules({ ...this.recipe, ...next })
      const effective = growthParameters(spec)
      if (
        JSON.stringify(spec.images) !== JSON.stringify(this.recipe.images) ||
        JSON.stringify(spec.shader) !== JSON.stringify(this.recipe.shader) ||
        JSON.stringify(spec.phenology) !== JSON.stringify(this.recipe.phenology)
      )
        throw Error('Material changes require a new tree')
      if (
        p.asset === 'rock' &&
        Object.keys(p).some(
          (key) =>
            !['height', 'depth', 'width', 'detail', 'shader'].includes(key) && effective[key] !== p[key],
        )
      )
        throw Error('Material changes require a new rock')
      if (
        [
          ...(Boolean(spec.epiphytes) !== Boolean(this.recipe.epiphytes) ? ['epiphytes'] : []),
          ...(meshAtlas(spec) !== meshAtlas(this.recipe) ? ['detail'] : []),
          ...leafMapKeys,
          ...(usesBranchCards(spec) ? ['detail', 'youngBark', 'organDensity', 'organSize'] : []),
          'prairieMesh',
          ...barkMapKeys,
          'seed',
          ...(conditionMaterial(effective) !== effective || conditionMaterial(p) !== p ? ['habit'] : []),
          'species',
          'shape',
          'variant',
          ...(this.recipe.frondWidth ? ['frondWidth', 'frondArch', 'unfurl'] : []),
          ...(this.recipe.planes ? ['density', 'variation', 'patchCards'] : []),
          'leaf',
          'tips',
          'bark',
          'ridges',
          'barkDevelopment',
          'scars',
          'lichen',
          'barkType',
          'weathering',
          'spots',
          'spines',
          ...(this.recipe.ageing === undefined ? [] : [...Object.keys(produceLimits), 'produceCut']),
          'roughness',
          'veins',
          'resolution',
          'barkResolution',
        ].some((k) => effective[k] !== p[k]) || shootScale(effective) !== shootScale(p)
      )
        throw Error('Material changes require a new tree')
      const result = grow(spec)
      leafWind(result.foliage, result.leaves, effective)
      for (const mesh of this.children) {
        mesh.geometry.dispose()
        mesh.geometry = mesh.name === 'bark' ? result.wood : result.foliage
        mesh.visible = mesh.geometry.index.count > 0
      }
      const ends = cutEnds(effective)
      if (ends !== cutEnds(p) || (ends && cutMapKeys.some((k) => effective[k] !== p[k]))) {
        const old = this.maps.cut
        this.setCutWood(ends && generateMaps(spec, 'cut'))
        if (old) for (const map of Object.values(old)) map.dispose()
      }
      this.syncRecipe(spec)
      this.stats = {
        leaves: result.leaves,
        triangles: (result.wood.index.count + result.foliage.index.count) / 3,
      }
      this.bounds.setFromObject(this, true)
    }
    for (const [kind, geo] of [
      ['bark', wood],
      ['leaf', foliage],
    ]) {
      const isLeaf = kind === 'leaf'
      const panel = isLeaf ? nativePanel(p) : ''
      const needles = isLeaf && (!!foliage.userData.coniferShoots || ['kanuka', 'rangiora'].includes(foliageProfile(p).marks) || shootFaces(p)) && !p.leafRounding
      const maps = (this.maps[kind] = prepared[kind] ?? generateMaps(this.recipe, kind))
      const material = new T.MeshStandardMaterial({
        name: kind,
        toneMapped: !p.shader?.output?.unlit,
        map: maps.albedo,
        normalMap: maps.normal,
        roughnessMap: maps.orm,
        metalness: 1,
        metalnessMap: maps.orm,
        aoMap: maps.orm,
        side: T.DoubleSide,
        alphaTest: isLeaf ? 0.43 : 0,
        alphaToCoverage: Boolean(panel),
        vertexColors: true,
      })
      material.onBeforeCompile = (shader) => {
        // The graph may contain its own volume lighting and painted shadows.
        // Preserve depth, cutouts, fog and wind in unlit mode.
        shader.uniforms.graphUnlit = {
          get value() {
            return +(p.shader?.output?.unlit === true)
          },
        }
        shader.fragmentShader =
          'uniform float graphUnlit;\n' +
          shader.fragmentShader.replace(
            '#include <opaque_fragment>',
            'if(graphUnlit>0.5) outgoingLight=diffuseColor.rgb;\n#include <opaque_fragment>',
          )
        if (p.asset === 'rock') mineralUniforms(shader, p)
        if (isMineral(p.species)) mineralShader(shader)
        if (p.asset === 'rock') return
        if (panel) {
          shader.fragmentShader = shader.fragmentShader.replace('#include <color_fragment>',
            `#include <color_fragment>
             if (!gl_FrontFacing && (${panel})) diffuseColor.rgb = diffuseColor.rgb * vec3(1.27,1.19,1.32) + vec3(.026,.029,.015);`)
        }
        if (!isLeaf) {
          if (!p.asset) applyBarkShader(shader, p, () => this.maps.cut)
        } else {
          applyLeafLighting(shader, p)
          if (needles)
            shader.fragmentShader = shader.fragmentShader.replace(
              '#include <normal_fragment_begin>',
              bothFaces(needles),
            )
          // A normal that points past the viewer would mirror the sky. Reflect it.
          if (needles && needles !== true)
            shader.fragmentShader = shader.fragmentShader.replace(
              '#include <normal_fragment_maps>',
              `#include <normal_fragment_maps>
              if (${needles}) {
                vec3 toViewer = normalize(vViewPosition);
                normal -= 2. * min(0., dot(normal, toViewer)) * toViewer;
              }`,
            )
        }
      }
      material.customProgramCacheKey = () =>
        isMineral(p.species) ? 'mineral' : p.asset === 'rock' ? 'stone' : (p.asset ?? '') + kind + panel + (needles ? 'needles' + (needles === true ? '' : needles) : '') +
        (isLeaf && petalled(p) ? 'flower' + isTreeMesh(p) : '') + (!isLeaf && this.maps.cut ? 'cut' : '')
      if (p.asset === 'rock' && !isLeaf) material.name = 'stone'
      const mesh = new T.Mesh(geo, material)
      mesh.name = kind
      mesh.castShadow = true
      mesh.receiveShadow = true
      mesh.visible = geo.index.count > 0
      if (p.asset !== 'rock') {
        if (isLeaf) {
          setLeafOpacity(material, p.leafOpacity)
          sortLeafDraw(mesh)
        }
        const install = (mat) => {
          if (isLeaf && mat !== material) leafShadow(mat, p)
          windShader(mat, wind, height, isLeaf ? 'wind' : '', true, () =>
            !isLeaf && p.rootSite ? 'rootPin' : '',
          )
        }
        install(material)
        windShadows(mesh, install)
      }
      this.add(mesh)
    }
    if (cutEnds(p)) this.setCutWood(prepared.cut ?? generateMaps(this.recipe, 'cut'))
    this.bounds = prepared.geometry?.bounds ?? new T.Box3().setFromObject(this, true)
  }
  syncRecipe(recipe) {
    if (!!this.recipe.rootSite !== !!recipe.rootSite) {
      const bark = this.children[0]
      for (const pass of [bark.material, bark.customDepthMaterial, bark.customDistanceMaterial])
        if (pass) pass.needsUpdate = true
    }
    if (isMineral(this.recipe.species) !== isMineral(recipe.species)) this.children[0].material.needsUpdate = true
    const effective = growthParameters(recipe)
    for (const [target, source] of [
      [this.recipe, recipe],
      [this.parameters, effective],
    ]) {
      for (const key of Object.keys(target)) if (!(key in source)) delete target[key]
      Object.assign(target, source)
    }
    this.name = recipe.species
    for (const { material } of this.children) {
      if (material.toneMapped !== !recipe.shader?.output?.unlit) {
        material.toneMapped = !recipe.shader?.output?.unlit
        material.needsUpdate = true
      }
    }
    if (recipe.asset !== 'rock') setLeafOpacity(this.children[1].material, effective.leafOpacity)
  }
  dispose() {
    for (const level of this.reductions ?? []) level.dispose()
    for (const mesh of this.children) {
      mesh.geometry.dispose()
      mesh.material.dispose()
      mesh.customDepthMaterial?.dispose()
      mesh.customDistanceMaterial?.dispose()
    }
    for (const maps of Object.values(this.maps)) for (const map of Object.values(maps)) map.dispose()
  }
}
export function createTree(input) {
  return new ThreeJSTreeGen(input)
}

export function createTreeByTag(query, options = {}) {
  const next = createSpeciesPicker(query, options.seed ?? 0)
  const { species, habit, variant } = next()
  return createTree({ habit, variant, ...options, species })
}

export function createRock(input = {}) {
  const recipe = { species: 'Granite Boulder', ...input }
  if (!isRock(recipe.species)) throw new RangeError('Unknown rock preset')
  return new ThreeJSTreeGen(recipe)
}
