// A hundred hand-specimen minerals. Each row follows the usual habit, colour
// and lustre of the species. Heights are in metres, counts and sizes are
// relative to a host stone one unit wide.
import { sizes } from './sizes.js'

export const mineralTypes = Object.freeze(['Quartz', 'Geode', 'Crystal', 'Ore', 'Native metal'])
// Host stones: colour, speckle colour, speckle amount and grain scale.
const hosts = {
  grey: ['#8d877d', '#c9c3b6', 0.5, 1],
  dolostone: ['#8b8274', '#b9ae9a', 0.4, 1.5],
  basalt: ['#4a4a48', '#74736b', 0.35, 1.2],
  limonite: ['#7d5432', '#b98544', 0.7, 0.9],
  iron: ['#4b2f22', '#8a4f2c', 0.7, 0.9],
  marble: ['#d9d5cc', '#bdb8ae', 0.5, 0.8],
  quartz: ['#c4bfb4', '#e4e0d6', 0.6, 0.6],
  schist: ['#8d8a84', '#d3d0c8', 0.8, 1.7],
  pegmatite: ['#d8cdbd', '#7e766c', 0.6, 0.8],
  feldspar: ['#d3bfa8', '#ece2d2', 0.6, 0.6],
  sulphide: ['#5e5b55', '#a89a6c', 0.5, 1],
  clay: ['#b9a88c', '#8b7657', 0.5, 0.8],
  black: ['#2f2c2a', '#5b554d', 0.4, 1],
  kimberlite: ['#4c5352', '#8d9384', 0.8, 1.2],
}
// name, formula, habitats, height, layout, habit, mineral, accent, host, settings
//   n crystals, l length range, s half-width range, clarity, metal, rough,
//   zone where the accent sits, stria along (+) or across (-), veil of cloud
// prettier-ignore
const rows = {
  Quartz: [
    ['Clear Quartz Cluster','SiO₂','mountain cave alpine',.14,'cluster','quartz','#dbe3e8','#f3f3ef','quartz',{n:64,l:[2.6,6],s:[.05,.2],clarity:.9,zone:'base',stria:-.5,veil:.3}],
    ['Amethyst Cluster','SiO₂ + Fe','volcanic cave mountain',.12,'druse','quartz','#6b35ac','#cfc0de','basalt',{n:190,l:[1.5,2.2],s:[.09,.19],clarity:.75,zone:'base',veil:.2}],
    ['Citrine Cluster','SiO₂ + Fe','volcanic cave dry',.13,'cluster','quartz','#dd8a1e','#f1e6cd','quartz',{n:70,l:[1.8,3.6],s:[.08,.22],clarity:.8,zone:'base',veil:.2}],
    ['Smoky Quartz','SiO₂','alpine mountain cave',.19,'perch','quartz','#4a392d','#b3a392','quartz',{n:34,l:[4.2,5.4],s:[.05,.34],main:1,clarity:.8,zone:'base',stria:-.3,veil:.12}],
    ['Rose Quartz','SiO₂ + dumortierite','mountain desert dry',.09,'solid','cloud','#d88d9f','#f3cdd4','quartz',{clarity:.55,rough:.3,veil:.6}],
    ['Milky Quartz','SiO₂ + fluid','mountain stream alpine',.13,'cluster','quartz','#e9e5dc','#f7f5f0','iron',{n:46,l:[2.2,4.2],s:[.1,.27],clarity:.28,zone:'base',stria:-.4,veil:.8}],
    ['Rutilated Quartz','SiO₂ + TiO₂','mountain alpine',.1,'solo','quartz','#ddd8cc','#b9721f','quartz',{n:3,l:[4.6,6.2],s:[.17,.32],clarity:.85,zone:'none',needles:1,veil:.1}],
    ['Herkimer Quartz','SiO₂','limestone cave',.075,'perch','herkimer','#e3e9ec','#fbfbf8','dolostone',{n:9,l:[1.35,1.6],s:[.08,.31],main:2,clarity:.95,sunk:.3,veil:.08,flat:1}],
    ['Scepter Amethyst','SiO₂ + Fe','alpine mountain',.12,'scepter','quartz','#7a48b4','#dcd8e2','quartz',{n:14,l:[3,4.6],s:[.07,.2],clarity:.8,zone:'base',veil:.2}],
    ['Green Aventurine','SiO₂ + fuchsite','mountain dry',.08,'solid','sparkle','#5b9a7c','#b4d6bc','quartz',{clarity:.2,rough:.42}],
    ['Tiger’s Eye','SiO₂ + goethite','desert dry',.07,'solid','chatoyant','#5f3110','#e2a233','iron',{clarity:.15,rough:.16}],
    ['Blue Chalcedony','SiO₂','volcanic desert dry',.075,'botryoid','satin','#9fb6d3','#e3e9f0','clay',{n:70,s:[.2,.42],clarity:.6,rough:.48}],
    ['Carnelian','SiO₂ + Fe₂O₃','desert beach dry',.045,'solid','glow','#a5300f','#e58a45','iron',{clarity:.65,rough:.22,round:.93}],
    ['Brecciated Jasper','SiO₂ + Fe₂O₃','desert canyon dry',.09,'solid','breccia','#95321d','#e6cda3','iron',{rough:.3}],
    ['Chrysoprase','SiO₂ + Ni','dry scrub mountain',.075,'solid','rind','#4fbd86','#cdeed3','clay',{clarity:.45,rough:.34}],
    ['Boulder Opal','SiO₂·nH₂O','desert outback dry',.08,'solid','opal','#2f63b5','#48c79a','iron',{clarity:.4,rough:.18}],
  ],
  Geode: [
    ['Amethyst Geode','SiO₂ + Fe','volcanic cave desert',.2,'geode','quartz','#6530a6','#d3c9dd','basalt',{n:330,l:[1.5,2.1],s:[.05,.105],clarity:.75,zone:'base',rim:['#8fa09a','#e8e6e6']}],
    ['Amethyst Cathedral','SiO₂ + Fe','volcanic cave desert',1.1,'geode','quartz','#5b2b9c','#cbbfd8','basalt',{n:560,l:[1.4,2],s:[.036,.075],clarity:.75,zone:'base',rim:['#7e918a','#e3e0e2'],tall:1.75}],
    ['Quartz Geode','SiO₂','desert limestone stream',.11,'geode','quartz','#dfe3e4','#f7f6f2','clay',{n:420,l:[1.3,1.9],s:[.045,.1],clarity:.85,zone:'base',rim:['#c9c2b2','#f3f1ea']}],
    ['Citrine Geode','SiO₂ + Fe','volcanic cave dry',.17,'geode','quartz','#c9670f','#f0e2c4','basalt',{n:320,l:[1.5,2.1],s:[.05,.105],clarity:.7,zone:'base',rim:['#a29c8c','#f1ead9']}],
    ['Celestine Geode','SrSO₄','desert limestone dry',.24,'geode','celestine','#9dbdd3','#e2ebef','clay',{n:230,l:[1.2,1.9],s:[.06,.14],clarity:.8,zone:'base',rim:['#c9bfa8','#e9e8e0']}],
    ['Calcite Geode','CaCO₃','limestone stream desert',.16,'geode','scalenohedron','#d59a45','#f4e3bd','clay',{n:210,l:[1.7,2.6],s:[.05,.1],clarity:.6,rim:['#b7a788','#efe6cf']}],
    ['Smoky Quartz Geode','SiO₂','desert volcanic dry',.13,'geode','quartz','#54443a','#d8d0c6','clay',{n:290,l:[1.4,2],s:[.05,.1],clarity:.75,zone:'base',rim:['#9c948a','#eae6de']}],
    ['Agate Geode','SiO₂','volcanic desert dry',.12,'geode','quartz','#dfe5ea','#f6f6f4','iron',{n:230,l:[1.2,1.8],s:[.045,.08],clarity:.8,thick:.5,rim:['#3d6d9a','#dbe7ef','#a9562d'],bands:9}],
    ['Fortification Agate','SiO₂','volcanic beach dry',.1,'nodule','agate','#b8421f','#e9e3dc','iron',{rough:.14,clarity:.3,bandColours:['#5c6f8c','#dfe3e8','#8ea3bd','#f2eee9','#b8421f','#e08a4a']}],
    ['Thunderegg','SiO₂ + rhyolite','volcanic desert dry',.095,'nodule','thunderegg','#a7b9d8','#f0eee9','iron',{rough:.2,clarity:.25,bandColours:['#8a4a3b','#b0705a','#d9c36a','#8fa5cb','#dfe6f0']}],
    ['Septarian Nodule','CaCO₃ + clay','coastal cliffs dry',.13,'nodule','septarian','#d59a2e','#f4e7c0','clay',{rough:.3,bandColours:['#8d8371','#5a3a22','#d59a2e','#f6eccb']}],
    ['Okenite Geode','CaSi₂O₅·2H₂O','volcanic dry',.12,'geode','puff','#f1efe6','#fdfcf8','basalt',{n:34,s:[.12,.25],clarity:.1,rough:.92,rim:['#d8d6cb','#f4f2ea']}],
  ],
  Crystal: [
    ['Purple Fluorite','CaF₂','mountain cave limestone',.09,'mass','cube','#6c469f','#a994cf','dolostone',{n:58,s:[.13,.34],clarity:.75,zone:'bands',align:.8}],
    ['Green Fluorite','CaF₂','mountain alpine cave',.085,'perch','octahedron','#2f9a72','#9adabd','quartz',{n:12,s:[.1,.42],main:2,clarity:.8,sunk:.35,zone:'patch'}],
    ['Halite','NaCl','desert dry coastal',.09,'mass','cube','#ece6e0','#e9b9a8','clay',{n:62,s:[.13,.34],clarity:.6,align:.7,veil:.6,steps:1}],
    ['Dogtooth Calcite','CaCO₃','limestone cave',.12,'cluster','scalenohedron','#ddb673','#f6ead0','dolostone',{n:46,l:[2,3.1],s:[.1,.22],clarity:.65,veil:.35,sunk:.8}],
    ['Iceland Spar','CaCO₃','volcanic cave',.055,'solo','rhomb','#d5dedf','#fbfbf7','marble',{n:3,s:[.3,.7],clarity:.95,veil:.15,cleave:1}],
    ['Pink Dolomite','CaMg(CO₃)₂','limestone cave mountain',.08,'mass','rhomb','#e8c8bb','#f7e9e1','dolostone',{n:120,s:[.09,.2],clarity:.35,rough:.38,veil:.5}],
    ['Aragonite Star','CaCO₃','desert cave dry',.055,'ball','beryl','#a65b3c','#d9a88a','clay',{n:58,l:[3.6,5.6],s:[.1,.17],clarity:.35,rough:.4,stria:.5,zone:'tip'}],
    ['Golden Barite','BaSO₄','mountain cave dry',.1,'rosette','tabular','#d9b768','#f0e2b6','clay',{n:52,l:[.7,.95],s:[.2,.42],clarity:.6,zone:'bands'}],
    ['Selenite','CaSO₄·2H₂O','desert cave dry',.18,'parallel','gypsum','#e6e9e4','#f7f6ef','clay',{n:18,l:[6,9.5],s:[.12,.26],clarity:.85,stria:.7,veil:.35,lean:.3}],
    ['Desert Rose','CaSO₄·2H₂O','desert dunes dry',.08,'rosette','petal','#b98a60','#e0c19c','clay',{n:74,s:[.22,.5],clarity:0,rough:.88,sand:1}],
    ['Blue Apatite','Ca₅(PO₄)₃(F,Cl,OH)','mountain dry',.07,'perch','apatite','#1f7f9c','#7fd0d3','marble',{n:7,l:[2.6,3.4],s:[.08,.27],main:2,clarity:.65,stria:.4}],
    ['Aquamarine','Be₃Al₂Si₆O₁₈','mountain alpine',.11,'perch','beryl','#8cccd8','#d5eef0','pegmatite',{n:9,l:[3.4,5],s:[.08,.25],main:3,clarity:.85,stria:.35,mica:1}],
    ['Emerald','Be₃Al₂Si₆O₁₈ + Cr','mountain',.06,'perch','beryl','#0f9a5c','#6ed7a4','marble',{n:9,l:[2,2.9],s:[.08,.29],main:2,clarity:.7,stria:.2,veil:.25}],
    ['Watermelon Tourmaline','Na(Li,Al)₃Al₆(BO₃)₃Si₆O₁₈(OH)₄','mountain',.1,'parallel','tourmaline','#cf4778','#3f9b55','pegmatite',{n:15,l:[4.5,7],s:[.12,.24],clarity:.7,stria:.7,zone:'tip',lean:.35}],
    ['Black Tourmaline','NaFe₃Al₆(BO₃)₃Si₆O₁₈(OH)₄','mountain dry',.11,'parallel','tourmaline','#131418','#2b2c33','quartz',{n:20,l:[4,6.4],s:[.12,.27],clarity:0,rough:.24,stria:1.3,lean:.4}],
    ['Almandine Garnet','Fe₃Al₂(SiO₄)₃','mountain alpine',.09,'studs','dodecahedron','#6a1c28','#a13a40','schist',{n:22,s:[.1,.22],clarity:.35,rough:.24,sunk:.42}],
    ['Spessartine Garnet','Mn₃Al₂(SiO₄)₃','mountain dry',.06,'druse','trapezohedron','#d4550f','#f29a45','feldspar',{n:46,s:[.1,.26],clarity:.7,sunk:.3}],
    ['Imperial Topaz','Al₂SiO₄(F,OH)₂','mountain dry',.055,'perch','topaz','#d9822f','#f2c98d','quartz',{n:6,l:[2.8,3.6],s:[.09,.27],main:2,clarity:.85,stria:.4}],
    ['Ruby','Al₂O₃ + Cr','mountain',.05,'perch','ruby','#a80f33','#e2466a','marble',{n:7,l:[.55,.9],s:[.1,.4],main:2,clarity:.55,stria:-.3,sunk:.2}],
    ['Blue Sapphire','Al₂O₃ + Fe, Ti','riverbank mountain',.04,'solo','sapphire','#23428f','#7f9fd8','marble',{n:2,l:[2.4,2.9],s:[.3,.42],clarity:.7,stria:-1,zone:'bands'}],
    ['Red Spinel','MgAl₂O₄','mountain riverbank',.05,'perch','octahedron','#b3123c','#ee5b7d','marble',{n:8,s:[.1,.38],main:2,clarity:.65,sunk:.3}],
    ['Peridot','(Mg,Fe)₂SiO₄','volcanic',.045,'solo','peridot','#7fae2c','#c5dd74','basalt',{n:2,l:[1.4,1.8],s:[.4,.62],clarity:.85,stria:.5}],
    ['Blue Kyanite','Al₂SiO₅','mountain alpine',.09,'parallel','blade','#3f70b3','#cfdcea','quartz',{n:26,l:[4.5,8],s:[.12,.25],clarity:.45,stria:1,zone:'patch',lean:.7}],
    ['Staurolite Cross','Fe₂Al₉Si₄O₂₂(OH)₂','mountain alpine',.045,'twin','staurolite','#5a3a27','#8a6040','schist',{l:[2.6,2.6],s:[.27,.27],clarity:0,rough:.55}],
    ['Epidote','Ca₂(Al,Fe)₃(SiO₄)₃(OH)','alpine mountain',.09,'cluster','epidote','#4c5b14','#9aa83e','grey',{n:44,l:[5,8],s:[.05,.14],clarity:.45,stria:1,rough:.2}],
    ['Rhodonite','MnSiO₃','mountain dry',.08,'mass','feldspar','#c53a55','#f0929c','black',{n:66,l:[1.2,1.7],s:[.1,.25],clarity:.5}],
    ['Labradorite','(Ca,Na)(Al,Si)₄O₈','coastal tundra boreal',.1,'solid','labrador','#4d5558','#3f8fd0','grey',{rough:.2,clarity:.15}],
    ['Amazonite','KAlSi₃O₈ + Pb','mountain dry',.1,'mass','feldspar','#4db5a5','#d2ece2','quartz',{n:36,l:[1.4,2],s:[.17,.34],clarity:.15,rough:.38,zone:'perthite',align:.55}],
    ['Lapis Lazuli','(Na,Ca)₈(AlSiO₄)₆(S,SO₄,Cl)₂','mountain dry',.085,'solid','lapis','#1f35a0','#d8b04a','marble',{rough:.42}],
    ['Turquoise','CuAl₆(PO₄)₄(OH)₈·4H₂O','desert dry',.07,'botryoid','web','#3db8ad','#7fd3c6','limonite',{n:110,s:[.16,.34],rough:.6}],
    ['Nephrite Jade','Ca₂(Mg,Fe)₅Si₈O₂₂(OH)₂','riverbank mountain stream',.07,'solid','cloud','#5f8a5c','#b3cba0','clay',{clarity:.35,rough:.3,round:.8,veil:.4}],
    ['Muscovite Mica','KAl₂(AlSi₃O₁₀)(OH)₂','mountain alpine',.08,'rosette','hexplate','#c9c1a2','#efead8','feldspar',{n:34,l:[.03,.09],s:[.22,.5],clarity:.45,rough:.16,books:1,sheen:.5}],
    ['Lepidolite','K(Li,Al)₃(Si,Al)₄O₁₀(F,OH)₂','mountain dry',.075,'mass','hexplate','#b27cb3','#e6c4dc','quartz',{n:150,l:[.12,.3],s:[.1,.26],clarity:.3,rough:.24,sheen:.45}],
    ['Stilbite','NaCa₄(Si₂₇Al₉)O₇₂·28H₂O','volcanic cave',.09,'sheaves','blade','#eec39c','#fbeada','basalt',{n:7,l:[4,5],s:[.12,.2],clarity:.45,stria:.6,rough:.24}],
    ['Natrolite','Na₂Al₂Si₃O₁₀·2H₂O','volcanic coastal',.08,'ball','needle','#efefe9','#ffffff','basalt',{n:620,l:[22,40],s:[.012,.022],clarity:.5,half:1}],
    ['Green Apophyllite','KCa₄Si₈O₂₀(F,OH)·8H₂O','volcanic cave',.08,'cluster','apophyllite','#93d6b2','#e6f6ec','basalt',{n:34,l:[1.5,2.4],s:[.1,.25],clarity:.85,stria:.6}],
    ['Prehnite','Ca₂Al₂Si₃O₁₀(OH)₂','volcanic mountain',.08,'balls','satin','#9fc78f','#dcebc4','basalt',{n:36,s:[.16,.42],clarity:.6,rough:.34}],
    ['Dioptase','CuSiO₃·H₂O','desert dry',.06,'druse','dioptase','#04735c','#29b892','limonite',{n:170,l:[1.5,2.2],s:[.06,.15],clarity:.65}],
    ['Autunite','Ca(UO₂)₂(PO₄)₂·11H₂O','mountain dry',.055,'rosette','squareplate','#c3cf2b','#e9ee7c','clay',{n:90,l:[.03,.08],s:[.16,.36],clarity:.35,rough:.26,sheen:.3}],
    ['Torbernite','Cu(UO₂)₂(PO₄)₂·12H₂O','mountain cave',.05,'rosette','squareplate','#118a45','#69d08a','grey',{n:80,l:[.05,.13],s:[.14,.34],clarity:.5,rough:.2}],
    ['Crocoite','PbCrO₄','woodland mountain',.07,'jackstraw','needle4','#dd4312','#f99a4a','iron',{n:120,l:[8,16],s:[.025,.06],clarity:.55,stria:.6,rough:.16}],
    ['Charoite','K(Ca,Na)₂Si₄O₁₀(OH,F)·H₂O','boreal mountain',.08,'solid','swirl','#6d3fa0','#cdb0e0','black',{rough:.28,clarity:.2}],
    ['Native Sulfur','S','volcanic dry',.075,'mass','sulfur','#e4cb1c','#f7ee84','clay',{n:70,s:[.1,.3],clarity:.6,rough:.2}],
    ['Diamond in Kimberlite','C','volcanic dry',.05,'perch','octahedron','#dfe6e2','#fffdf2','kimberlite',{n:3,s:[.12,.34],main:1,clarity:.95,sunk:.42,stria:0}],
  ],
  Ore: [
    ['Pyrite Cubes','FeS₂','mountain desert dry',.075,'mass','cube','#dcc684','#8f7a3e','sulphide',{n:44,s:[.15,.42],metal:1,rough:.2,stria:.3,align:.75,zone:'none'}],
    ['Chalcopyrite','CuFeS₂','mountain cave',.08,'mass','tetrahedron','#d9ae48','#7c5b93','quartz',{n:90,s:[.12,.3],metal:1,rough:.26,tarnish:.35,zone:'patch'}],
    ['Bornite','Cu₅FeS₄','mountain cave dry',.08,'solid','tarnish','#8a4f3c','#4a55b0','sulphide',{metal:.95,rough:.32,tarnish:1}],
    ['Galena','PbS','mountain cave limestone',.075,'mass','cuboctahedron','#8b9099','#c3c8cf','dolostone',{n:56,s:[.13,.34],metal:1,rough:.24,align:.7,cleave:1}],
    ['Sphalerite','(Zn,Fe)S','limestone cave',.075,'mass','tetrahedron','#33211a','#8a4a1f','dolostone',{n:80,s:[.12,.3],metal:.25,rough:.17,clarity:.25,zone:'patch'}],
    ['Specular Hematite','Fe₂O₃','volcanic mountain',.07,'rosette','hexplate','#3b3f45','#70767e','iron',{n:72,l:[.05,.14],s:[.18,.42],metal:1,rough:.15,stria:0}],
    ['Kidney Hematite','Fe₂O₃','mountain desert',.085,'botryoid','kidney','#57322d','#8d5049','iron',{n:54,s:[.24,.5],metal:.6,rough:.3}],
    ['Magnetite','Fe₃O₄','mountain volcanic',.07,'druse','octahedron','#33343a','#5d6068','grey',{n:50,s:[.1,.3],metal:.9,rough:.28,sunk:.25}],
    ['Goethite','FeO(OH)','dry desert mountain',.08,'botryoid','kidney','#2c1f19','#7b4d24','limonite',{n:80,s:[.18,.36],metal:.35,rough:.34,tarnish:.2}],
    ['Banded Iron Ore','Fe₂O₃ + Fe₃O₄ + SiO₂','desert outback dry',.12,'solid','banded','#5b5f66','#96321f','iron',{metal:.7,rough:.36,round:.18}],
    ['Malachite','Cu₂CO₃(OH)₂','desert dry cave',.085,'botryoid','malachite','#0c6b45','#58bd8a','limonite',{n:64,s:[.22,.46],rough:.32}],
    ['Azurite','Cu₃(CO₃)₂(OH)₂','desert dry cave',.075,'mass','azurite','#15259a','#3f66d6','limonite',{n:210,l:[1.2,1.8],s:[.07,.17],clarity:.25,rough:.2}],
    ['Cinnabar','HgS','volcanic dry',.075,'solid','cinnabar','#a3131c','#d8d1c4','quartz',{metal:.12,rough:.42}],
    ['Stibnite','Sb₂S₃','mountain cave',.16,'cluster','stibnite','#6a7480','#a4b0bd','quartz',{n:62,l:[8,15],s:[.045,.115],metal:1,rough:.18,stria:1.2,tight:1}],
    ['Molybdenite','MoS₂','mountain alpine',.07,'perch','hexplate','#7d828c','#b7bcc6','quartz',{n:16,l:[.1,.22],s:[.09,.38],main:3,metal:1,rough:.24,flat:1,sunk:.1,books:1}],
    ['Cassiterite','SnO₂','mountain stream',.065,'mass','tetragonal','#1f1712','#5a3a20','quartz',{n:56,l:[1.1,1.7],s:[.12,.28],metal:.25,rough:.12,stria:.5}],
    ['Rutile','TiO₂','mountain alpine',.075,'jackstraw','tetragonal','#5a1a14','#a8412a','quartz',{n:54,l:[4,7],s:[.06,.14],metal:.6,rough:.15,stria:1.3}],
    ['Bauxite','Al(OH)₃ + AlO(OH)','savanna dry tropical',.1,'solid','pisolite','#a04f30','#d9a27c','iron',{rough:.9}],
    ['Rhodochrosite','MnCO₃','mountain cave',.065,'perch','rhomb','#d2324c','#f59a9c','quartz',{n:16,s:[.12,.46],main:3,clarity:.7,sunk:.3}],
    ['Vanadinite','Pb₅(VO₄)₃Cl','desert dry',.055,'druse','beryl','#b82410','#ef6a2a','limonite',{n:105,l:[.5,.85],s:[.07,.19],clarity:.35,rough:.2,sunk:.05,tumble:1}],
    ['Wulfenite','PbMoO₄','desert dry cave',.055,'rosette','squareplate','#e2720f','#f9b545','limonite',{n:34,l:[.05,.12],s:[.2,.46],clarity:.65,rough:.14,zone:'edge'}],
    ['Smithsonite','ZnCO₃','desert cave dry',.075,'balls','satin','#72bfc0','#cdeae4','limonite',{n:58,s:[.14,.34],clarity:.45,rough:.36}],
  ],
  'Native metal': [
    ['Gold Nugget','Au','stream riverbank dry',.032,'solid','nugget','#e8ab2e','#f7d673','quartz',{metal:1,rough:.3}],
    ['Gold in Quartz','Au + SiO₂','mountain dry stream',.08,'solid','goldvein','#e9e3d8','#e2a52c','quartz',{metal:1,rough:.36,clarity:.15}],
    ['Native Copper','Cu','volcanic mountain',.085,'dendrite','dodecahedron','#c4683d','#7a4a36','basalt',{n:100,s:[.07,.17],metal:1,rough:.34,zone:'patch'}],
    ['Native Silver','Ag','mountain cave',.075,'dendrite','cuboctahedron','#d6d5d1','#96928c','marble',{n:210,s:[.03,.07],metal:1,rough:.28,zone:'patch',fine:1}],
    ['Bismuth Crystal','Bi','mountain cave',.06,'hopper','cube','#c0a07c','#5f86c4','grey',{n:9,s:[.28,.6],metal:1,rough:.16,tarnish:1}],
    ['Platinum Nugget','Pt','stream riverbank',.024,'solid','nugget','#a5a49f','#d6d5cf','grey',{metal:1,rough:.4}],
  ],
}
export const mineralLimits = {
  crystalSize: [0.4, 2],
  crystalCount: [0.2, 2],
  clarity: [0, 1],
  metal: [0, 1],
}
const defaults = { n: 1, l: [1, 1], s: [0.2, 0.3], clarity: 0, metal: 0, rough: 0.14, zone: 'patch', stria: 0, veil: 0.2 }
export const mineralLooks = {}
const flat = Object.entries(rows).flatMap(([type, list]) => list.map((row) => [type, ...row]))
export const mineralPresets = Object.freeze(
  Object.fromEntries(
    flat.map(([, species, , , height, layout, form, mineral, accent, host, settings], i) => {
      const look = { ...defaults, ...settings }
      const [matrix, speckle, speckles, scale] = hosts[host]
      mineralLooks[species] = Object.freeze({ ...look, layout, form, host, speckle, speckles, scale })
      const [width, depth] = sizes[species] ?? [1.4, 1.2]
      return [
        species,
        Object.freeze({
          species,
          asset: 'rock',
          seed: 60217 + 733 * i,
          pattern: layout === 'solid' || layout === 'botryoid' ? form : layout,
          variant: 'natural',
          matrix,
          mineral,
          accent,
          height,
          width,
          depth,
          crystalSize: 1,
          crystalCount: 1,
          clarity: look.clarity,
          metal: look.metal,
          roundness: look.round ?? 0.3,
          fractures: 0.5,
          layers: host === 'schist' || form === 'banded' ? 0.7 : 0.2,
          pores: 0.1,
          roughness: look.rough,
          lichen: 0,
          grain: 1,
          relief: 1,
          detail: 'balanced',
          resolution: 1024,
        }),
      ]
    }),
  ),
)
export const isMineral = (name) => Object.hasOwn(mineralPresets, name)
export const mineralNames = Object.freeze(flat.map((row) => row[1]))

export function mineralRecords(start, modelDates, variants) {
  return flat.map(([type, name, formula, places, height, layout, form], i) => {
    const { clarity, metal } = mineralPresets[name]
    const habitats = Object.freeze(places.split(' '))
    const traits = Object.freeze([
      metal > 0.5 ? 'metallic' : clarity > 0.5 ? 'translucent' : 'opaque',
      ...(['solid', 'nodule', 'botryoid', 'balls'].includes(layout) ? ['massive'] : ['crystalline']),
    ])
    const family = type.toLowerCase().replaceAll(' ', '-')
    return Object.freeze({
      id: start + i,
      name,
      createdAt: modelDates[name]?.[0],
      updatedAt: modelDates[name]?.[1],
      kind: 'rock',
      isTree: false,
      type,
      group: 'Minerals',
      botanicalName: formula,
      family: type,
      regions: Object.freeze(['global']),
      habitats,
      traits,
      tags: Object.freeze([...new Set(['global', 'mineral', family, ...habitats, ...traits])]),
      height,
      variants,
      shape: layout === 'solid' ? form : layout,
      barkType: null,
    })
  })
}
