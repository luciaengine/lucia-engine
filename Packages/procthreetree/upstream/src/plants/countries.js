import { ranges } from './country-ranges.js'

// Scene palette targets, not denominators for botanical completeness.
export const countryPlans = {
  usa: ['United States', 'north-america', 300],
  canada: ['Canada', 'north-america', 170],
  mexico: ['Mexico', 'north-america', 155],
  australia: ['Australia', 'oceania', 145],
  japan: ['Japan', 'asia', 125],
  china: ['China', 'asia', 190],
  colombia: ['Colombia', 'south-america', 60],
  india: ['India', 'asia', 90],
  'south-africa': ['South Africa', 'africa', 75],
  uk: ['United Kingdom', 'europe', 105],
  brazil: ['Brazil', 'south-america', 180],
  madagascar: ['Madagascar', 'africa', 130],
  ecuador: ['Ecuador', 'south-america', 190],
  chile: ['Chile', 'south-america', 50],
  czechia: ['Czechia', 'europe', 300],
  'new-zealand': ['New Zealand', 'oceania', 120],
}

const lookup = (name) => (Object.hasOwn(ranges, name) ? ranges[name] : undefined)

export function countryRegions(botanicalName, locations) {
  const record = lookup(botanicalName)
  if (!record) return locations
  const tags = new Set(locations.split(' '))
  for (const key of record[1].split(' ')) {
    tags.add(countryPlans[key][1])
    tags.add(key)
  }
  return [...tags].join(' ')
}

export function nativeCountries(botanicalName) {
  return lookup(botanicalName)?.[1].split(' ') ?? []
}

// Keep the requested names as recipe metadata, and allow searching by the
// accepted names used to verify the range records.
export const farmTaxa = {
  'Cynara scolymus': 'Cynara cardunculus subsp. cardunculus',
  'Gladiolus communis subsp. byzantinus': 'Gladiolus × byzantinus',
  '× Sorbopyrus auricularis': '× Pyraria irregularis',
  'Dactylorhiza praetermissa': 'Dactylorhiza majalis subsp. praetermissa',
  'Ficaria verna': 'Ranunculus ficaria',
  'Scorzonera hispanica': 'Pseudopodospermum hispanicum',
  'Bryonia dioica': 'Bryonia cretica subsp. dioica',
  'Stellaria holostea': 'Rabelera holostea',
  'Schedonorus pratensis': 'Lolium pratense',
  'Poterium sanguisorba': 'Sanguisorba minor',
  'Bromopsis erecta': 'Bromus erectus',
  'Nestegis cunninghamii': 'Notelaea cunninghamii',
  'Olearia paniculata': 'Shawia paniculata',
  'Olearia ilicifolia': 'Shawia ilicifolia',
  'Pellaea rotundifolia': 'Hemionitis rotundifolia',
  'Pachystegia insignis': 'Shawia insignis',
}

// References without a confirmed native area in the supported countries.
const sources = new Map([
  ['Crocus tommasinianus', '436740-1'],
  ['Symphytum × uplandicum', '120843-1'],
  ['Blitum bonus-henricus', '30117327-2'],
  ['Peltaria alliacea', '288039-1'],
  ['Cichorium intybus', '194533-1'],
  ['Foeniculum vulgare', '842680-1'],
  ['Fritillaria meleagris', '535213-1'],
  ['Myrrhis odorata', '845120-1'],
  ['Calendula officinalis', '187894-1'],
  ['Hesperis matronalis', '285087-1'],
  ['Leucojum aestivum', '65743-1'],
  ['Orlaya grandiflora', '845513-1'],
  ['Levisticum officinale', '844187-1'],
  ['Borago officinalis', '113618-1'],
  ['Leonurus cardiaca', '449168-1'],
  ['Reseda luteola', '715535-1'],
  ['Isatis tinctoria', '285873-1'],
  ['Armoracia rusticana', '278747-1'],
  ['Tragopogon pratensis', '256112-1'],
  ['Hablitzia tamnoides', '165637-1'],
  ['Ballota nigra', '444976-1'],
  ['Cerinthe major', '113825-1'],
  ['Melissa officinalis', '450084-1'],
  ['Matthiola longipetala', '147284-3'],
  ['Epimedium × perralchicum', '107300-1'],
  ['Cynara cardunculus', '200876-1'],
  ['Cynara scolymus', '77180272-1'],
  ['Brunnera macrophylla', '113714-1'],
  ['Linum usitatissimum', '544772-1'],
  ['Scorzonera hispanica', '77204090-1'],
  ['Astrantia major', '838340-1'],
  ['Cydonia oblonga', '724549-1'],
  ['Gladiolus communis subsp. byzantinus', '437331-1'],
  ['Lunaria annua', '286647-1'],
  ['Nigella damascena', '711645-1'],
  ['Silene coronaria', '60461121-2'],
  ['Scabiosa atropurpurea', '319717-1'],
  ['Hylotelephium × mottramianum', '77319386-1'],
  ['× Sorbopyrus auricularis', '77254028-1'],
  ['Antirrhinum majus', '799180-1'],
  ['Xerochrysum bracteatum', '962307-1'],
  ['Lathyrus odoratus', '501909-1'],
  ['Bupleurum rotundifolium', '38361-2'],
])

export function countrySource(botanicalName) {
  const id = lookup(botanicalName)?.[0] ?? sources.get(botanicalName)
  return id ? 'https://powo.science.kew.org/taxon/urn:lsid:ipni.org:names:' + id : undefined
}
