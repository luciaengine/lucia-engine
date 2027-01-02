// Single pieces of fruit and vegetables, IDs from 2237 on. The organ in each name keeps
// them apart from the plants and trees they grow on.
// name, botanical name, form, height as it rests in metres, skin, accent, roughness,
// regions of origin and early cultivation, traits
// prettier-ignore
const groups = {
  fruits: ['Fruit', [
    ['Apple Fruit','Malus domestica','apple',.075,'c8ab4c','98191d',.36,'asia central-asia kazakhstan europe','red glossy'],
    ['Pear Fruit','Pyrus communis','pear',.124,'b0aa48','a9643a',.47,'europe asia','green'],
    ['Peach Fruit','Prunus persica','peach',.063,'e3a055','a03034',.86,'asia china','red fuzzy'],
    ['Orange Fruit','Citrus × sinensis','orange',.073,'df7a14','75803a',.45,'asia china','orange citrus'],
    ['Lemon Fruit','Citrus × limon','lemon',.06,'e2bd34','8f9a3c',.42,'asia europe mediterranean','yellow citrus'],
    ['Lime Fruit','Citrus × aurantiifolia','lime',.048,'5a8330','b0ab48',.38,'asia','green citrus'],
    ['Banana Hand','Musa acuminata','banana',.066,'e0b536','55371d',.56,'asia oceania','yellow cluster'],
    ['Pineapple Fruit','Ananas comosus','pineapple',.32,'c08530','5a7a48',.58,'south-america brazil','golden spiny'],
    ['Mango Fruit','Mangifera indica','mango',.069,'d79a35','a93a2a',.4,'asia india','red glossy'],
    ['Avocado Fruit','Persea americana','avocado',.067,'33391f','5d4a2c',.55,'north-america mexico','dark'],
    ['Coconut Fruit','Cocos nucifera','coconut',.104,'6d4a2e','b08a5b',.93,'oceania asia pacific','brown fibre'],
    ['Pomegranate Fruit','Punica granatum','pomegranate',.1,'c9834a','97202c',.44,'asia iran','red'],
    ['Strawberry Fruit','Fragaria × ananassa','strawberry',.035,'b0161c','d6a850',.33,'europe','red glossy'],
    ['Watermelon Fruit','Citrullus lanatus','watermelon',.234,'86a05c','23421f',.42,'africa','green striped'],
  ]],
  vegetableFruits: ['Vegetable', [
    ['Pumpkin Fruit','Cucurbita maxima','pumpkin',.238,'d0701f','8a7a4c',.5,'south-america','orange ribbed'],
    ['Butternut Squash','Cucurbita moschata','butternut',.107,'cf9f68','86754a',.6,'north-america mexico south-america','pale'],
    ['Tomato Fruit','Solanum lycopersicum','tomato',.068,'b91f14','4d7a2b',.24,'south-america','red glossy'],
    ['Aubergine Fruit','Solanum melongena','aubergine',.083,'2a1230','5f7a3a',.24,'asia india','purple glossy'],
    ['Bell Pepper Fruit','Capsicum annuum','pepper',.118,'a91610','4f7f2c',.25,'north-america mexico','red glossy'],
    ['Cucumber Fruit','Cucumis sativus','cucumber',.044,'2f5a22','a9bd62',.44,'asia india','green'],
    ['Courgette Fruit','Cucurbita pepo','courgette',.043,'2c5120','9fb868',.42,'north-america mexico','green'],
    ['Maize Cob','Zea mays','maize',.07,'e3b22c','a9b86a',.36,'north-america mexico','yellow golden'],
  ]],
  rootsHeads: ['Vegetable', [
    ['Potato Tuber','Solanum tuberosum','potato',.067,'bf9860','7a5633',.8,'south-america peru bolivia','brown'],
    ['Carrot Root','Daucus carota','carrot',.039,'d0681f','6b8a3a',.6,'asia europe','orange'],
    ['Beetroot Root','Beta vulgaris','beetroot',.076,'5a1c2a','8f2145',.78,'europe','dark red'],
    ['Onion Bulb','Allium cepa','onion',.107,'ab6c33','74431d',.38,'asia','brown bulb'],
    ['Garlic Bulb','Allium sativum','garlic',.073,'e9e2d3','a486a0',.6,'asia','white bulb'],
    ['Cabbage Head','Brassica oleracea var. capitata','cabbage',.15,'a9c67d','5f8a4c',.55,'europe','green layered'],
    ['Broccoli Head','Brassica oleracea var. italica','broccoli',.169,'3f6a34','9db56c',.75,'europe italy','green cluster'],
  ]],
}
// Kinds added later keep the IDs above in place.
// prettier-ignore
const later = {
  fruits: ['Fruit', [
    ['Banana Finger','Musa acuminata','finger',.036,'e0b536','55371d',.56,'asia oceania','yellow'],
    ['Kiwi Fruit','Actinidia deliciosa','kiwi',.05,'7a5b35','b39a63',.92,'asia china','brown fuzzy'],
    ['Dragon Fruit','Selenicereus undatus','dragon',.088,'c81e5b','7fa83c',.5,'central-america mexico','pink'],
    ['Lychee Fruit','Litchi chinensis','lychee',.034,'b3303a','c98a5c',.6,'asia china','red'],
    ['Fig Fruit','Ficus carica','fig',.05,'3a2038','8d9a45',.62,'asia mediterranean','purple'],
    ['Green Grape Bunch','Vitis vinifera','grapes',.082,'a9b955','7a6a3a',.36,'asia europe mediterranean','green cluster'],
    ['Purple Grape Bunch','Vitis vinifera','grapes',.082,'3b1d3f','7a6a3a',.42,'asia europe mediterranean','purple cluster'],
  ]],
  vegetableFruits: ['Vegetable', [
    ['Chilli Fruit','Capsicum annuum','chilli',.018,'b8150f','4f7f2c',.22,'north-america mexico','red glossy'],
    ['Green Bean Pod','Phaseolus vulgaris','beanpod',.011,'55842f','a9b96a',.5,'north-america mexico south-america','green'],
  ]],
  rootsHeads: ['Vegetable', [
    ['Leek Stem','Allium ampeloprasum','leek',.05,'e6ead0','4f7a45',.5,'europe mediterranean','green white'],
    ['Champignon Mushroom','Agaricus bisporus','mushroom',.046,'e9e1d3','8a5f4c',.72,'europe','white'],
  ]],
}
const labels = {
  fruits: 'Fruit',
  vegetableFruits: 'Fruiting vegetables',
  rootsHeads: 'Roots, bulbs and heads',
}
export const firstProduceId = 2237
export const produceGroups = {}
export const produceRows = []
for (const [set, more] of [
  [groups, false],
  [later, true],
])
  for (const [key, [type, rows]] of Object.entries(set)) {
    const names = rows.map((r) => r[0])
    if (more) produceGroups[key].names.push(...names)
    else produceGroups[key] = { label: labels[key], names }
    for (const [name, latin, form, height, leaf, tips, roughness, region, traits] of rows)
      produceRows.push({
        id: firstProduceId + produceRows.length,
        seed: 41017 + produceRows.length * 1237,
        name,
        latin,
        kind: 'produce',
        type,
        form,
        height,
        leaf: '#' + leaf,
        tips: '#' + tips,
        roughness,
        count: 1,
        width: 1,
        region,
        habitat: 'garden farmland',
        traits: 'edible ' + traits,
      })
  }

// Settings that every piece has, with their limits. Defaults leave the piece as it grew.
export const produceLimits = {
  length: [0.5, 1.8],
  girth: [0.5, 1.7],
  taper: [-1, 1],
  shoulder: [-1, 1],
  bow: [-1, 1],
  bumps: [0, 3],
  stem: [0, 2.5],
  hairs: [0, 3],
  tail: [0, 2.5],
  ageing: [0, 1],
  dirt: [0, 1],
  cutAt: [0.2, 0.8],
  cutSize: [0.05, 0.5],
}
export const produceCuts = ['whole', 'half', 'across', 'wedge', 'slice']
const heaps = ['banana', 'broccoli', 'grapes']
const hairy = ['coconut', 'carrot', 'beetroot', 'onion', 'leek']
const tailed = ['carrot', 'beetroot']
const bare = ['potato', 'coconut', 'kiwi', 'garlic', 'cabbage', 'lychee', 'orange', 'lemon', 'lime', 'mushroom', 'leek', 'finger', 'broccoli', 'dragon', 'onion']
// The settings of one form, at their defaults. A heap of pieces has no single outline to change.
export function produceSettings(form) {
  const single = !heaps.includes(form)
  return {
    ...(form !== 'cabbage' && form !== 'broccoli' ? { length: 1, girth: 1 } : {}),
    ...(single && form !== 'cabbage' ? { taper: 0, shoulder: 0, bow: 0 } : {}),
    bumps: 1,
    ...(bare.includes(form) ? {} : { stem: 1 }),
    ...(hairy.includes(form) ? { hairs: 1 } : {}),
    ...(tailed.includes(form) ? { tail: 1 } : {}),
    ageing: 0,
    dirt: 0,
    ...(single ? { produceCut: 'whole', cutAt: 0.5, cutSize: 0.17 } : {}),
  }
}
