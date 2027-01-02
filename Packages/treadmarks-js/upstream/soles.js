// Independent of the renderer. The caller supplies simulation time in seconds,
// liquid depth in metres and the local state of the receiving surface.
function clean() {
  return { water: 0, mud: 0, snow: 0, leaves: 0, time: 0 };
}
function empty(boot) {
  boot.water = boot.mud = boot.snow = boot.leaves = boot.time = 0;
}
const sat = x => Math.max(0, Math.min(1, x));
// A residue below two levels of the RGBA8 film cannot leave another print.
const finiteLoad = x => x < .008 ? 0 : Math.min(x,1);

// Work in fractions of a full contact patch. First rub the incoming
// coating off against the receiver. Only then charge the grooves again.
// Water already on the road does not print on itself.
export function transferCoating(hit,water,dirt,frost,litter,rolling) {
  const {material,hard}=hit;
  const green=material==='grass'||material==='leaves',powder=material==='snow';
  const wet=sat(hit.wet??0),bath=hit.submerged?1:powder?0:sat((hit.depth??0)/(rolling?.006:.005));
  const press=rolling?1:.74+.26*sat(hit.impact??.5);
  const hold=(1-bath)*(green?.14:powder?.44:hard?1:.38)*press;
  const liquid=Math.max(bath,wet*(rolling?(hard?.1:green?.38:.23):(hard?.19:green?.47:.29)));
  const clay=material==='mud'?(.35+.65*wet)*(1-(rolling?.73:.57)*bath)
    :material==='wetSand'?.26*wet:material==='earth'?.23*wet:0;
  const leaf=material==='leaves'?sat((wet-.17)*1.48)*(1-bath):0;
  const wash=green?.92:hard?(rolling?.67:.88):.78;
  const rub=green?.81:hard?.55:.72;
  const shed=green?.89:.72;
  hit.transferWater=finiteLoad((water-liquid)*hold*wash*(1-.65*wet)*(powder?.25:1));
  hit.transferMud=finiteLoad((dirt-clay)*hold*rub);
  hit.transferSnow=powder?0:finiteLoad(frost*hold*.69*(1-.82*wet));
  hit.transferLeaves=finiteLoad((litter-leaf)*hold*shed);
  hit.water=finiteLoad(Math.max(liquid,water*(1-wash)));
  hit.mud=hit.submerged?0:finiteLoad(Math.max(clay,dirt*(1-rub)*(1-bath)));
  hit.snow=hit.submerged?0:powder?sat((hit.cover??0)*1.6):finiteLoad(frost*.31*(1-bath));
  hit.leaves=hit.submerged?0:finiteLoad(Math.max(leaf,litter*(1-shed)*(1-bath)));
  return press;
}

export function createSoles() {
  const left = clean(), right = clean();

  function touch(hit) {
    const boot = hit.side < 0 ? left : right;
    if(hit.time<boot.time)empty(boot);
    const dt = Math.max(0, hit.time - boot.time);
    boot.time = hit.time;
    // Meltwater joins the film in the grooves. Clay dries far more slowly.
    const frost = boot.snow * Math.exp(-dt / (hit.cover > .1 ? 46 : 8));
    const film = sat((boot.water + .56 * (boot.snow - frost)) * Math.exp(-dt / 17));
    const dirt = boot.mud * Math.exp(-dt / 63);
    const press=transferCoating(hit,film,dirt,frost,boot.leaves*Math.exp(-dt/11),false);
    boot.water=hit.water;boot.mud=hit.mud;boot.snow=hit.snow;boot.leaves=hit.leaves;

    // Firm surfaces receive a film, never a trench. Thin snow in a joint
    // can still compress, even when both sides of the joint are clear.
    hit.pressure = hit.submerged ? 0 : hit.material==='snow' ? .74 + .26 * press :
      hit.hard ? .41 * (hit.cover??0) :
      hit.material === 'mud' ? (1-.6*sat((hit.depth??0)/.005))*press :
      hit.material === 'sand' || hit.material === 'wetSand' ? press :
      hit.material === 'earth' ? .73 * press :
      hit.material === 'leaves' ? .36 * press : 0;
  }
  return { touch, reset() { empty(left); empty(right); } };
}
