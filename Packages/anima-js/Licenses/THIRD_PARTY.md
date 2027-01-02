# Credits and redistribution

The [MIT license](LICENSE) covers animaJS code, documentation and original geometry. The 266 original models consist of 12 butterflies, nine lowland insects and 245 animals in the [wildlife packs](assets/animals.json). Each original GLB contains the full license in `asset.extras.license`. All gallery images and animations are renders of the models in this repository.

## Optional sculpted animals

The twelve alternatives in [extras/sculpts](https://github.com/maxliebscher/animaJS/tree/main/extras/sculpts) start with AI-generated meshes and colour textures from [Tripo Studio](https://www.tripo3d.ai/). The animaJS versions include reduced and reposed surfaces, new skinning weights, fitted joint locations, transferred colour and an independent low-resolution mesh. They use the same motion code as the corresponding base animals. The project applies the MIT license to these files to the extent of the rights held by the authors. See [Tripo Terms of Service, section 5.2](https://www.tripo3d.ai/terms) for the origin of the generated material. The original Studio exports are excluded.

## Insect World

63 models adapt geometry by [xr843](https://github.com/xr843/insect-world/tree/f140a541239c16ac70fe774d077d4d1d8083a9dd), © 2026 xr843, under the [MIT license](assets/credits/InsectWorld.txt). The revision is `f140a541239c16ac70fe774d077d4d1d8083a9dd`. Keep the complete notice with copies or derivatives, including GLBs distributed separately. It is embedded in the near and far GLBs and included in both lab builds.

The [core manifest](assets/insects.json) records eight adaptations with their source and output checksums. The [extended manifest](assets/extended.json) covers the other 55 adaptations in `meadow`, `grass`, `pond`, `woodland`, `floor`, `garden`, `tropics` and `shelter`. The [builder list](tools/builders.json) pins the geometry source hashes. The catalogue uses no field-guide photographs, web interface or guide text.

## Three.js

[Three.js](https://github.com/mrdoob/three.js) is a peer dependency. The Pages and offline builds bundle Three.js and its GLTF loader. Both include the [complete Three.js notice](assets/credits/Three.txt).

## Motion references

[How the animals move](docs/MOTION.md) lists the data, authors, licenses and transformations behind the fitted gaits and [behaviour studies](docs/MOTION.md#following-a-gesture), with separate notes on [hunting and herding](docs/MOTION.md#hunting-grooming-and-working-dogs) and [insect motion on foot](docs/MOTION.md#insects-on-foot) and [in the air](docs/MOTION.md#insect-flight). The video references remain with their creators. The runtime samples compact anatomical guides, joint constraints and contact times. Credit the cited datasets when redistributing these derived curves.

The [pasture walks](docs/MOTION.md#pasture-walks), [running and jumping](docs/MOTION.md#running-and-jumping-on-pasture), [predator behaviour](docs/MOTION.md#hunting-grooming-and-working-dogs), [wing studies](docs/MOTION.md#wings-take-off-and-capture) and [small mammal studies](docs/MOTION.md#small-mammals-and-reptiles) include additional measurements. The flight fits use body-relative positions, joint angles and timing derived from [Lydia France’s pigeon data](https://github.com/LydiaFrance/morphing_birds), [Shang et al.](https://doi.org/10.1242/bio.062868) and the [perch-flight archive](https://doi.org/10.5281/zenodo.10556624). The original recordings and data files are excluded.

The [swimming notes](docs/MOTION.md#birds-on-land-and-water) credit [Csillag and Ribak](https://doi.org/10.1242/jeb.249274) for the video and 3D foot measurements. The short-wing fit uses [Srinivasan, Vo and Schiffner](https://doi.org/10.1371/journal.pone.0271618) and [Chin and Lentink](https://doi.org/10.6084/m9.figshare.19898223.v1). The runtime contains our compact fits and rig constraints.

[Bird displays](docs/MOTION.md#birds-on-land-and-water) use new measurements of the train, breast, wattle, comb and coverts from recordings by Vassia Atanassova, Nesnad and Marc Plomp / Stichting Natuurbeelden. Additional references include Rohit Sharma, Gonzalo Mucientes and [Dakin et al.](https://doi.org/10.1371/journal.pone.0152759) (CC BY). The films and joint observations are linked alongside the fitted movements.

[Bird flight and stepping](docs/MOTION.md#birds-on-land-and-water) credit the clips used to fit the ankle, pigeon eye and waterfowl wings. The catalogue’s approximate adult wingbeat rates also use a new regression on [Yonghong Guo’s morphological and wingbeat observations](https://doi.org/10.5281/zenodo.18198064), [CC BY 4.0](https://creativecommons.org/licenses/by/4.0/).

[Owl glides](docs/MOTION.md#wings-take-off-and-capture) use measurements from the [supplement by Cheney et al.](https://doi.org/10.6084/m9.figshare.14883041.v3) ([CC BY 4.0](https://creativecommons.org/licenses/by/4.0/)), fitted to the arm and hand of our own rigs. The same notes credit the owl and gull film references and the published martin, swift and swallow measurements.

[Bird head motion](docs/MOTION.md#birds-on-land-and-water) includes angular and timing fits to [Kano et al., 2022](https://doi.org/10.1038/s41598-022-21931-9) and the [pigeon Vicon example](https://osf.io/zuthk/). We computed body-relative excursions and fitted the curves to the available neck joints. The full motion-capture data, reference films and authors’ analysis software stay out of the library.

The [cattle posture study](docs/MOTION.md#cattle) compares our pasture measurements of [Wageningen Livestock Research’s footage](https://www.youtube.com/watch?v=77fltj9ZGEc) with the sequence in [Kroese et al., 2024, Fig. 3](https://doi.org/10.3168/jds.2023-24427), CC BY 4.0. Only our fitted movement guides ship. The footage, chart and local landmark estimates are excluded.

The [livestock trot](docs/MOTION.md#trotting-livestock) and [pasture studies](docs/MOTION.md#running-and-jumping-on-pasture) include Muybridge plates 672, 675, 678, 679, 691, 700 and 743, optical studies of footage by K, Mika Mark, Mehmet Altıntaş and Nicky Pe, and observations from Jozef Papp, Wondeerful Farm, G. Edward Johnson, Direct Action Everywhere, America’s Got Talent / NBC, Nat Geo Wild, Useless Farm / CBC, Frank Vincentz, Polygoon Hollands Nieuws, Smakrikt i Östra Vätterbranterna and Jim Stone. The camelid guides also use published measurements from Pfau et al. and Van der Sluijs et al. Each source and its terms are linked alongside the measurements. The original film and photographs are excluded.

The [small mammal studies](docs/MOTION.md#small-mammals-and-reptiles) include a cautious step from Tom Fisk’s rabbit and ten strides from NaIzletuSi’s brown hare. The movement fits use new measurements of the animals in those clips.

[Rodent movement](docs/MOTION.md#beyond-the-pasture) uses new phase fits and body-relative measurements from [Bonnan et al.](https://doi.org/10.1371/journal.pone.0149377), [Mendes et al.](https://doi.org/10.1186/s12915-015-0154-0), [Lemieux et al.](https://doi.org/10.3389/fnins.2016.00042) and [Riskin et al.](https://doi.org/10.7717/peerj.2131). Their open-access terms are linked with the motion notes.

[Swimming and foraging](docs/MOTION.md#beyond-the-pasture) credit Lubo Ondrasko, Vassia Atanassova (Spiritia), Piero d’Houin, Korkeasaari Zoo, the BBC, [Graf et al.](https://doi.org/10.1371/journal.pone.0136751), [McClune et al.](https://doi.org/10.1186/2050-3385-2-5) and Frank E. Fish’s [1982](https://doi.org/10.2307/1380263) and [1994](https://doi.org/10.2307/1382481) studies. We measured projected offsets and timing and fitted joint movements to our own skeletons.

The [brown bear](src/bear-strides.js) combines a walk measured in [Alexander Grebenkov’s Kaliningrad Zoo video](https://commons.wikimedia.org/wiki/File:Bear_walking_at_Kaliningrad_Zoo.webm) (CC BY 3.0) with fitted directions and timing from [Shine et al., 2015](https://doi.org/10.1242/jeb.121806) and [2017](https://doi.org/10.1242/jeb.140681). The original footage and figures are excluded.

The [fox dive](src/fox-pounce.js) uses projected landmark measurements from [Epic Nature / Judy Lehmberg](https://www.youtube.com/watch?v=TeK4tLxBB78), checked against [a clip uploaded by Mahmoud](https://www.youtube.com/watch?v=0yUwM5mHBD8). The latter’s original camera rate and authorship are uncertain. Both clips remain with the rights holders.

The [raccoon](src/raccoon-strides.js) uses measurements from [MoaMolly’s walking clip](https://www.youtube.com/watch?v=jSB69sAY1s0), [Usherwood and Self Davies, 2017, supplementary file 1](https://doi.org/10.7554/eLife.29495.008) (CC BY), [Oscar Furness’s running clip](https://www.youtube.com/watch?v=4fAOPAbsRO4) and [Eadweard Muybridge, Animal Locomotion, plate 744](https://www.nga.gov/artworks/167120-plate-number-744-raccoon-walking-changing-gallop). The guide contains no source imagery or audio.

[The dry-off guide](docs/MOTION.md#beyond-the-pasture) uses our fit to the high-speed measurements in [Dickerson, Mills and Hu (2012)](https://doi.org/10.1098/rsif.2012.0429).

[The wader guide](docs/MOTION.md#beyond-the-pasture) credits Lucastphotography for the [great blue heron recording](https://commons.wikimedia.org/wiki/File:Great_Blue_Heron_Catching_Fish_at_Colonel_Samuel_Smith_Park.webm), [CC BY 4.0](https://creativecommons.org/licenses/by/4.0/). The fitted and retimed neck and bill curves use our own measurements.

The [equine guides](docs/MOTION.md#horses) use public-domain side sequences by Eadweard Muybridge, *Animal Locomotion* (1887), plates 598, 621, 626, 636 and 637, National Gallery of Art, Washington. Additional movement studies use [RDNE Stock project](https://www.pexels.com/video/a-horse-running-in-an-open-field-8624901/) and [bamit001's two filmed jumps](https://commons.wikimedia.org/wiki/File:4H_Florida_State_2014_SrEqOF.webm) ([CC BY 3.0](https://creativecommons.org/licenses/by/3.0/)). The guide combines aligned and smoothed body angles with separately fitted leg arcs.

The [dog stride guides](src/canine-strides.js) use [Catavitello, Ivanenko and Lacquaniti, 2015, S1 Dataset](https://doi.org/10.1371/journal.pone.0133936.s001), [CC BY 4.0](https://creativecommons.org/licenses/by/4.0/). We realigned, filtered, averaged and resampled the marker data and retargeted them to articulated legs. The [cat and dog notes](docs/MOTION.md#cats-and-dogs) also credit the filmed cat trot and the separate timing study.

The [dog hurdle](src/canine-strides.js) uses measurements from [DogJumpingData · Huang et al.](https://github.com/Senwei-Huang/DogJumpingData/tree/dd4d818293986f9e0379e22f25cd376c7fbb0a6a) ([Apache 2.0](https://github.com/Senwei-Huang/DogJumpingData/blob/dd4d818293986f9e0379e22f25cd376c7fbb0a6a/LICENSE)). We reoriented the second trial, fitted body-relative joint and paw curves and resampled them for the animaJS proportions. The [motion notes](docs/MOTION.md#cats-and-dogs) identify the measured and estimated events. The recordings, marker files and analysis software are excluded.

The [pasture rest guides](src/stock-repose.js) use observations of [Efrem Efre’s goat](https://www.pexels.com/video/playful-goat-grazing-in-autumn-meadow-31371100/) ([Pexels](https://www.pexels.com/license/)), [Klaus Wojtek’s alpaca](https://www.youtube.com/watch?v=g7FETm0u7LI), [Lieke Santman’s Roli](https://www.youtube.com/watch?v=VhygzGdh2W8) [Ira Lem’s llama](https://www.youtube.com/watch?v=ybaq_2BLCFM), [Preston Keres’ hogs, USDA](https://commons.wikimedia.org/wiki/File:Animals_(20211206-FPAC-PJK-V-008).webm) (public domain), [DouFarm’s pig](https://www.youtube.com/watch?v=hLttXeS7BbY), [Bui My’s red deer](https://www.youtube.com/watch?v=Ien1wGCAaOE) and [Bob, filmed by Hanging With Horses](https://www.youtube.com/watch?v=eOF6x3tL3lM). The [measurement notes](docs/MOTION.md#kneeling-on-pasture) distinguish direct observations from transfers. The videos and tracking work files are excluded.

The [resting poses](src/companion-rest.js) combine measurements from [Ellis, Rankin and Hutchinson’s greyhound trial](https://doi.org/10.6084/m9.figshare.7240547.v2) with separate feline video observations. The [paper](https://doi.org/10.3389/fbioe.2018.00162) is licensed under CC BY 4.0. We distribute our fitted timing and rig parameters only. Refer to the archive for the terms of the underlying motion records.

The [feline rest guide](src/feline-rest.js) uses measurements of [ZGN’s cat on a sofa](https://www.youtube.com/watch?v=PErrvYtVzbk) and [MrMiyabi777’s cat on the deck](https://www.youtube.com/watch?v=O3ARVK8raqk). The recordings, frames, pose estimates and depth maps are excluded. [Motion notes](docs/MOTION.md#cats-and-dogs) identify the observed and fitted phases.

[Canine transitions](docs/MOTION.md#cats-and-dogs) also use observations of [Excel, Golden Paws Dog Training](https://www.youtube.com/watch?v=4HfFZ0pOk7A) and a [West Delray Veterinary demonstration](https://www.youtube.com/watch?v=FBy2E1f10WM). Both are viewing references. Neither video nor any extracted images ship with animaJS.

The articulated cat and fox use original procedural poses, joint weights, inverse kinematics and contact curves. The following references helped tune anatomy, timing and footfall order.

- [Mesh2Motion](https://mesh2motion.org/) provides a [fox and cat rig](https://github.com/Mesh2Motion/mesh2motion-assets/blob/main/rig-variations/fox-cat.blend) and [fox animation clips](https://github.com/Mesh2Motion/mesh2motion-app/tree/342da14956893dab0d2a4687588c2ce09f423e01/static/assets/fox/animations). The models, rigs and animations have a [CC0 dedication](https://github.com/Mesh2Motion/mesh2motion-app/blob/main/LICENSE-CC0.MD). We sampled ten clips for comparison, including the walk, trot, sneak, run and jump.
- [Katzensprung in Zeitlupe](https://commons.wikimedia.org/wiki/File:Katzensprung_in_Zeitlupe.webm) by MixiMix22, 2012, [CC BY 2.0](https://creativecommons.org/licenses/by/2.0/). Hand-marked landmarks in 21 frames of the side view informed the initial timing of the push, reach, tail rotation and landing. The study is two-dimensional. This repository distributes neither footage nor tracking data.
- [Getting thru Life, Tiddy crossing a gap](https://www.youtube.com/watch?v=Ck8iY20GaTM) provided a second side view for the [current cat leap](docs/MOTION.md#cats-and-dogs). The module contains a short set of fitted joint parameters. Footage and pose estimates stay out of the distribution.
- Eadweard Muybridge, [Animal locomotion, plate 716](https://commons.wikimedia.org/wiki/File:Animal_locomotion._Plate_716_(Boston_Public_Library).jpg), Boston Public Library, public domain. The walk cycle also draws on measured [overground cat locomotion](https://pmc.ncbi.nlm.nih.gov/articles/PMC4137248/) and [crouched gait](https://pubmed.ncbi.nlm.nih.gov/8899606/).

No third-party rig, animation track, footage or photograph is embedded in the animal packs. The references above retain their own terms.

## Forest stream demo

[WeedsJS](https://github.com/maxliebscher/WeedsJS/tree/e77e1dfe76c0d726bd64e31d4befcfbeb12228b7) and [AllWeatherJS](https://github.com/maxliebscher/AllWeatherJS/tree/4cdd9a40fd5213f17d17a15e8ab302f883368a52) are MIT-licensed development dependencies pinned to the linked commits. The demo uses AllWeatherJS daylight and mist. `example/stag-beech.bin` and `example/stag-shoots.bin` derive from the WeedsJS beech stand in `lab/stands.js` and `lab/wood.bin`. The loader, opening materials and preparation tool adapt `lab/packed.js`, `lab/opening.js` and `scripts/bake-start.mjs`, respectively. See the [WeedsJS notice](https://github.com/maxliebscher/WeedsJS/blob/e77e1dfe76c0d726bd64e31d4befcfbeb12228b7/NOTICE) for the beech scaffold attribution and the [AllWeatherJS notice](https://github.com/maxliebscher/AllWeatherJS/blob/4cdd9a40fd5213f17d17a15e8ab302f883368a52/NOTICE) for method references.

```text
MIT License

Copyright (c) 2026 maxliebscher
Copyright (c) 2026 Max Liebscher and AllWeatherJS contributors
Copyright (c) 2026 SamG-Coder and contributors

Permission is hereby granted, free of charge, to any person obtaining a copy
of this software and associated documentation files (the "Software"), to deal
in the Software without restriction, including without limitation the rights
to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
copies of the Software, and to permit persons to whom the Software is
furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in
all copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN
THE SOFTWARE.
```
