// What each finish is, where and when it belongs. `sure: false` marks finishes whose name or date the sources do not settle; docs/plaster.md says why.
const F = (german, group, tile, colour, span, peak, regions, uses, more) => ({ german, group, tile, colour, span, peak, regions, uses, sure: true, ...more })
const all = ['german-speaking'], town = ['town house', 'tenement', 'villa'], old = ['farmhouse', 'church', 'town house']

/** `span` and `peak` are years. `group` is smooth, thrown, worked, drawn or ashlar. `colour` is a usual sRGB tone. */
export const plasterFinishes = {
  smooth: F('Glattputz', 'smooth', 'smooth', 0xd5ccb9, [1100, 2100], [1650, 1880], all, [...town, 'palace', 'surrounds']),
  trowelSmoothed: F('Kellenglattstrich', 'smooth', 'trowelSmoothed', 0xd6d0c2, [1000, 1800], [1100, 1550], all, [...old, 'castle', 'town wall']),
  trowelDrawn: F('Altdeutscher Kellenzug', 'smooth', 'trowelDrawn', 0xc8bda6, [1200, 1700], [1200, 1400], all, [...old, 'castle', 'barn']),
  trowelThrown: F('Kellenwurfputz', 'smooth', 'trowelThrown', 0xc4b89f, [1700, 1970], [1895, 1940], all, ['villa', 'farmhouse', 'plinth', 'garden wall']),
  sprayed: F('Spritzputz', 'thrown', 'sprayed', 0xc1b397, [1860, 1975], [1900, 1960], all, [...town, 'housing estate']),
  crankSprayed: F('Leierspritzputz', 'thrown', 'crankSprayed', 0xbbac91, [1880, 1975], [1905, 1960], all, [...town, 'housing estate']),
  trickled: F('Rieselputz', 'thrown', 'trickled', 0xa39e93, [1600, 1935], [1680, 1780], ['Austria', 'Bavaria', 'Bohemia', 'Moravia'], ['palace', 'church', 'monastery', 'town house', 'villa']),
  nested: F('Nesterputz', 'thrown', 'nested', 0xcac0aa, [1905, 1960], [1920, 1940], all, ['villa', 'housing estate', 'school']),
  rodBeaten: F('Rutenschlägerputz', 'thrown', 'rodBeaten', 0xc8beab, [1700, 1940], [1890, 1935], ['Saxony', 'Thuringia'], ['farmhouse', 'church', 'villa', 'timber frame panels']),
  broomThrown: F('Besenwurf', 'thrown', 'broomThrown', 0xc5b89b, [1500, 1950], [1750, 1920], all, ['farmhouse', 'barn', 'church', 'villa', 'plinth', 'timber frame panels']),
  stippled: F('Stippputz', 'worked', 'stippled', 0xcec4af, [1450, 1930], [1890, 1920], ['Saxony', 'Thuringia', 'Hesse', 'Franconia'], [...old, 'villa', 'timber frame panels']),
  nailBoard: F('Nagelbrettputz', 'worked', 'nailBoard', 0xcbc1a9, [1850, 1930], [1880, 1915], all, ['villa', 'town house', 'timber frame panels', 'ashlar blocks']),
  scratched: F('Kratzputz', 'worked', 'scratched', 0xb9ad91, [1893, 2000], [1905, 1960], all, [...town, 'housing estate', 'school']),
  stoneFaced: F('Steinputz', 'worked', 'stoneFaced', 0xb1aa99, [1895, 1965], [1905, 1940], all, ['tenement', 'department store', 'school', 'surrounds', 'plinth'], { ashlar: { course: .42, length: 1.35, joint: .008, depth: .008, bevel: .002 } }),
  lambsTail: F('Lämmerschwanzputz', 'worked', 'lambsTail', 0xcbbfa5, [1885, 1940], [1895, 1920], all, ['tenement', 'villa', 'inn', 'panels']),
  erlwein: F('Erlweinputz', 'worked', 'erlwein', 0xbfb39a, [1904, 1945], [1905, 1939], ['Dresden', 'Saxony'], ['school', 'public building', 'tenement', 'warehouse', 'villa']),
  combed: F('Kammzugputz', 'drawn', 'combed', 0xc1b192, [1860, 1935], [1895, 1914], all, ['tenement', 'villa', 'panels', 'bands']),
  broomed: F('Besenstrich', 'drawn', 'broomed', 0xc3b89c, [1860, 1960], [1890, 1930], all, ['tenement', 'villa', 'panels', 'plinth']),
  scoredAshlar: F('Ritzfugenputz', 'ashlar', 'smooth', 0xd2c9b5, [1100, 1915], [1780, 1880], all, ['church', 'town house', 'palace', 'tenement'], { ashlar: { course: .36, length: .78, joint: .001, depth: .004, bevel: .0045 } }),
  ashlar: F('Quaderputz', 'ashlar', 'smooth', 0xcdc3ac, [1600, 1915], [1840, 1910], all, ['tenement', 'palace', 'public building', 'ground floor'], { ashlar: { course: .42, length: .92, joint: .014, depth: .018, bevel: .012 } }),
  diamondAshlar: F('Diamantquaderputz', 'ashlar', 'smooth', 0xc7bba0, [1540, 1910], [1560, 1630], all, ['palace', 'castle', 'portal', 'corner blocks', 'tenement'], { ashlar: { course: .4, length: .6, joint: .012, depth: .014, bevel: .008, rise: .065 } }),
  groovedRustication: F('Nutenrustika mit Stempelputz', 'ashlar', 'stamped', 0xb8ae97, [1550, 1915], [1860, 1910], all, ['tenement', 'public building', 'ground floor'], { ashlar: { course: .4, length: 1, joint: .022, depth: .035, bevel: .02, upright: false } })
}
export const plasterNames = Object.keys(plasterFinishes)

/** Finishes that fit a year, region and use, best first. A score of 1 means: at its peak, at home there and used for just that. */
export function pickPlasters({ year, region, use, sure = false } = {}) {
  if (year !== undefined && !Number.isFinite(year)) throw new TypeError('Expected a year.')
  return Object.entries(plasterFinishes).filter(([, f]) => (year === undefined || year >= f.span[0] && year <= f.span[1]) && (!sure || f.sure)).map(([name, f]) => {
    const local = !f.regions.includes('german-speaking'), age = year === undefined || year >= f.peak[0] && year <= f.peak[1] ? 1 : .4, place = region === undefined || f.regions.includes(region) ? 1 : local ? .25 : .9
    return { name, score: age * place * (use === undefined || f.uses.includes(use) ? 1 : .35) }
  }).sort((a, b) => b.score - a.score)
}
