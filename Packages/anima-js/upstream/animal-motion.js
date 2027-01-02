import { animalSpecies } from './animals.js'
import { makeFieldInsect } from './field.js'
import { makeBird } from './birds.js'
import { makeMammal } from './mammals.js'
import { makeCarnivore } from './carnivores.js'
import { makeTwilight } from './twilight.js'
import { makeFreshwater } from './freshwater.js'
import { makeSwimmer } from './swim.js'
import { makeCoast } from './coast.js'
import { makeGastropod } from './gastropods.js'
import { makeWoodland } from './woodland.js'
import { makeBankMammal } from './riverbank.js'
import { makeMustelid } from './mustelids.js'
import { makeUngulate } from './ungulates.js'
import { makeReptile } from './reptiles.js'
import { makeLitter } from './litter.js'
import { makeFrog } from './frogs.js'
import { makeSalamander } from './salamanders.js'
import { makeBumblebee, makeDragonfly, makeGroundBeetle } from './motion.js'
import { makeCaddisfly, makeDamselfly, makeHawkMoth, makeHoverfly, makeWhirligig } from './visitors.js'

const factories={dragonfly:makeDragonfly,bumblebee:makeBumblebee,'ground-beetle':makeGroundBeetle,
  damselfly:makeDamselfly,hoverfly:makeHoverfly,'hawk-moth':makeHawkMoth,'whirligig-beetle':makeWhirligig,
  caddisfly:makeCaddisfly}

export function makeAnimalMotion(options={}) {
  const {model,phase=0}=options, key=model?.key
  if(!model?.parts || !Object.hasOwn(animalSpecies,key) || !Number.isFinite(phase)) throw new TypeError('Expected an animal model and a finite phase')
  const {pack,kind,motion}=animalSpecies[key]
  if (pack==='riverbank'||pack==='farmSmall'||pack==='burrows'&&motion==='amble') return makeBankMammal(options)
  if (pack==='mustelids') return makeMustelid(options)
  if (motion==='hoof') return makeUngulate(options)
  if (kind==='bird') return makeBird(options)
  if (pack==='twilight') return makeTwilight(options)
  if (key==='roach'||key==='stickleback') return makeFreshwater(options)
  if (kind==='fish'||key==='harbour-seal') return makeSwimmer(options)
  if (pack==='coast') return makeCoast(options)
  if (pack==='gastropods') return makeGastropod(options)
  if (motion==='stride') return makeCarnivore(options)
  if (pack==='woodlandEdge'||motion==='bound') return makeWoodland(options)
  if (pack==='reptiles') return makeReptile(options)
  if (pack==='mammals') return makeMammal(options)
  if (pack==='litter') return makeLitter(options)
  if (animalSpecies[key].motion==='hop') return makeFrog(options)
  if (animalSpecies[key].motion==='crawl') return makeSalamander(options)
  if (pack==='core') return factories[key](options)
  return makeFieldInsect(options)
}
