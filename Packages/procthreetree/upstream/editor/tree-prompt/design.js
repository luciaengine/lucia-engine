import { supportsSurfaceRoots } from '../../src/surface-roots.js'
import { assetCatalog } from '../../src/catalog.js'

const wood = new Set(['bark', 'ridges', 'weathering'])
const foliage = new Set(['leaf', 'tips', 'leafRoughness', 'transmission'])

// Some hosts grow specialised roots and ignore the exposed-root slider.
// For an unnamed host, rank eligible predictions by shared habitat first,
// then use the model's own score to break ties.
function rootCompatibleHost(base, { choices, scores }) {
  const habitat = new Set(assetCatalog.find((item) => item.name === base).habitats)
  let overlap = 0
  let best = -Infinity
  let result = base
  for (const item of assetCatalog) {
    const i = choices.indexOf(item.name)
    if (i < 0 || !supportsSurfaceRoots(item.name, 'natural')) continue
    const count = item.habitats.filter((h) => habitat.has(h)).length
    if (count > overlap || (count && count === overlap && scores[i] > best)) {
      result = item.name
      overlap = count
      best = scores[i]
    }
  }
  return result
}

// A silhouette can be combined with an independently described surface.
// Weight each concept once, regardless of its number of word pieces.
export function designTree(tokens, named, inherited, roots) {
  const cues = new Map()
  for (const { tag, score, concept, unknown } of tokens) {
    if (unknown || !concept || score <= (cues.get(tag)?.score ?? 0)) continue
    const group = tag.split('/')[1]
    // Long part descriptions split probability between a finish and a
    // specific part. Require higher confidence for whole-tree changes.
    if (score < (group === 'leaf' || group === 'bark' ? 0.6 : 0.82)) continue
    cues.set(tag, { ...concept, group, score })
  }
  if (!cues.size) return {}
  const predictions = Array.from(cues.values()).sort((a, b) => b.score - a.score)
  function choose(...order) {
    for (const kind of order) {
      const matching = predictions.filter((p) => p.group === kind)
      if (matching.length) return matching
    }
    return []
  }

  // A part-specific cue should never replace unrelated parts. A request
  // for copper bark alone leaves the species and leaf profile unchanged.
  const groups = {
    base: choose('form', 'both', 'finish'),
    leaf: choose('leaf', 'finish', 'both', 'form'),
    bark: choose('bark', 'finish', 'both', 'form'),
  }
  const sources = {}
  for (const [role, predictions] of Object.entries(groups)) {
    if (predictions.length) sources[role] = predictions[0].sources[role]
  }
  if (roots && !named.base && sources.base && !supportsSurfaceRoots(sources.base, 'natural'))
    sources.base = rootCompatibleHost(sources.base, groups.base[0].baseScores)
  const patch = {}
  for (const key of Object.keys(predictions[0].controls)) {
    if (Object.hasOwn(inherited, key)) continue
    const role = wood.has(key) ? 'bark' : foliage.has(key) ? 'leaf' : 'base'
    const chosen = groups[role]
    if (!chosen.length || (role !== 'base' && named[role])) continue
    if (key === 'surfaceRoots' && !supportsSurfaceRoots(named.base ?? sources.base, 'natural')) continue
    if (role === 'base' && named.base && chosen[0].group === 'finish') continue
    const values = chosen.map((p) => p.controls[key])
    const mean = (f) => values.reduce((n, v) => n + f(v), 0) / values.length
    if (Array.isArray(values[0])) {
      patch[key] =
        '#' +
        [0, 1, 2]
          .map((i) =>
            Math.round(255 * mean((v) => v[i]))
              .toString(16)
              .padStart(2, '0'),
          )
          .join('')
    } else {
      const scale = key === 'branches' ? 1 : key === 'height' ? 10 : 100
      const value = Math.round(mean((v) => v) * scale) / scale
      if ((key === 'lean' && Math.abs(value) < 0.03) || (key === 'surfaceRoots' && value < 0.05))
        continue
      patch[key] = value
    }
  }
  return { sources, patch }
}
