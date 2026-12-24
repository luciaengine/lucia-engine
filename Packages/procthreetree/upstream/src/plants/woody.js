import { crown, tree } from './regions.js'
import { pinnate, shrub, simple } from './profiles.js'

// Open-grown specimens; see docs/library/michigan.md for habit and seasonal cues.
// prettier-ignore
export const woodyTrees = {
  'Northern White Cedar': tree(95001,[12,.19,.04,.155,.28,56,9,.095,.17,.055],['scale',.34,1.56,'#44703f','#93ab58'],['furrowed','#866252',1.65,.72,.08]),
  'Pagoda Dogwood': tree(95003,[5.5,0.12,0.19,0.56,.15,12,8,.16,.24,.1],['bloom',0.16,1.36,'#456a32','#fff8d5'],['furrowed','#766053',1.1,.9,.11]),
  Serviceberry: tree(93107,[6,.103,.11,.475,.86,6,10,.41,.58,.13],['bloom',.119,1.24,'#a58052','#fffdf2'],['fine','#595752',.78,.86,.18]),
  'Staghorn Sumac': tree(93113,[4.5,.149,.29,.48,.76,6,4,.59,.79,.12],['bloom',.4,.94,'#609439','#c71834'],['fine','#625749',.97,.74,.08]),
  'Black Cherry': tree(93131,[22,.49,.31,.38,.38,13,6,.19,.63,.16],['lance',.17,.81,'#386331','#78a149'],['plate','#403736',2,1.18,.12]),
}

// prettier-ignore
export const woodyCrowns = {
  'Northern White Cedar': crown(.98,[.93,1,.78,.49,.06],.13,.2,false,5),
  'Pagoda Dogwood': crown(.98,[.98,1,.86,.81,.52],-0.06,.32,false,5),
  Serviceberry: crown(.039,[.61,.83,1,.91,.51],.19,1.22),
  'Staghorn Sumac': crown(.036,[.95,1,.89,.74,.43],-.22,1.37),
  'Black Cherry': crown(.91,[.74,1,.96,.88,.48],.105,.85),
}

export const woodyLeaves = {
  Serviceberry: { ...simple(.32, 'obovate', 8, 21), bloom: .54 },
  'Common Ninebark': { width: .47, lobes: 3, depth: .52, tooth: .043 },
  'American Elderberry': { ...pinnate(.36, 3), compound: true, lengthScale: 1.56 },
  'Black Chokeberry': simple(.27, 'pointed', 7, 18),
  Winterberry: simple(.27, 'pointed', 9, 23),
  'Staghorn Sumac': { ...pinnate(.31, 7), compound: true },
  'Black Cherry': simple(.21, 'pointed', 12, 30, .035),
}

// prettier-ignore
export const woodyShrubs = {
  'American Witch-hazel': { ...shrub(4.2,0.5,10,0.25,'#d6a52c','#ffc928','bloom','globe',0.82), forks:6, start:.08, twist:.52, bark:'#6b5845' },
  'American Cranberrybush': { ...shrub(3.0,0.48,12,0.25,'#467e36','#fffff5','bloom','lacecap',0.55), forks:6, start:.08, twist:.52, bark:'#6b5845' },
  'Nannyberry': { ...shrub(4.5,0.37,13,0.25,'#345c2b','#27243b','bloom','berries',0.55), forks:6, start:.08, twist:.52, bark:'#6b5845', nodes:3, berries:4, fruitScale:1.1 },
  'American Hazelnut': { ...shrub(2.5,0.58,9,0.25,'#658539','#b59b49','bloom','berries',0.55), forks:6, start:.08, twist:.52, bark:'#6b5845', nodes:3, berries:4, fruitScale:1.1 },
  'Pussy Willow': { ...shrub(3.6,0.43,10,0.25,'#804936','#e1e0d8','bloom','catkin',0.82), forks:6, start:.08, twist:.52, bark:'#793e30' },
  'Chokecherry': { ...shrub(4.8,.42,6,.19,'#39673a','#651636','bloom','berries',.88), architecture:'vase', forks:5, start:.18, twist:.69, bark:'#6b5845', nodes:2, berries:13, fruitScale:.24 },
  'Gray Dogwood': { ...shrub(2.4,0.62,12,0.25,'#557735','#fffce4','bloom','berries',0.55), forks:6, start:.08, twist:.52, bark:'#88837d', nodes:3, berries:4, fruitScale:1.1 },
  'Northern Bush-honeysuckle': { ...shrub(0.8,0.72,13,0.16,'#587635','#ffd221','bloom','trumpets',0.55), forks:6, start:.08, twist:.52, bark:'#6b5845' },
  'Common Ninebark': { ...shrub(2,.43,13,.4,'#669149','#ffece4','bloom','globe',.44), forks:7, start:.1, twist:.58, bark:'#684637', barkType:'paper' },
  'American Elderberry': { ...shrub(2.6,.59,11,.4,'#659442','#fffce5','bloom','flat',.61), forks:5, start:.21, twist:.47, bark:'#887361' },
  'Black Chokeberry': { ...shrub(1.5,.39,13,.4,'#609246','#221d31','bloom','berries',.56), forks:5, start:.12, twist:.39, nodes:1, berries:8, fruitScale:1.48, bark:'#493d38' },
  Winterberry: { ...shrub(2.4,.61,15,.276,'#37552a','#d91621','bloom','berries',.81), forks:6, start:.08, twist:.34, nodes:4, berries:3, bark:'#61564a' },
}
