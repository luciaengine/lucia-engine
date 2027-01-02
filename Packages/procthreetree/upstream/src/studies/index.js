import { assetCatalog } from '../catalog.js'
import { resolveSpecies } from '../plants/names.js'
import { grow } from '../grow.js'
import { rules } from '../rules.js'
import { isPatchMesh } from '../plants/catalog.js'
import { observations } from './observations.js'
import { fieldHeights, gardenReference, context, sources } from './sources.js'
import { measureSpecimen } from './measure.js'

const assets = new Map(assetCatalog.map((a) => [a.name, a]))
const specialStem = ['multi-stem', 'buttressed', 'prop-roots', 'aerial-roots']
const natural = (p) =>
  !p.growth && (!p.habit || p.habit === 'natural') && (!p.variant || p.variant === 'natural')

function reference(asset) {
  const { name, botanicalName, kind, type, group } = asset
  // A single fruit shares its name with a whole plant whose measurements do not apply.
  const loose = kind === 'produce'
  const data = loose ? undefined : observations[botanicalName]
  const field = fieldHeights[name],
    garden = loose ? undefined : gardenReference(botanicalName)
  const note = context[name]
  const stone = kind === 'rock' && group !== 'Minerals' && type !== 'Formation'
  const match = data || garden ? 'taxon' : field ? 'managed' : stone ? 'size' : note ? 'context' : 'none'
  const refs = {}
  if (data?.tallo) refs.tallo = sources.tallo
  if (data?.aus) refs.aus = sources.aus
  if (data?.wood) refs.wood = sources.wood
  if (data?.habitat) refs.habitat = sources.habitat
  if (data?.grassMeanM) refs.grasses = sources.grasses
  if (field) refs.fao = sources.fao
  if (garden) refs.garden = garden.source
  if (note) refs[note[0]] = sources[note[0]]
  if (stone) refs.stone = sources.stone
  return {
    species: name,
    botanicalName,
    kind,
    match,
    ...data,
    ...(field && {
      field: { range: [field[0], field[1] ?? field[0]], label: field[2] ?? 'Managed crop' },
    }),
    ...(garden && { garden: garden.range }),
    ...(note && { note: note[1] }),
    ...(stone && { stone: type }),
    sources: refs,
  }
}

export function studyReference(species) {
  const asset = assets.get(resolveSpecies(species))
  if (!asset) throw new RangeError('Unknown study asset')
  return structuredClone(reference(asset))
}

// Use the final mesh dimensions rather than assuming the slider is a physical measurement.
function read(p, isTree) {
  const g = grow(p)
  try {
    return measureSpecimen(g, isTree)
  } finally {
    g.wood.dispose()
    g.foliage.dispose()
  }
}

function measurements(ref, p, m, preset) {
  const { tallo, aus, field, garden, stone } = ref
  const asset = assets.get(p.species)
  const rows = []
  const original = rules({ species: p.species })
  const intact = natural(p) && m.height > 0
  const cards = p.planes && !isPatchMesh(p)
  function add(metric, label, range, source, reason = '') {
    if (m[metric] == null) return
    if (!intact) reason = 'The selected growth form can differ from the reference population.'
    else if (cards) reason = 'The card envelope includes transparent space.'
    rows.push({ metric, label, range, source, reason, current: m[metric], preset: preset[metric] })
  }
  if (tallo) {
    const ratio = m.height / tallo.heightM
    for (const [metric, label] of [
      ['diameter', 'Trunk Ø at 1.3 m'],
      ['crown', 'Crown radius'],
    ]) {
      const stat = tallo[metric]
      if (!stat) continue
      const [q1, , q3] = stat.quartiles
      const cause =
        stat.n < 10 || stat.sites < 2
          ? 'Limited sample. Fewer than 10 measurements or fewer than two sites.'
          : ratio < 0.75 || ratio > 1.25
            ? 'Outside the sampled height band.'
            : specialStem.some((tag) => asset.tags.includes(tag))
              ? 'Complex trunk or root form.'
              : metric === 'diameter' && p.start * m.height <= 1.3
                ? 'Crown starts below breast height.'
                : ''
      add(metric, label, [q1 * m.height, q3 * m.height], 'tallo', cause)
    }
  }
  if (field) add('height', 'Canopy height', field.range, 'fao')
  else if (garden) add('height', 'Garden height', garden, 'garden')
  else if (ref.grassMeanM)
    add('height', 'Grass card height', [ref.grassMeanM, ref.grassMeanM], 'grasses')
  // A crown sprite can encode a whole shoot. Compare a single simple blade only.
  if (
    aus?.lengthMM &&
    aus.compoundness?.values.join() === 'simple' &&
    ['oval', 'lance', 'maple', 'oak'].includes(p.shape) &&
    p.shape === original.shape &&
    p.leafSource === 'native' &&
    p.organ === 'native' &&
    p.leafAge === 1
  ) {
    add(
      'blade',
      'Blade chord (proxy)',
      aus.lengthMM.range.map((n) => n / 1000),
      'aus',
      aus.lengthMM.refs.length < 2 ? 'Length range from one dataset.' : '',
    )
  }
  if (stone === 'Pebble' || stone === 'Boulder') {
    add('midAxis', 'Middle axis (proxy)', stone === 'Pebble' ? [0.004, 0.064] : [0.256, null], 'stone')
  }
  return rows
}

// The baseline is always the unedited catalogue recipe at the same seed and
// detail. Reference data is read-only and never becomes a model input.
export function compareStudy(input) {
  const reference = studyReference(input?.species)
  const recipe = rules(input)
  const { species, seed, detail, resolution } = recipe
  const preset = rules({ species, seed, detail, resolution })
  const tree = reference.kind === 'tree'
  const current = read(recipe, tree)
  const edited = Object.keys(recipe).some((k) => recipe[k] !== preset[k])
  const baseline = edited ? read(preset, tree) : { ...current }
  return {
    reference,
    recipe,
    preset,
    edited,
    current,
    baseline,
    metrics: measurements(reference, recipe, current, baseline),
  }
}
