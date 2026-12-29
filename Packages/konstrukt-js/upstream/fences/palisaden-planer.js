// Palisaden-Grammatik: eine Palisadenreihe ist eine dicht gepackte Reihe
// lotrecht gesetzter Hoelzer. Moderne Halbholz-Rollborder und historische
// Spaltholzreihen sind eigene Konstruktionsarten; Rueckriegel gehoeren nur zur
// Spaltholz-/Limesbauart und machen die uebrigen Reihen nicht zum Zaun.

export const PALISADEN_PLAN_VERSION = 2;

export const PALISADEN_BAUART_VORGABEN = Object.freeze({
  beeteinfassung: Object.freeze({
    // Dieselbe Vorgabe wie beim erstmaligen Aktivieren des App-Werkzeugs. Sonst
    // sprang ein Wechsel zurueck auf Beeteinfassung unerklaerlich auf die alten
    // Demo-Masse zurueck.
    bauart: 'beeteinfassung', sichtHoeheM: .80, durchmesserM: .12, querschnitt: 'rund',
    kopfProfil: 'landschaft', kopfForm: 'flach', rhythmus: 'welle', rhythmusM: .20,
    ueberdeckung: 0, bodenprofil: 'neutral', anschlussSeite: 'innen', profilSeite: 'innen', holzbild: 'kdi-hell', variationM: .021
  }),
  hangstuetze: Object.freeze({
    bauart: 'hangstuetze', sichtHoeheM: .70, durchmesserM: .14, querschnitt: 'rund',
    kopfProfil: 'landschaft', kopfForm: 'flach', rhythmus: 'welle', rhythmusM: .20,
    ueberdeckung: 0, bodenprofil: 'neutral', anschlussSeite: 'innen', profilSeite: 'innen', holzbild: 'natur', variationM: .008
  }),
  wehrpalisade: Object.freeze({
    bauart: 'wehrpalisade', sichtHoeheM: 1.10, durchmesserM: .16, querschnitt: 'rund',
    kopfProfil: 'getreppt', kopfForm: 'spitz', rhythmus: 'welle', rhythmusM: .20,
    ueberdeckung: 0, bodenprofil: 'neutral', anschlussSeite: 'innen', profilSeite: 'innen', holzbild: 'rustikal', variationM: .02
  }),
  rollborder: Object.freeze({
    bauart: 'rollborder', sichtHoeheM: .30, durchmesserM: .06, querschnitt: 'halb',
    kopfProfil: 'landschaft', kopfForm: 'flach', rhythmus: 'keiner', rhythmusM: 0,
    ueberdeckung: .16, bodenprofil: 'mulch', anschlussSeite: 'innen', profilSeite: 'innen', holzbild: 'kdi-hell', variationM: .004
  }),
  limes: Object.freeze({
    bauart: 'limes', sichtHoeheM: 2, durchmesserM: .24, querschnitt: 'gespalten',
    kopfProfil: 'landschaft', kopfForm: 'flach', rhythmus: 'welle', rhythmusM: .20,
    ueberdeckung: .04, bodenprofil: 'limes-wall', anschlussSeite: 'innen', profilSeite: 'innen', holzbild: 'natur', variationM: .02
  })
});

const EPSILON = 1e-7;
const clamp = (value, min, max) => Math.max(min, Math.min(max, value));
const finite = (value, fallback) => Number.isFinite(Number(value)) ? Number(value) : fallback;
const point = source => ({ x: finite(source?.x, 0), y: finite(source?.y, 0), z: finite(source?.z, 0) });
const distance = (a, b) => Math.hypot(b.x - a.x, b.y - a.y, b.z - a.z);
const lerpPoint = (a, b, t) => ({ x: a.x + (b.x - a.x) * t, y: a.y + (b.y - a.y) * t, z: a.z + (b.z - a.z) * t });

export function normalisierePalisadenEinstellungen(source = {}) {
  const bauart = Object.hasOwn(PALISADEN_BAUART_VORGABEN, source.bauart) ? source.bauart : 'beeteinfassung';
  const vorgabe = PALISADEN_BAUART_VORGABEN[bauart];
  const wert = (key, fallback = vorgabe[key]) => source[key] ?? fallback;
  const holzbild = ['kdi-hell', 'natur', 'rustikal', 'vergraut'].includes(wert('holzbild')) ? wert('holzbild') : vorgabe.holzbild;
  return Object.freeze({
    bauart,
    sichtHoeheM: clamp(finite(wert('sichtHoeheM'), 0.32), 0.20, 2.40),
    durchmesserM: clamp(finite(wert('durchmesserM'), 0.10), 0.04, 0.30),
    querschnitt: ['rund', 'halb', 'gespalten'].includes(wert('querschnitt')) ? wert('querschnitt') : vorgabe.querschnitt,
    kopfProfil: ['landschaft', 'waagerecht', 'getreppt'].includes(wert('kopfProfil')) ? wert('kopfProfil') : vorgabe.kopfProfil,
    kopfForm: ['flach', 'spitz'].includes(wert('kopfForm')) ? wert('kopfForm') : vorgabe.kopfForm,
    holzbild,
    staffelM: clamp(finite(wert('staffelM', .12), 0.12), 0.08, 0.24),
    variationM: clamp(finite(wert('variationM'), 0.004), 0, 0.03),
    rhythmus: ['keiner', 'welle', 'wechsel', 'gruppen'].includes(wert('rhythmus')) ? wert('rhythmus') : vorgabe.rhythmus,
    rhythmusM: clamp(finite(wert('rhythmusM'), 0), 0, 0.50),
    ueberdeckung: clamp(finite(wert('ueberdeckung'), 0), 0, 0.35),
    bodenprofil: ['neutral', 'mulch', 'mulch-links', 'mulch-rechts', 'limes-wall', 'limes-graben'].includes(wert('bodenprofil')) ? wert('bodenprofil') : vorgabe.bodenprofil,
    anschlussSeite: wert('anschlussSeite') === 'aussen' || (source.anschlussSeite == null && source.bodenprofil === 'mulch-rechts') ? 'aussen' : 'innen',
    profilSeite: wert('profilSeite') === 'aussen' ? 'aussen' : 'innen',
    packung: clamp(finite(source.packung, holzbild === 'rustikal' ? 0.95 : 0.982), 0.60, 0.995),
    drainageM: clamp(finite(source.drainageM, 0.20), 0.15, 0.30),
    seed: Math.max(1, Math.round(finite(source.seed, 7)))
  });
}

function arcTable(centerline) {
  const points = (centerline || []).map(point).filter((entry, index, list) => index === 0 || distance(entry, list[index - 1]) > EPSILON);
  if (points.length < 2) throw new Error('A palisade needs at least two distinct points.');
  const stations = [0];
  for (let index = 1; index < points.length; index += 1) stations.push(stations.at(-1) + distance(points[index - 1], points[index]));
  return { points, stations, total: stations.at(-1) };
}

function sampleArc(table, station) {
  const target = clamp(station, 0, table.total);
  let index = 1;
  while (index < table.stations.length && table.stations[index] < target) index += 1;
  index = Math.min(index, table.points.length - 1);
  const fromS = table.stations[index - 1], toS = table.stations[index];
  return lerpPoint(table.points[index - 1], table.points[index], (target - fromS) / Math.max(EPSILON, toS - fromS));
}

function hash01(value) {
  const x = Math.sin(value * 91.3458 + 12.771) * 47453.5453;
  return x - Math.floor(x);
}

function smooth(values, closed, radius) {
  if (radius <= 0) return values.slice();
  return values.map((_, index) => {
    let weighted = 0, weightSum = 0;
    for (let offset = -radius; offset <= radius; offset += 1) {
      let sampleIndex = index + offset;
      if (closed) sampleIndex = (sampleIndex % values.length + values.length) % values.length;
      else sampleIndex = clamp(sampleIndex, 0, values.length - 1);
      const weight = radius + 1 - Math.abs(offset);
      weighted += values[sampleIndex] * weight;
      weightSum += weight;
    }
    return weighted / weightSum;
  });
}

function topProfile(grounds, settings, closed) {
  if (settings.kopfProfil === 'waagerecht') {
    const top = Math.max(...grounds) + settings.sichtHoeheM;
    return grounds.map(() => top);
  }
  const radius = clamp(Math.round(0.42 / settings.durchmesserM), 1, 4);
  const reference = smooth(grounds, closed, radius).map((ground, index) => Math.max(ground, grounds[index] - settings.sichtHoeheM * 0.48));
  if (settings.kopfProfil === 'getreppt') {
    const origin = reference[0] + settings.sichtHoeheM;
    return reference.map((ground, index) => {
      const stepped = origin + Math.round((ground + settings.sichtHoeheM - origin) / settings.staffelM) * settings.staffelM;
      return Math.max(stepped, grounds[index] + Math.max(0.16, settings.sichtHoeheM * 0.68));
    });
  }
  return reference.map((ground, index) => {
    // Ein breiter, absichtlicher Bogen statt zufaelligem Zaehnchenrauschen. Das
    // entspricht den gaengigen landschaftsbaulichen Reihen, deren Kopflinie als
    // Ganzes gelesen und mit einer Schnur ausgerichtet wird.
    const t = closed ? index / Math.max(1, grounds.length) : index / Math.max(1, grounds.length - 1);
    const rhythm = settings.bauart === 'beeteinfassung'
      ? Math.sin(t * Math.PI) * Math.min(0.025, settings.sichtHoeheM * 0.07)
      : 0;
    return Math.max(ground + settings.sichtHoeheM + rhythm, grounds[index] + Math.max(0.16, settings.sichtHoeheM * 0.68));
  });
}

function applyTopRhythm(tops, grounds, settings, closed) {
  if (settings.rhythmus === 'keiner' || settings.rhythmusM <= EPSILON) return tops;
  return tops.map((top, index) => {
    const t = closed ? index / Math.max(1, tops.length) : index / Math.max(1, tops.length - 1);
    let offset = 0;
    if (settings.rhythmus === 'welle') offset = Math.sin(t * Math.PI * (closed ? 4 : 3)) * settings.rhythmusM * 0.5;
    else if (settings.rhythmus === 'wechsel') offset = (index % 2 === 0 ? 0.5 : -0.5) * settings.rhythmusM;
    else offset = ((Math.floor(index / 3) % 2 === 0) ? 0.5 : -0.5) * settings.rhythmusM;
    let rhythmTop = top + offset;
    // Eine getreppte Kopflinie besteht aus waagerechten Schnurhoehen. Der Rhythmus
    // darf zwischen diesen Hoehen wechseln, aber keine schiefen Zwischenstufen erfinden.
    if (settings.kopfProfil === 'getreppt') {
      const origin = tops[0];
      rhythmTop = origin + Math.round((rhythmTop - origin) / settings.staffelM) * settings.staffelM;
    }
    // Auch das Tal eines ausgepraegten Rhythmus bleibt als sichtbare Palisade lesbar.
    // 16 cm statt einer numerisch knappen 15-cm-Grenze gibt auf welligem Terrain
    // ausreichend Reserve fuer Rundung und spaetere Meshverarbeitung.
    return Math.max(rhythmTop, grounds[index] + 0.16);
  });
}

export function palisadenKostenGrenzen(planOrSettings, runningM = null) {
  if (Array.isArray(planOrSettings?.palisaden)) {
    const count = planOrSettings.palisaden.length;
    return Object.freeze({ drawCalls: 1, bauteile: count, dreiecke: count * 98, vertices: count * 294 });
  }
  const settings = normalisierePalisadenEinstellungen(planOrSettings);
  const count = Math.ceil(Math.max(0, finite(runningM, 0)) / (settings.durchmesserM * settings.packung)) + 1;
  return Object.freeze({ drawCalls: 1, bauteile: count, dreiecke: count * 98, vertices: count * 294 });
}

export function planePalisadenreihe({ centerline, settings: source = {}, heightAt = () => 0, closed = false } = {}) {
  const settings = normalisierePalisadenEinstellungen(source);
  const table = arcTable(centerline);
  const isClosed = closed === true || distance(table.points[0], table.points.at(-1)) < 1e-5;
  const intervalCount = Math.max(isClosed ? 6 : 1, Math.ceil(table.total / (settings.durchmesserM * settings.packung)));
  const postCount = isClosed ? intervalCount : intervalCount + 1;
  const stations = Array.from({ length: postCount }, (_, index) => table.total * index / intervalCount);
  const sampledCenters = stations.map(station => ({ station, ...sampleArc(table, station) }));
  const centerDistance = (a, b) => Math.hypot(b.x - a.x, b.z - a.z);
  let conflictAt = -1;
  if (!isClosed) {
    for (let b = 3; b < sampledCenters.length && conflictAt < 0; b += 1) {
      for (let a = 0; a <= b - 3; a += 1) {
        if (centerDistance(sampledCenters[a], sampledCenters[b]) < settings.durchmesserM * 0.92) { conflictAt = b; break; }
      }
    }
  }
  const centers = conflictAt > 0 ? sampledCenters.slice(0, Math.max(2, conflictAt)) : sampledCenters;
  // A post owns a real footprint, not just a center sample.  The highest sample
  // defines the visible terrain contact; the foot is measured from the lowest
  // sample so even a steep cross-slope retains the full embedment and can never
  // expose a floating underside.
  const groundFootprints = centers.map(center => {
    const radius = settings.durchmesserM * 0.52;
    const samples = [finite(heightAt(center.x, center.z), center.y)];
    for (let sample = 0; sample < 8; sample += 1) {
      const angle = sample / 8 * Math.PI * 2;
      samples.push(finite(heightAt(center.x + Math.cos(angle) * radius, center.z + Math.sin(angle) * radius), center.y));
    }
    return Object.freeze({ centerY: samples[0], minimumY: Math.min(...samples), maximumY: Math.max(...samples) });
  });
  const grounds = groundFootprints.map(contact => contact.maximumY);
  const tops = applyTopRhythm(topProfile(grounds, settings, isClosed), grounds, settings, isClosed);
  const embedM = Math.max(0.20, settings.sichtHoeheM * 0.50);
  const palisades = centers.map((center, index) => {
    // Waagerecht und getreppt sind vermessene Kopflinien. Handwerksstreuung bleibt bei
    // diesen Modi in Durchmesser, Textur und leichter Lotabweichung sichtbar, darf aber
    // die festgelegte Schnurhoehe nicht wieder zerstoeren.
    const variation = settings.kopfProfil === 'landschaft'
      ? (hash01(settings.seed * 31 + index * 17) - 0.5) * 2 * settings.variationM
      : 0;
    const topY = tops[index] + variation;
    const contact = groundFootprints[index];
    const before = centers[index - 1] ?? (isClosed ? centers.at(-1) : center);
    const after = centers[index + 1] ?? (isClosed ? centers[0] : center);
    const length = centerDistance(before, after);
    if (length < 1e-6) throw new RangeError('Widen the turn to fit upright piles.');
    const tangent = { x: (after.x - before.x) / length, z: (after.z - before.z) / length };
    const groundY = contact.maximumY;
    return Object.freeze({
      id: `palisade-${index}`,
      rolle: 'palisade',
      art: settings.querschnitt === 'rund' ? 'rundholzpalisade' : settings.querschnitt === 'halb' ? 'halbholzpalisade' : 'spaltholzpalisade',
      station: center.station, tangent,
      x: center.x,
      z: center.z,
      groundY,
      centerGroundY: contact.centerY,
      minimumGroundY: contact.minimumY,
      maximumGroundY: contact.maximumY,
      footY: contact.minimumY - embedM,
      drainageBottomY: contact.minimumY - embedM - settings.drainageM,
      topY: Math.max(topY, groundY + 0.15),
      diameterM: settings.durchmesserM,
      querschnitt: settings.querschnitt,
      kopfForm: settings.kopfForm,
      holzbild: settings.holzbild,
      embedM,
      minimumEmbedM: contact.minimumY - (contact.minimumY - embedM),
      anschluss: 'dicht-an-dicht; einzeln-lotrecht; kiesdrainage'
    });
  });

  const neighborDistances = [];
  for (let index = 1; index < palisades.length; index += 1) neighborDistances.push(centerDistance(palisades[index - 1], palisades[index]));
  if (isClosed && palisades.length > 2) neighborDistances.push(centerDistance(palisades.at(-1), palisades[0]));
  const minimumNeighborM = Math.min(...neighborDistances);
  const maximumNeighborM = Math.max(...neighborDistances);
  const minimumRatio = minimumNeighborM / settings.durchmesserM;
  const maximumRatio = maximumNeighborM / settings.durchmesserM;
  const warnings = [];
  if (minimumRatio < 0.78) warnings.push('Widen the curve to avoid excessive overlap between neighbouring piles.');
  if (maximumRatio > 1.002) warnings.push('A gap has opened between neighbouring piles.');
  let minimumNonlocalM = Infinity;
  for (let a = 0; a < palisades.length; a += 1) for (let b = a + 3; b < palisades.length; b += 1) {
    if (isClosed && (a === 0 || a === 1) && b >= palisades.length - 2) continue;
    minimumNonlocalM = Math.min(minimumNonlocalM, centerDistance(palisades[a], palisades[b]));
  }
  if (minimumNonlocalM < settings.durchmesserM * 0.92) warnings.push('The path runs back into the palisade.');
  const adjustments = conflictAt > 0 ? ['Path clipped before a nonlocal overlap.'] : [];
  const visibleHeights = palisades.map(entry => entry.topY - entry.groundY);
  const totalLengths = palisades.map(entry => entry.topY - entry.footY);
  const minimumEmbedBelowFootprintM = Math.min(...palisades.map(entry => entry.minimumGroundY - entry.footY));
  const plan = {
    version: PALISADEN_PLAN_VERSION,
    family: 'palisadenreihe',
    closed: isClosed,
    settings,
    runningM: conflictAt > 0 ? centers.at(-1).station : table.total,
    palisades,
    foundation: Object.freeze({ art: 'kiesdrainage', depthM: settings.drainageM, widthM: settings.durchmesserM * 1.55 }),
    diagnostics: Object.freeze({
      valid: warnings.length === 0,
      warnings,
      adjusted: adjustments.length > 0,
      adjustments,
      inputRunningM: table.total,
      palisades: palisades.length,
      minimumNeighborM,
      maximumNeighborM,
      minimumPackingRatio: minimumRatio,
      maximumPackingRatio: maximumRatio,
      minimumNonlocalM,
      minimumVisibleM: Math.min(...visibleHeights),
      maximumVisibleM: Math.max(...visibleHeights),
      minimumTotalM: Math.min(...totalLengths),
      maximumTotalM: Math.max(...totalLengths),
      embedM,
      minimumEmbedBelowFootprintM,
      drainageM: settings.drainageM
    })
  };
  plan.costLimits = palisadenKostenGrenzen(plan);
  return Object.freeze(plan);
}
