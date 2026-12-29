// Semantischer Plan fuer einen traditionellen Staketenzaun aus gespaltenen
// Kastanien-/Haselhoelzern. Die Staketen sind ein gespanntes Zaunband und keine
// eingegrabene Palisadenreihe: Nur die kraeftigen Tragpfosten gruenden im Boden.

export const STAKETENZAUN_PLAN_VERSION = 1;

const EPSILON = 1e-7;
const clamp = (value, min, max) => Math.max(min, Math.min(max, value));
const finite = (value, fallback) => Number.isFinite(Number(value)) ? Number(value) : fallback;
const distance2d = (a, b) => Math.hypot((b?.x ?? 0) - (a?.x ?? 0), (b?.z ?? 0) - (a?.z ?? 0));
const lerp = (a, b, t) => a + (b - a) * t;
const lerpPoint = (a, b, t) => ({ x: lerp(a.x, b.x, t), z: lerp(a.z, b.z, t) });

function hash01(value) {
  const x = Math.sin(value * 91.783 + 17.219) * 43758.5453;
  return x - Math.floor(x);
}

export function normalisiereStaketenzaunEinstellungen(source = {}) {
  const verbindung = ['draht', 'querholz', 'seil'].includes(source.verbindung) ? source.verbindung : 'draht';
  const hoeheM = clamp(finite(source.hoeheM, 1.05), 0.45, 2.0);
  const reihenAuto = hoeheM <= 0.75 ? 2 : hoeheM <= 1.35 ? 3 : 4;
  return Object.freeze({
    hoeheM,
    staketeBreiteM: clamp(finite(source.staketeBreiteM, 0.055), 0.035, 0.085),
    staketeTiefeM: clamp(finite(source.staketeTiefeM, 0.042), 0.026, 0.07),
    lichteWeiteM: clamp(finite(source.lichteWeiteM, 0.05), 0.025, 0.12),
    pfostenDurchmesserM: clamp(finite(source.pfostenDurchmesserM, 0.11), 0.08, 0.16),
    pfostenZielabstandM: clamp(finite(source.pfostenZielabstandM, 1.8), 1.2, 2.4),
    bodenfreiheitM: clamp(finite(source.bodenfreiheitM, 0.06), 0.04, 0.12),
    einbindetiefeM: clamp(finite(source.einbindetiefeM, Math.max(0.42, hoeheM * 0.38)), 0.35, 0.8),
    variationM: clamp(finite(source.variationM, 0.034), 0, 0.06),
    kopfForm: ['handgehauen', 'stumpf', 'gemischt'].includes(source.kopfForm) ? source.kopfForm : 'gemischt',
    holzbild: ['kastanie-hell', 'kastanie-natur', 'hasel', 'vergraut'].includes(source.holzbild) ? source.holzbild : 'kastanie-hell',
    verbindung,
    verbindungsReihen: clamp(Math.round(finite(source.verbindungsReihen, reihenAuto)), 2, 4),
    montageseite: source.montageseite === 'rechts' ? 'rechts' : 'links',
    seed: Math.max(1, Math.round(finite(source.seed, 7)))
  });
}

function arcTable(centerline) {
  const points = (Array.isArray(centerline) ? centerline : []).flatMap(entry => {
    const x = Number(entry?.x), z = Number(entry?.z);
    return Number.isFinite(x) && Number.isFinite(z) ? [{ x, z }] : [];
  }).filter((entry, index, list) => index === 0 || distance2d(entry, list[index - 1]) > EPSILON);
  if (points.length < 2) throw new Error('A chestnut fence needs at least two distinct points.');
  const stations = [0];
  for (let index = 1; index < points.length; index += 1) stations.push(stations.at(-1) + distance2d(points[index - 1], points[index]));
  return { points, stations, total: stations.at(-1) };
}

function sampleArc(table, station) {
  const target = clamp(station, 0, table.total);
  let index = 1;
  while (index < table.stations.length && table.stations[index] < target) index += 1;
  index = Math.min(index, table.points.length - 1);
  const from = table.stations[index - 1], to = table.stations[index];
  return lerpPoint(table.points[index - 1], table.points[index], (target - from) / Math.max(EPSILON, to - from));
}

function frameAt(table, station, windowM = 0.22) {
  const cyclic = distance2d(table.points[0], table.points.at(-1)) < 1e-5;
  const at = s => sampleArc(table, cyclic ? (s + table.total) % table.total : s);
  const before = at(station - windowM), after = at(station + windowM);
  const length = Math.max(EPSILON, distance2d(before, after));
  const tangent = { x: (after.x - before.x) / length, z: (after.z - before.z) / length };
  return { tangent, normal: { x: -tangent.z, z: tangent.x } };
}

function footprintHeight(heightAt, center, frame, halfWidth, halfDepth) {
  const points = [
    center,
    { x: center.x + frame.tangent.x * halfWidth + frame.normal.x * halfDepth, z: center.z + frame.tangent.z * halfWidth + frame.normal.z * halfDepth },
    { x: center.x + frame.tangent.x * halfWidth - frame.normal.x * halfDepth, z: center.z + frame.tangent.z * halfWidth - frame.normal.z * halfDepth },
    { x: center.x - frame.tangent.x * halfWidth + frame.normal.x * halfDepth, z: center.z - frame.tangent.z * halfWidth + frame.normal.z * halfDepth },
    { x: center.x - frame.tangent.x * halfWidth - frame.normal.x * halfDepth, z: center.z - frame.tangent.z * halfWidth - frame.normal.z * halfDepth }
  ];
  const heights = points.map(point => finite(heightAt(point.x, point.z), 0));
  return Object.freeze({ centerY: heights[0], minimumY: Math.min(...heights), maximumY: Math.max(...heights) });
}

function conflictLimit(samples, minimumM, closed) {
  if (closed) return samples.length;
  for (let b = 4; b < samples.length; b += 1) {
    for (let a = 0; a <= b - 4; a += 1) {
      if (distance2d(samples[a], samples[b]) < minimumM) return b;
    }
  }
  return samples.length;
}

function rowFractions(count) {
  if (count === 2) return [0.30, 0.72];
  if (count === 3) return [0.22, 0.51, 0.80];
  return [0.18, 0.40, 0.63, 0.84];
}

function postBandClearanceAt(stakete, post, fraction) {
  const bendEnvelope = fraction * fraction * (3 - 2 * fraction);
  const center = {
    x: stakete.x + stakete.tangent.x * stakete.bendTangentM * bendEnvelope + stakete.normal.x * stakete.bendNormalM * bendEnvelope,
    z: stakete.z + stakete.tangent.z * stakete.bendTangentM * bendEnvelope + stakete.normal.z * stakete.bendNormalM * bendEnvelope
  };
  const delta = { x: post.x - center.x, z: post.z - center.z };
  const tangentDistance = Math.abs(delta.x * stakete.tangent.x + delta.z * stakete.tangent.z);
  const normalDistance = Math.abs(delta.x * stakete.normal.x + delta.z * stakete.normal.z);
  const outsideTangent = Math.max(0, tangentDistance - stakete.widthM * 0.525);
  const outsideNormal = Math.max(0, normalDistance - stakete.depthM * 0.525);
  return Math.hypot(outsideTangent, outsideNormal) - post.diameterM * 0.52;
}

export function planeStaketenzaun({ centerline, settings: source = {}, heightAt = () => 0, closed = false } = {}) {
  const settings = normalisiereStaketenzaunEinstellungen(source);
  const table = arcTable(centerline);
  const isClosed = closed === true || distance2d(table.points[0], table.points.at(-1)) < 1e-5;
  const targetPitch = settings.staketeBreiteM + settings.lichteWeiteM;
  const intervalCount = Math.max(isClosed ? 12 : 2, Math.ceil(table.total / targetPitch));
  const rawStations = Array.from({ length: isClosed ? intervalCount : intervalCount + 1 }, (_, index) => table.total * index / intervalCount);
  const rawSamples = rawStations.map(station => ({ station, ...sampleArc(table, station) }));
  const limit = conflictLimit(rawSamples, Math.max(settings.pfostenDurchmesserM * 0.82, targetPitch * 0.82), isClosed);
  const samples = rawSamples.slice(0, Math.max(2, limit));

  const actualPitchM = samples.length > 1 ? (samples.at(-1).station - samples[0].station) / (samples.length - 1) : targetPitch;
  const runningM = isClosed ? table.total : samples.at(-1).station - samples[0].station;
  const bayCount = Math.max(isClosed ? 3 : 1, Math.ceil(runningM / settings.pfostenZielabstandM));
  const supportStations = Array.from({ length: isClosed ? bayCount : bayCount + 1 }, (_, index) => runningM * index / bayCount);
  const mountSign = settings.montageseite === 'links' ? 1 : -1;
  const postRadiusEnvelopeM = settings.pfostenDurchmesserM * 0.52;
  const bandSurfaceClearanceM = 0.004;
  const supportOffsetMagnitudeM = postRadiusEnvelopeM + settings.staketeTiefeM * 0.56 + bandSurfaceClearanceM;
  const supportAnchors = supportStations.map(station => {
    const center = sampleArc(table, station), frame = frameAt(table, station, 0.32);
    return Object.freeze({
      station,
      x: center.x + frame.normal.x * mountSign * supportOffsetMagnitudeM,
      z: center.z + frame.normal.z * mountSign * supportOffsetMagnitudeM,
      tangent: frame.tangent,
      normal: frame.normal,
      diameterM: settings.pfostenDurchmesserM
    });
  });
  const staketen = samples.map((sample, index) => {
    let frame = frameAt(table, sample.station, clamp(actualPitchM * 1.8, 0.16, 0.34));
    if (settings.verbindung === 'querholz') {
      // Rigid rails span post-to-post. Attach each pale to that chord.
      const unit = sample.station / runningM * bayCount;
      const i = Math.min(bayCount - 1, Math.floor(unit));
      const a = supportAnchors[i], b = supportAnchors[(i + 1) % supportAnchors.length];
      const length = distance2d(a, b);
      if (length < .1) throw new RangeError('Cross rails need distinct supports.');
      const tangent = { x: (b.x - a.x) / length, z: (b.z - a.z) / length };
      const normal = { x: -tangent.z, z: tangent.x };
      frame = { tangent, normal };
      const center = lerpPoint(a, b, unit - i);
      const seat = lerpPoint(a.normal, b.normal, unit - i);
      sample = {
        station: sample.station,
        x: center.x - mountSign * seat.x * supportOffsetMagnitudeM,
        z: center.z - mountSign * seat.z * supportOffsetMagnitudeM
      };
    }
    const widthNoise = (hash01(settings.seed * 37 + index * 19) - 0.5) * 0.34;
    const widthM = Math.min(actualPitchM - Math.max(.022, settings.lichteWeiteM * .78), settings.staketeBreiteM * (1 + widthNoise));
    const depthM = settings.staketeTiefeM * (0.88 + hash01(settings.seed * 53 + index * 23) * 0.24);
    const contact = footprintHeight(heightAt, sample, frame, widthM * 0.5, depthM * 0.5);
    const baseY = contact.maximumY + settings.bodenfreiheitM;
    const broadWave = Math.sin((index / Math.max(1, samples.length - 1)) * Math.PI * (isClosed ? 6 : 3) + settings.seed * 0.31) * settings.variationM * 0.46;
    const hand = (hash01(settings.seed * 71 + index * 29) - 0.5) * settings.variationM * 0.72;
    const topY = baseY + settings.hoeheM + broadWave + hand;
    let bendTangentM = (hash01(settings.seed * 83 + index * 31) - 0.5) * 2 * Math.min(0.030, settings.variationM * 0.9 + 0.007, Math.max(.001, (actualPitchM - widthM - .012) / 2));
    let bendNormalM = (hash01(settings.seed * 97 + index * 43) - 0.5) * 2 * Math.min(0.024, settings.variationM * 0.72 + 0.005);
    if (settings.verbindung === 'querholz') bendNormalM = 0;
    const adjacent = supportAnchors.filter(p => Math.abs(p.x - sample.x) < .25 && Math.abs(p.z - sample.z) < .25);
    const clearanceForScale = scale => {
      const candidate = { ...sample, tangent: frame.tangent, normal: frame.normal, widthM, depthM, bendTangentM: bendTangentM * scale, bendNormalM: bendNormalM * scale };
      return Math.min(...adjacent.flatMap(post => [0.36, 0.72, 1].map(fraction => postBandClearanceAt(candidate, post, fraction))));
    };
    if (clearanceForScale(1) < 0.001) {
      // Nur die kollisionswirksame Kruemmung wird zurueckgenommen. So bleiben
      // freie Staketen natuerlich, waehrend Anschlussstaebe den realen Pfosten
      // an keiner Hoehe durchdringen.
      let safe = 0, unsafe = 1;
      for (let iteration = 0; iteration < 14; iteration += 1) {
        const candidate = (safe + unsafe) * 0.5;
        if (clearanceForScale(candidate) >= 0.001) safe = candidate;
        else unsafe = candidate;
      }
      bendTangentM *= safe;
      bendNormalM *= safe;
    }
    // Die Referenzen mischen stumpf gebrochene und handbehauene Koepfe. Eine
    // Spitzenmehrheit las im ersten Render wie industriell gefraeste Zaunlatten.
    const mixedPoint = hash01(settings.seed * 101 + index * 47) > 0.46;
    const headShape = settings.kopfForm === 'gemischt' ? (mixedPoint ? 'handgehauen' : 'stumpf') : settings.kopfForm;
    return Object.freeze({
      id: `stakete-${index}`,
      rolle: 'stakete',
      station: sample.station,
      x: sample.x,
      z: sample.z,
      tangent: frame.tangent,
      normal: frame.normal,
      contact,
      baseY,
      topY,
      widthM,
      depthM,
      bendTangentM,
      bendNormalM,
      headShape,
      anschluss: `${settings.verbindung}; bodenabstand; gespaltenes-vollholz`
    });
  });

  const pfosten = supportAnchors.map((anchor, index) => {
    const { station } = anchor, frame = anchor;
    // Das Staketenband liegt vor dem Tragpfosten. Die fruehere 12-mm-
    // Durchdringung verschmolz beide Holzkoerper in der Draufsicht. Der kleine
    // definierte Abstand haelt die unregelmaessigen Querschnitte getrennt,
    // waehrend die pfostenseitige Drahtlage unmittelbar an der Pfostenflaeche sitzt.
    const placed = { x: anchor.x, z: anchor.z };
    const contact = footprintHeight(heightAt, placed, frame, settings.pfostenDurchmesserM * 0.52, settings.pfostenDurchmesserM * 0.52);
    return Object.freeze({
      id: `pfosten-${index}`,
      rolle: 'tragpfosten',
      station,
      x: placed.x,
      z: placed.z,
      tangent: frame.tangent,
      normal: frame.normal,
      contact,
      footY: contact.minimumY - settings.einbindetiefeM,
      topY: contact.maximumY + settings.hoeheM + 0.10,
      diameterM: settings.pfostenDurchmesserM,
      embedM: settings.einbindetiefeM,
      bandSurfaceClearanceM,
      anschluss: 'eingegrabener-tragpfosten; holzquerschnitte-getrennt; pfostenseitiger-draht-anliegend'
    });
  });

  const rowYs = rowFractions(settings.verbindungsReihen);
  const verbindungen = rowYs.map((fraction, row) => Object.freeze({
    id: `verbindung-${row}`,
    rolle: settings.verbindung,
    row,
    fraction,
    thicknessM: settings.verbindung === 'seil' ? 0.006 : settings.verbindung === 'querholz' ? 0.045 : 0.0032,
    anschluss: settings.verbindung === 'querholz' ? 'feldweise-in-tragpfosten-eingelassen' : 'durchgehend-gespannt-und-am-pfosten-befestigt'
  }));

  const gaps = [];
  for (let index = 1; index < staketen.length; index += 1) gaps.push(distance2d(staketen[index - 1], staketen[index]) - (staketen[index - 1].widthM + staketen[index].widthM) * 0.5);
  const postSpacings = [];
  for (let index = 1; index < pfosten.length; index += 1) postSpacings.push(pfosten[index].station - pfosten[index - 1].station);
  if (isClosed) {
    postSpacings.push(runningM - pfosten.at(-1).station);
    gaps.push(distance2d(staketen.at(-1), staketen[0]) - .5 * (staketen.at(-1).widthM + staketen[0].widthM));
  }
  const warnings = [];
  if (Math.min(...gaps) < 0.018) warnings.push('Pales are too close together inside the bend.');
  if (Math.max(...gaps) > settings.lichteWeiteM * 1.65) warnings.push('The spacing between pales varies too much.');
  if (limit < rawSamples.length) warnings.push('Path clipped before a nonlocal overlap.');
  const minimumGroundClearanceM = Math.min(...staketen.map(entry => entry.baseY - entry.contact.maximumY));
  const minimumPostEmbedM = Math.min(...pfosten.map(entry => entry.contact.minimumY - entry.footY));
  // A 100 m run can exceed the JS argument limit when spread into Math.min.
  let minimumPostBandClearanceM = Infinity;
  for (const post of pfosten) for (const pale of staketen) {
    if (Math.max(Math.abs(post.x - pale.x), Math.abs(post.z - pale.z)) > minimumPostBandClearanceM + .25) continue;
    for (const fraction of [0, .36, .72, 1]) {
      minimumPostBandClearanceM = Math.min(minimumPostBandClearanceM, postBandClearanceAt(pale, post, fraction));
    }
  }

  return Object.freeze({
    version: STAKETENZAUN_PLAN_VERSION,
    family: 'staketenzaun',
    closed: isClosed,
    settings,
    runningM,
    staketen,
    pfosten,
    verbindungen,
    diagnostics: Object.freeze({
      valid: warnings.length === 0,
      warnings,
      adjusted: limit < rawSamples.length,
      inputRunningM: table.total,
      actualPitchM,
      minimumGapM: Math.min(...gaps),
      maximumGapM: Math.max(...gaps),
      maximumPostSpacingM: Math.max(...postSpacings),
      minimumGroundClearanceM,
      minimumPostEmbedM,
      minimumPostBandClearanceM,
      staketen: staketen.length,
      pfosten: pfosten.length,
      verbindungsReihen: verbindungen.length
    })
  });
}
