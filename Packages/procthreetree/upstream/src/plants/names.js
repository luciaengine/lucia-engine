// Local display names share the original recipe, seed and thumbnail. Only
// exact aliases resolve as recipe keys. Catalogue search also folds accents.
export const regionalNames = new Map([
  ['Ghaf Tree', { alias: 'Khejri', region: 'kutch' }],
  ['Patagonian Cypress', { alias: 'Alerce', region: 'chile' }],
  ['Winter’s Bark', { alias: 'Canelo', region: 'chile' }],
  ['Houhere', { alias: 'Lacebark', region: 'new-zealand' }],
  ['Chilean Hazelnut', { alias: 'Avellano chileno', region: 'chile' }],
])

const canonical = new Map([...regionalNames].map(([name, { alias }]) => [alias, name]))
canonical.set('Coigue', 'Coigüe')
// Draft Michigan projects used separate recipe keys for existing taxa.
for (const name of ['American Beech', 'Sassafras', 'New England Aster', 'Little Bluestem', 'Prairie Smoke'])
  canonical.set(`${name} (Michigan)`, name)
canonical.set('Ninebark', 'Common Ninebark')
canonical.set('Spicebush', 'Northern Spicebush')
canonical.set('Lance-leaved Coreopsis', 'Lanceleaf Coreopsis')
export const resolveSpecies = (name) => canonical.get(name) ?? name
