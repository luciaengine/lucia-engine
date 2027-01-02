// Pergola-Grammatik v4: ein serialisierbarer Bauplan entscheidet ueber Joche,
// Fachwerk, Rankgitter und Sockelmauern. Erst danach erzeugt der Compiler Dreiecke.

import { constructionTangentRadiusM } from './construction-centerline.js';

export const PERGOLA_PLAN_VERSION = 4;

const EPSILON = 1e-7;
const clamp = (wert, min, max) => Math.max(min, Math.min(max, wert));
const finite = (wert, ersatz) => Number.isFinite(Number(wert)) ? Number(wert) : ersatz;
const punkt = quelle => ({ x: finite(quelle?.x, 0), y: finite(quelle?.y, 0), z: finite(quelle?.z, 0) });
const distanz = (a, b) => Math.hypot(b.x - a.x, b.y - a.y, b.z - a.z);
const lerpPunkt = (a, b, t) => ({ x: a.x + (b.x - a.x) * t, y: a.y + (b.y - a.y) * t, z: a.z + (b.z - a.z) * t });

export function normalisierePergolaEinstellungen(quelle = {}) {
  const seitenwert = (wert, ersatz = 'ohne') => ['ohne', 'links', 'rechts', 'beidseitig'].includes(wert) ? wert : ersatz;
  const breiteM = clamp(finite(quelle.breiteM, 3.0), 1.8, 5.0);
  return Object.freeze({
    breiteM,
    supportWidthM: clamp(finite(quelle.supportWidthM, breiteM), .8, 5.0),
    lichteHoeheM: clamp(finite(quelle.lichteHoeheM, 2.55), 2.2, 3.4),
    zielJochM: clamp(finite(quelle.zielJochM, 2.4), 1.6, 3.2),
    dachRasterM: clamp(finite(quelle.dachRasterM, 0.48), 0.28, 0.9),
    fachwerkModus: ['ohne', 'enden', 'wechselnd', 'alle'].includes(quelle.fachwerkModus) ? quelle.fachwerkModus : 'enden',
    spalierSeite: seitenwert(quelle.spalierSeite, 'links'),
    spalierHoeheM: clamp(finite(quelle.spalierHoeheM, 0.85), 0.50, 1.65),
    gitterRasterM: clamp(finite(quelle.gitterRasterM, 0.42), 0.28, 0.72),
    mauerSeite: seitenwert(quelle.mauerSeite),
    mauerHoeheM: clamp(finite(quelle.mauerHoeheM, 0.72), 0.45, 1.15),
    pfostenM: clamp(finite(quelle.pfostenM, 0.20), 0.12, 0.26),
    traegerBreiteM: clamp(finite(quelle.traegerBreiteM, 0.16), 0.12, 0.22),
    traegerHoeheM: clamp(finite(quelle.traegerHoeheM, 0.22), 0.16, 0.30),
    sparrenBreiteM: clamp(finite(quelle.sparrenBreiteM, 0.09), 0.065, 0.14),
    sparrenHoeheM: clamp(finite(quelle.sparrenHoeheM, 0.14), 0.09, 0.18),
    strebeM: clamp(finite(quelle.strebeM, 0.125), 0.10, 0.17),
    gitterLatteM: clamp(finite(quelle.gitterLatteM, 0.052), 0.04, 0.075),
    gitterTiefeM: clamp(finite(quelle.gitterTiefeM, 0.028), 0.022, 0.045),
    holzschutzFugeM: clamp(finite(quelle.holzschutzFugeM, 0.06), 0.04, 0.09),
    dachUeberstandM: clamp(finite(quelle.dachUeberstandM, 0.24), 0.12, 0.45),
    mauerTiefeM: clamp(finite(quelle.mauerTiefeM, 0.24), 0.18, 0.36),
    canopyMode: quelle.canopyMode === 'cloth' ? 'cloth' : 'none',
    fabricColor: ['terracotta', 'sand', 'ivory', 'sage'].includes(quelle.fabricColor) ? quelle.fabricColor : 'terracotta',
    clothSagM: clamp(finite(quelle.clothSagM, 0.22), 0.08, 0.38),
    stonePiers: quelle.stonePiers === true,
    seed: Math.max(1, Math.round(finite(quelle.seed, 7)))
  });
}

function bogenTabelle(centerline) {
  const punkte = (centerline || []).map(punkt).filter((eintrag, index, liste) => index === 0 || distanz(eintrag, liste[index - 1]) > EPSILON);
  if (punkte.length < 2) throw new Error('A pergola needs two distinct path points.');
  const stationen = [0];
  for (let index = 1; index < punkte.length; index += 1) stationen.push(stationen.at(-1) + distanz(punkte[index - 1], punkte[index]));
  return { punkte, stationen, gesamt: stationen.at(-1) };
}

function sampleArc(tabelle, station) {
  const ziel = clamp(station, 0, tabelle.gesamt);
  let index = 1;
  while (index < tabelle.stationen.length && tabelle.stationen[index] < ziel) index += 1;
  index = Math.min(index, tabelle.punkte.length - 1);
  const vonS = tabelle.stationen[index - 1], bisS = tabelle.stationen[index];
  const t = (ziel - vonS) / Math.max(EPSILON, bisS - vonS);
  return lerpPunkt(tabelle.punkte[index - 1], tabelle.punkte[index], t);
}

function tangentArc(tabelle, station, radiusM = 0.3) {
  // Ein Joch ist ein gebautes Feld, kein Plottersegment. Eine 30-cm-Ableitung nahm
  // jeden Restzitterer der Malgeste als neue Bauteilrichtung auf; Pfosten und
  // Dachlamellen faecherten sichtbar auseinander. Die Richtung wird deshalb ueber
  // einen konstruktiven Ausschnitt gemittelt, bleibt aber an den Enden einseitig.
  const radius = Math.max(0.05, Math.min(radiusM, tabelle.gesamt * 0.12));
  const wrap = s => tabelle.closed ? (s + tabelle.gesamt) % tabelle.gesamt : clamp(s, 0, tabelle.gesamt);
  const a = sampleArc(tabelle, wrap(station - radius)), b = sampleArc(tabelle, wrap(station + radius));
  const laenge = Math.hypot(b.x - a.x, b.z - a.z) || 1;
  return { x: (b.x - a.x) / laenge, z: (b.z - a.z) / laenge };
}

function seitlich(p, tangent, quer, y = p.y) { return { x: p.x - tangent.z * quer, y, z: p.z + tangent.x * quer }; }
function verschiebe(p, richtung, distanzM, y = p.y) { return { x: p.x + richtung.x * distanzM, y, z: p.z + richtung.z * distanzM }; }
function ebene(punktWert, normale) { return { punkt: punkt(punktWert), normale: punkt(normale) }; }
function seiten(wert) { return wert === 'beidseitig' ? ['links', 'rechts'] : wert === 'ohne' ? [] : [wert]; }
function istHolz(rolle) { return !['mauer', 'mauerabdeckung', 'steinpfeiler', 'pfeilerabdeckung'].includes(rolle); }

export function pergolaKostenGrenzen(planOderEinstellungen, laufmeter = null) {
  const istPlan = Array.isArray(planOderEinstellungen?.mitglieder);
  if (istPlan) {
    const teile = planOderEinstellungen.mitglieder.length;
    const mitMauer = planOderEinstellungen.mitglieder.some(eintrag => !istHolz(eintrag.rolle));
    const stoff = planOderEinstellungen.stoffbahnen ?? [];
    const stoffDreiecke = stoff.length * 12 * 8 * 2 + (planOderEinstellungen.stoffschlaufen?.length ?? 0) * 120;
    const stoffVertices = stoff.length * 13 * 9 + (planOderEinstellungen.stoffschlaufen?.length ?? 0) * 78;
    const stoffTeile = stoff.length + (planOderEinstellungen.stoffschlaufen?.length ?? 0);
    const dreieckeFuer = eintrag => eintrag.rolle === 'dachlamelle' && eintrag.ausklinkungen?.length ? 44
      : eintrag.rolle === 'pfosten' && eintrag.zapfen ? 24
        : eintrag.rolle === 'querbalken' && eintrag.zapfen ? 36
          : eintrag.rolle === 'holznagel' ? 40 : 12;
    const verticesFuer = eintrag => eintrag.rolle === 'dachlamelle' && eintrag.ausklinkungen?.length ? 72
      : eintrag.rolle === 'pfosten' && eintrag.zapfen ? 48
        : eintrag.rolle === 'querbalken' && eintrag.zapfen ? 72
          : eintrag.rolle === 'holznagel' ? 64 : 24;
    const dreieckeBasis = planOderEinstellungen.mitglieder.reduce((summe, eintrag) => summe + dreieckeFuer(eintrag), 0);
    const verticesBasis = planOderEinstellungen.mitglieder.reduce((summe, eintrag) => summe + verticesFuer(eintrag), 0);
    return Object.freeze({ geometrien: Number(Boolean(teile)) + Number(mitMauer) + Number(Boolean(stoffTeile)),
      bauteile: Math.ceil((teile + stoffTeile) * 1.04 + 2), dreiecke: Math.ceil((dreieckeBasis + stoffDreiecke) * 1.04 + 24),
      vertices: Math.ceil((verticesBasis + stoffVertices) * 1.04 + 48) });
  }
  const settings = normalisierePergolaEinstellungen(planOderEinstellungen);
  const laenge = Math.max(0, finite(laufmeter, 0)), joche = Math.max(1, Math.round(laenge / settings.zielJochM));
  const grob = (joche + 1) * 3 + joche * 2 + Math.ceil(laenge / settings.dachRasterM) + 1 + joche * 36;
  return Object.freeze({ geometrien: 1 + Number(settings.mauerSeite !== 'ohne' || settings.stonePiers) + Number(settings.canopyMode === 'cloth'),
    bauteile: grob, dreiecke: grob * 40, vertices: grob * 64 });
}

function fachwerkRahmen(modus, joche) {
  const auswahl = new Set();
  if (modus === 'enden') { auswahl.add(0); auswahl.add(joche); }
  else if (modus === 'wechselnd') for (let rahmen = 1; rahmen < joche; rahmen += 2) auswahl.add(rahmen);
  else if (modus === 'alle') for (let rahmen = 0; rahmen <= joche; rahmen += 1) auswahl.add(rahmen);
  return auswahl;
}

function gitterSegmente(span, hoehe, raster) {
  const segmente = [], schritt = raster * Math.SQRT2;
  const fuegeHinzu = (richtung, c) => {
    const x0 = richtung > 0 ? Math.max(0, -c) : Math.max(0, c - hoehe);
    const x1 = richtung > 0 ? Math.min(span, hoehe - c) : Math.min(span, c);
    if (x1 - x0 < 0.16) return;
    segmente.push({ x0, y0: richtung > 0 ? x0 + c : -x0 + c, x1, y1: richtung > 0 ? x1 + c : -x1 + c });
  };
  for (let c = Math.ceil(-span / schritt) * schritt; c <= hoehe + EPSILON; c += schritt) fuegeHinzu(1, c);
  for (let c = 0; c <= span + hoehe + EPSILON; c += schritt) fuegeHinzu(-1, c);
  return segmente;
}

export function planePergola({ centerline, settings: quelle = {}, heightAt = () => 0, trellis = false, closed = false } = {}) {
  const settings = normalisierePergolaEinstellungen(quelle), tabelle = bogenTabelle(centerline);
  tabelle.closed = closed;
  let jochAnzahl = Math.max(closed ? 3 : 1, Math.round(tabelle.gesamt / settings.zielJochM));
  const halbeBreite = trellis ? 0 : settings.supportWidthM * 0.5;
  const halbeDachBreite = trellis ? 0 : settings.breiteM * 0.5;
  const richtungsProbeM = constructionTangentRadiusM(Math.max(settings.breiteM, settings.supportWidthM), settings.zielJochM);
  const knoten = [], mitglieder = [], knotenNachId = new Map();
  const setzeKnoten = (id, position, rolle, meta = {}) => {
    if (knotenNachId.has(id)) return knotenNachId.get(id);
    const neu = { id, rolle, ...punkt(position), ...meta }; knoten.push(neu); knotenNachId.set(id, neu); return neu;
  };
  const setzeMitglied = (id, rolle, art, von, bis, breite, hoehe, meta = {}) => mitglieder.push({ id, rolle, art, von: von.id || von, bis: bis.id || bis, breite, hoehe, ...meta });
  const baueSteinpfeiler = (index, seite, fuss, kopf, tangente) => {
    const capHeight = 0.12, baseY = fuss.y, bodyTop = kopf.y - capHeight;
    const courses = Math.max(2, Math.ceil((bodyTop - baseY) / 0.38));
    const course = (bodyTop - baseY) / courses;
    const width = Math.max(settings.pfostenM + 0.16, 0.34);
    let lower = fuss;
    for (let row = 0; row < courses; row++) {
      const topY = baseY + (row + 1) * course - 0.003;
      const start = lower;
      const top = setzeKnoten(`r${index}-pfeiler-${seite}-${row}-oben`, { ...fuss, y: topY }, 'maueranschluss', { rahmen: index, seite, kurs: row });
      setzeMitglied(`r${index}-pfeiler-${seite}-${row}`, 'steinpfeiler', 'mauerpfeiler', start, top, width, width,
        { rahmen: index, seite, kurs: row, ankerId: fuss.id, querAchse: { x: tangente.x, y: 0, z: tangente.z }, anschluss: 'geschichteter-mauerpfeiler' });
      lower = top;
    }
    const capLower = lower;
    const capDirection = { x: tangente.x, y: 0, z: tangente.z };
    setzeMitglied(`r${index}-pfeilerkappe-${seite}`, 'pfeilerabdeckung', 'abdeckung', capLower, kopf,
      width + 0.10, capHeight, { rahmen: index, seite, ankerId: fuss.id, querAchse: capDirection, anschluss: 'steinpfeilerkappe-unter-traeger' });
  };

  const zapfenHoeheM = clamp(settings.traegerHoeheM * 0.48, 0.09, 0.125);
  const pfostenZapfenM = clamp(Math.min(settings.pfostenM, settings.traegerBreiteM) * 0.62, 0.085, 0.11);
  const querZapfenLaengeM = clamp(settings.traegerBreiteM * 0.36, 0.045, 0.075);
  const ausklinkTiefeM = settings.sparrenHoeheM * 0.44;
  const baueRahmenRoh = anzahl => Array.from({ length: anzahl + 1 }, (_, index) => {
    const station = tabelle.gesamt * index / anzahl, mitte = sampleArc(tabelle, station), tangente = tangentArc(tabelle, station, richtungsProbeM);
    const linksXZ = seitlich(mitte, tangente, halbeBreite), rechtsXZ = seitlich(mitte, tangente, -halbeBreite);
    return { index, station, mitte, tangente, linksXZ, rechtsXZ, linksY: finite(heightAt(linksXZ.x, linksXZ.z), mitte.y), rechtsY: finite(heightAt(rechtsXZ.x, rechtsXZ.z), mitte.y) };
  });
  // Das Zieljoch wird auf der Mittellinie gerastert. In einer Kurve ist der
  // aeussere Laengstraeger jedoch laenger; dadurch konnte er trotz gueltigem
  // Zielmass knapp ueber die konstruktive Schlankheitsgrenze geraten. Nur an
  // solchen Kurven wird ein Joch ergaenzt, bis beide reale Seiten passen.
  const maxTraegerSpanneM = settings.traegerBreiteM * 24 * 0.985;
  let rahmenRoh = baueRahmenRoh(jochAnzahl);
  for (let versuch = 0; versuch < 8; versuch += 1) {
    let laengste = 0;
    for (let index = 0; index < rahmenRoh.length - 1; index += 1) {
      laengste = Math.max(
        laengste,
        distanz(rahmenRoh[index].linksXZ, rahmenRoh[index + 1].linksXZ),
        distanz(rahmenRoh[index].rechtsXZ, rahmenRoh[index + 1].rechtsXZ)
      );
    }
    if (laengste <= maxTraegerSpanneM) break;
    jochAnzahl += 1;
    rahmenRoh = baueRahmenRoh(jochAnzahl);
  }
  const dachY = Math.max(...rahmenRoh.flatMap(r => [r.linksY, r.rechtsY])) + settings.lichteHoeheM;
  const rahmen = rahmenRoh.slice(0, closed ? -1 : undefined).map(r => {
    const linksFuss = setzeKnoten(`r${r.index}-links-fuss`, { ...r.linksXZ, y: r.linksY }, 'fundament', { rahmen: r.index, seite: 'links' });
    if (trellis) {
      const linksPfostenM = settings.pfostenM;
      const linksKopf = setzeKnoten(`r${r.index}-links-kopf`, { ...r.linksXZ, y: r.linksY + 0.1 }, 'holzanschluss', { rahmen: r.index, seite: 'links' });
      setzeMitglied(`r${r.index}-pfosten-links`, 'pfosten', 'pfosten', linksFuss, linksKopf, linksPfostenM, linksPfostenM, {
        rahmen: r.index, seite: 'links', gierung: -Math.atan2(r.tangente.z, r.tangente.x), anschluss: 'spalierpfosten'
      });
      return { ...r, linksFuss, linksKopf, linksPfostenM };
    }
    const rechtsFuss = setzeKnoten(`r${r.index}-rechts-fuss`, { ...r.rechtsXZ, y: r.rechtsY }, 'fundament', { rahmen: r.index, seite: 'rechts' });
    const linksKopf = setzeKnoten(`r${r.index}-links-kopf`, { ...r.linksXZ, y: dachY }, 'auflager', { rahmen: r.index, seite: 'links' });
    const rechtsKopf = setzeKnoten(`r${r.index}-rechts-kopf`, { ...r.rechtsXZ, y: dachY }, 'auflager', { rahmen: r.index, seite: 'rechts' });
    const querBreite = clamp(Math.max(settings.breiteM, settings.supportWidthM) / 27, settings.traegerBreiteM, 0.22);
    const linksPfostenM = clamp((dachY - r.linksY) / 21.5, settings.pfostenM, 0.26), rechtsPfostenM = clamp((dachY - r.rechtsY) / 21.5, settings.pfostenM, 0.26);
    const pfostenKopfY = dachY - settings.traegerHoeheM * 0.5;
    const linksPfostenKopf = setzeKnoten(`r${r.index}-links-pfostenkopf`, { ...r.linksXZ, y: pfostenKopfY }, 'holzanschluss', { rahmen: r.index, seite: 'links' });
    const rechtsPfostenKopf = setzeKnoten(`r${r.index}-rechts-pfostenkopf`, { ...r.rechtsXZ, y: pfostenKopfY }, 'holzanschluss', { rahmen: r.index, seite: 'rechts' });
    const gierung = -Math.atan2(r.tangente.z, r.tangente.x);
    const pfostenZapfen = { hoeheM: zapfenHoeheM, breiteM: pfostenZapfenM, tiefeM: pfostenZapfenM };
    if (settings.stonePiers) {
      baueSteinpfeiler(r.index, 'links', linksFuss, linksPfostenKopf, r.tangente);
      baueSteinpfeiler(r.index, 'rechts', rechtsFuss, rechtsPfostenKopf, r.tangente);
    } else {
      setzeMitglied(`r${r.index}-pfosten-links`, 'pfosten', 'pfosten', linksFuss, linksPfostenKopf, linksPfostenM, linksPfostenM, { rahmen: r.index, seite: 'links', gierung, zapfen: pfostenZapfen, anschluss: 'schulter-und-zapfen-in-laengstraeger' });
      setzeMitglied(`r${r.index}-pfosten-rechts`, 'pfosten', 'pfosten', rechtsFuss, rechtsPfostenKopf, rechtsPfostenM, rechtsPfostenM, { rahmen: r.index, seite: 'rechts', gierung, zapfen: pfostenZapfen, tiefeM: pfostenZapfenM, anschluss: 'schulter-und-zapfen-in-laengstraeger' });
    }
    const querRichtung = { x: -r.tangente.z, z: r.tangente.x };
    const querbalkenY = dachY - ausklinkTiefeM;
    const querZapfenEinbindungM = Math.min(0.012, settings.traegerBreiteM * 0.075);
    const querbalkenSchulterM = settings.traegerBreiteM * 0.5 - querZapfenEinbindungM;
    const querLinks = setzeKnoten(`r${r.index}-quer-links`, verschiebe(linksKopf, querRichtung, -querbalkenSchulterM, querbalkenY), 'holzanschluss', { rahmen: r.index });
    const querRechts = setzeKnoten(`r${r.index}-quer-rechts`, verschiebe(rechtsKopf, querRichtung, querbalkenSchulterM, querbalkenY), 'holzanschluss', { rahmen: r.index });
    const querZapfenHoeheM = settings.traegerHoeheM * 0.36;
    const querZapfen = {
      laengeM: querZapfenLaengeM,
      breiteM: querBreite * 0.52,
      hoeheM: querZapfenHoeheM,
      hochVersatzM: (settings.traegerHoeheM - querZapfenHoeheM) * 0.5 - 0.008 + ausklinkTiefeM
    };
    setzeMitglied(`r${r.index}-querbalken`, 'querbalken', 'balken', querLinks, querRechts, querBreite, settings.traegerHoeheM, { rahmen: r.index, zapfen: querZapfen, absenkungM: ausklinkTiefeM, anschluss: 'abgesenkter-beidseitiger-zapfen-in-laengstraeger' });

    return { ...r, linksFuss, rechtsFuss, linksKopf, rechtsKopf, linksPfostenKopf, rechtsPfostenKopf, linksPfostenM, rechtsPfostenM };
  });

  // A closed path reuses its first post, beam joints and crosspiece at the seam.
  if (closed) rahmen.push({ ...rahmen[0], station: tabelle.gesamt });
  const gehrungsNormal = (seite, index) => {
    const key = seite === 'links' ? 'linksKopf' : 'rechtsKopf';
    const hier = rahmen[index][key], richtungen = [];
    if (index > 0 || closed) {
      const vorher = rahmen[index > 0 ? index - 1 : jochAnzahl - 1][key], laenge = distanz(vorher, hier);
      richtungen.push({ x: (hier.x - vorher.x) / laenge, z: (hier.z - vorher.z) / laenge });
    }
    if (index < jochAnzahl || closed) {
      const nachher = rahmen[index < jochAnzahl ? index + 1 : 1][key], laenge = distanz(hier, nachher);
      richtungen.push({ x: (nachher.x - hier.x) / laenge, z: (nachher.z - hier.z) / laenge });
    }
    const x = richtungen.reduce((summe, r) => summe + r.x, 0), z = richtungen.reduce((summe, r) => summe + r.z, 0);
    const laenge = Math.hypot(x, z) || 1;
    return { x: x / laenge, y: 0, z: z / laenge };
  };

  // Interior mitres bisect the post. At an open end the cut must clear the
  // entire shoulder, tenon and rafter seat, even when the last bay turns.
  const beamCut = (frame, side) => {
    const normal = gehrungsNormal(side, frame.index);
    const bearing = frame[side + 'Kopf'];
    const direction = closed ? 0 : frame.index === 0 ? -1 : frame.index === jochAnzahl ? 1 : 0;
    const runout = frame[side + 'PfostenM'] * 0.5 + settings.sparrenBreiteM;
    return ebene(verschiebe(bearing, normal, direction * runout, bearing.y), normal);
  };
  if (!trellis) for (let feld = 0; feld < jochAnzahl; feld += 1) {
    const a = rahmen[feld], b = rahmen[feld + 1];
    const linksA = beamCut(a, 'links'), linksB = beamCut(b, 'links');
    const rechtsA = beamCut(a, 'rechts'), rechtsB = beamCut(b, 'rechts');
    setzeMitglied(`f${feld}-laengstraeger-links`, 'laengstraeger', 'traeger', a.linksKopf, b.linksKopf, settings.traegerBreiteM, settings.traegerHoeheM, { feld, seite: 'links', schnittVon: linksA, schnittBis: linksB, anschluss: 'gehrungsstoss-ueber-pfostenzapfen' });
    setzeMitglied(`f${feld}-laengstraeger-rechts`, 'laengstraeger', 'traeger', a.rechtsKopf, b.rechtsKopf, settings.traegerBreiteM, settings.traegerHoeheM, { feld, seite: 'rechts', schnittVon: rechtsA, schnittBis: rechtsB, anschluss: 'gehrungsstoss-ueber-pfostenzapfen' });

  }

  // Das Dachraster wird je Joch verteilt. Dadurch ist jede Rahmenstation zwingend
  // zugleich eine Lamellenstation; die dortige Lamelle kann real auf dem abgesenkten
  // Querbalken tragen, statt auf einer Kurve wenige Zentimeter daneben zu schweben.
  const lamellenStationen = [];
  for (let feld = 0; feld < jochAnzahl; feld += 1) {
    const vonS = rahmen[feld].station, bisS = rahmen[feld + 1].station;
    const intervalle = Math.max(1, Math.round((bisS - vonS) / settings.dachRasterM));
    for (let schritt = 0; schritt < intervalle; schritt += 1) lamellenStationen.push(vonS + (bisS - vonS) * schritt / intervalle);
  }
  if (!closed) lamellenStationen.push(tabelle.gesamt);
  const lamellen = trellis ? 0 : lamellenStationen.length;
  const lamellenY = dachY + settings.traegerHoeheM * 0.5 + settings.sparrenHoeheM * 0.5 - ausklinkTiefeM;
  for (let index = 0; index < lamellen; index += 1) {
    const station = lamellenStationen[index], mitte = sampleArc(tabelle, station), tangente = tangentArc(tabelle, station, richtungsProbeM), quer = halbeDachBreite + settings.dachUeberstandM;
    const lamellenLaengeM = quer * 2;
    const links = setzeKnoten(`lamelle-${index}-links`, seitlich(mitte, tangente, quer, lamellenY), 'dachanschluss', { station, seite: 'links' });
    const rechts = setzeKnoten(`lamelle-${index}-rechts`, seitlich(mitte, tangente, -quer, lamellenY), 'dachanschluss', { station, seite: 'rechts' });
    const lamellenRichtung = { x: (rechts.x - links.x) / lamellenLaengeM, z: (rechts.z - links.z) / lamellenLaengeM };
    const kreuz2 = (ax, az, bx, bz) => ax * bz - az * bx;
    const auflager = (seite, erwartetM) => {
      const key = seite === 'links' ? 'linksKopf' : 'rechtsKopf';
      const treffer = [];
      for (let feld = 0; feld < jochAnzahl; feld += 1) {
        const a = rahmen[feld][key], b = rahmen[feld + 1][key];
        const sx = b.x - a.x, sz = b.z - a.z;
        const nenner = kreuz2(lamellenRichtung.x, lamellenRichtung.z, sx, sz);
        if (Math.abs(nenner) < 1e-8) continue;
        const qx = a.x - links.x, qz = a.z - links.z;
        const meter = kreuz2(qx, qz, sx, sz) / nenner;
        const u = kreuz2(qx, qz, lamellenRichtung.x, lamellenRichtung.z) / nenner;
        if (u < -1e-6 || u > 1 + 1e-6 || meter < -1e-6 || meter > lamellenLaengeM + 1e-6) continue;
        const schienenLaenge = Math.hypot(sx, sz) || 1;
        const nx = -sz / schienenLaenge, nz = sx / schienenLaenge;
        const projektion = Math.max(0.35, Math.abs(lamellenRichtung.x * nx + lamellenRichtung.z * nz));
        treffer.push({ meter, breiteM: settings.traegerBreiteM / projektion });
      }
      if (!treffer.length) return { meter: erwartetM, breiteM: settings.traegerBreiteM };
      return treffer.sort((a, b) => Math.abs(a.meter - erwartetM) - Math.abs(b.meter - erwartetM))[0];
    };
    const supportInset = halbeDachBreite + settings.dachUeberstandM - halbeBreite;
    if (supportInset < .035) throw new RangeError('Post axes must remain inside the rafter seats and roof eaves.');
    const linksAuflager = auflager('links', supportInset);
    const rechtsAuflager = auflager('rechts', lamellenLaengeM - supportInset);
    const ausklinkung = (seite, sitz) => ({
      vonM: Math.max(0, sitz.meter - sitz.breiteM * 0.5),
      bisM: Math.min(lamellenLaengeM, sitz.meter + sitz.breiteM * 0.5),
      tiefeM: ausklinkTiefeM,
      auflager: seite,
      auflagerAchseM: sitz.meter
    });
    const querbalkenAuflager = rahmen.find(r => Math.abs(r.station - station) < 1e-6)?.index ?? null;
    setzeMitglied(`lamelle-${index}`, 'dachlamelle', 'sparren', links, rechts, clamp(lamellenLaengeM / 58, settings.sparrenBreiteM, 0.14), settings.sparrenHoeheM, {
      station,
      querbalkenAuflager,
      anschluss: querbalkenAuflager == null ? 'zweifach-ausgeklinkt' : 'zweifach-ausgeklinkt-und-auf-querbalken',
      ausklinkungen: [
        ausklinkung('links', linksAuflager),
        ausklinkung('rechts', rechtsAuflager)
      ]
    });
  }

  const stoffbahnen = [], stoffschlaufen = [];
  if (!trellis && settings.canopyMode === 'cloth' && lamellen > 1) {
    const entlangSegmente = 12, querSegmente = 8;
    // The fabric clears the inside faces of both longitudinal beams.
    // The same cross-station carries a lower crossbeam at each bent.
    const inset = settings.stonePiers ? Math.max(.28, settings.pfostenM*.5+.15) : Math.max(.145, settings.pfostenM*.5+.032);
    const y = dachY - ausklinkTiefeM - settings.traegerHoeheM * .5 - .046;
    const supports = mitglieder.filter(m => m.rolle === 'dachlamelle');
    const edges = supports.map(support => {
      const a = knotenNachId.get(support.von), b = knotenNachId.get(support.bis);
      const width = Math.hypot(b.x-a.x,b.z-a.z);
      const [l,r] = support.ausklinkungen;
      const from = l.auflagerAchseM + Math.max(inset,l.bisM-l.auflagerAchseM+.045);
      const to = r.auflagerAchseM - Math.max(inset,r.auflagerAchseM-r.vonM+.045);
      if (to-from < .16) throw new RangeError('The pergola is too narrow for these fabric hangers.');
      const at = dist => ({ ...lerpPunkt(a,b,dist/width), y });
      return { left:at(from), right:at(to) };
    });
    const panelCount = closed ? lamellen : lamellen - 1;
    for (let index = 0; index < panelCount; index++) {
      const next = (index + 1) % lamellen;
      stoffbahnen.push({
        id: `cloth-panel-${index}`, stationStart: lamellenStationen[index],
        stationEnd: next > index ? lamellenStationen[next] : tabelle.gesamt,
        von: edges[index], bis: edges[next],
        sagM: settings.clothSagM, entlangSegmente, querSegmente, folds: 5,
        supportIds: [supports[index].id, supports[next].id]
      });
    }
    for (const [index,{left,right}] of edges.entries()) {
      const support = supports[index], bent = support.querbalkenAuflager;
      const width = Math.hypot(right.x-left.x,right.z-left.z);
      const direction = {x:(right.x-left.x)/width,y:0,z:(right.z-left.z)/width};
      const ceiling = bent == null ? lamellenY - settings.sparrenHoeheM*.5 : y + .046;
      for (const [side, u] of [['left', .05], ['right', .95]]) {
        const position = lerpPunkt(left,right,u);
        stoffschlaufen.push({
          id: `cloth-loop-${index}-${side}`, role:'cloth-loop', station: lamellenStationen[index],
          side, position, direction, mountPoint:{...position,y:ceiling},
          supportId:bent == null ? support.id : `r${bent}-querbalken`
        });
      }
    }
  }

  const aktiveFachwerkRahmen = fachwerkRahmen(settings.fachwerkModus, jochAnzahl);
  for (const rahmenIndex of [...aktiveFachwerkRahmen].sort((a, b) => a - b)) {
    const mitteRahmen = rahmen[rahmenIndex];
    for (const seite of ['links', 'rechts']) {
      const traegerUnterkanteY = dachY - settings.traegerHoeheM * 0.5;
      const mitteKopf = seite === 'links' ? mitteRahmen.linksKopf : mitteRahmen.rechtsKopf;
      const pfostenM = seite === 'links' ? mitteRahmen.linksPfostenM : mitteRahmen.rechtsPfostenM;
      const baueKopfband = (id, anschlussXZ, feld, glyph) => {
        const provisorisch = { ...anschlussXZ, y: traegerUnterkanteY };
        const dx = provisorisch.x - mitteKopf.x, dz = provisorisch.z - mitteKopf.z;
        const horizontalLaenge = Math.hypot(dx, dz) || 1;
        const horizontalRichtung = { x: dx / horizontalLaenge, y: 0, z: dz / horizontalLaenge };
        const schaftXZ = verschiebe(mitteKopf, horizontalRichtung, pfostenM * 0.5, traegerUnterkanteY);
        const freierLaufM = Math.hypot(provisorisch.x - schaftXZ.x, provisorisch.z - schaftXZ.z);
        // Below this span the two cut planes would cross inside the brace.
        if (freierLaufM < settings.strebeM * 1.6) return;
        const drop = clamp(freierLaufM, 0.46, 0.54);
        const schaftPosition = { ...schaftXZ, y: traegerUnterkanteY - drop };
        const schaft = setzeKnoten(`${id}-schaft`, schaftPosition, 'fachwerkanschluss', { rahmen: rahmenIndex, seite });
        const vorLaenge = distanz(schaft, provisorisch);
        const staerke = clamp(vorLaenge / 18, settings.strebeM, 0.19);
        const oben = setzeKnoten(`${id}-oben`, provisorisch, 'fachwerkanschluss', { rahmen: rahmenIndex, seite });
        setzeMitglied(id, 'strebe', 'strebe', schaft, oben, staerke, staerke, {
          feld, rahmen: rahmenIndex, seite, glyph, anschluss: 'kopfband-mit-zwei-stirnschnitten',
          schnittVon: ebene(schaft, horizontalRichtung), schnittBis: ebene(oben, { x: 0, y: 1, z: 0 })
        });
      };
      if (rahmenIndex > 0) {
        const nachbarKopf = seite === 'links' ? rahmen[rahmenIndex - 1].linksKopf : rahmen[rahmenIndex - 1].rechtsKopf;
        const feldLaenge = distanz(mitteKopf, nachbarKopf), reichweite = Math.min(0.62, feldLaenge * 0.32);
        const anschluss = lerpPunkt(mitteKopf, nachbarKopf, reichweite / feldLaenge);
        baueKopfband(`fw-r${rahmenIndex}-${seite}-links`, anschluss, rahmenIndex - 1, '\\');
      }
      if (rahmenIndex < jochAnzahl) {
        const nachbarKopf = seite === 'links' ? rahmen[rahmenIndex + 1].linksKopf : rahmen[rahmenIndex + 1].rechtsKopf;
        const feldLaenge = distanz(mitteKopf, nachbarKopf), reichweite = Math.min(0.62, feldLaenge * 0.32);
        const anschluss = lerpPunkt(mitteKopf, nachbarKopf, reichweite / feldLaenge);
        baueKopfband(`fw-r${rahmenIndex}-${seite}-rechts`, anschluss, rahmenIndex, '/');
      }
    }
  }

  const mauerSeiten = new Set(seiten(settings.mauerSeite));
  const levels = new Map();
  // One level head per bay. Use actual terrain samples between posts too:
  // a shallow hollow under a wall must not expose the bottom course.
  for (const seite of new Set([...mauerSeiten, ...seiten(settings.spalierSeite)])) {
    for (let feld = 0; feld < jochAnzahl; feld++) {
      const a = rahmen[feld], b = rahmen[feld + 1];
      const from = seite === 'links' ? a.linksFuss : a.rechtsFuss;
      const to = seite === 'links' ? b.linksFuss : b.rechtsFuss;
      const length = Math.hypot(to.x - from.x, to.z - from.z);
      if (length < settings.pfostenM * 2) throw new RangeError('Bay too narrow. Widen the curve or lengthen the path.');
      const count = Math.ceil(length / 0.20);
      const samples = Array.from({ length: count + 1 }, (_, i) => {
        const p = lerpPunkt(from, to, i / count);
        return heightAt(p.x, p.z);
      });
      const course = settings.mauerHoeheM / Math.round(settings.mauerHoeheM / 0.145);
      const base = Math.round(Math.max(...samples) / course) * course;
      levels.set(seite + feld, mauerSeiten.has(seite) ? base : Math.max(...samples));
      if (!mauerSeiten.has(seite)) continue;
      const top = base + settings.mauerHoeheM;
      const inset = settings.pfostenM * 0.5 - 0.008;
      const span = length - inset * 2;
      const block = (id, x0, x1, y, height, depth, cap) => {
        const node = (suffix, x) => setzeKnoten(id + suffix,
          { ...lerpPunkt(from, to, (inset + x) / length), y }, 'maueranschluss', { feld, seite });
        setzeMitglied(id, cap ? 'mauerabdeckung' : 'mauer', cap ? 'abdeckung' : 'mauer',
          node('-von', x0), node('-bis', x1), depth, height, { feld, seite });
      };
      const cols = Math.max(1, Math.round(span / 0.48));
      const rows = Math.ceil((top - Math.min(...samples) + 0.04) / course);
      if (rows > 40) throw new RangeError('Plinth crosses a steep drop. Split the path into shorter sections.');
      const foundationRow = Math.round(settings.mauerHoeheM / course) - 1;
      for (let row = 0; row < rows; row++) {
        const half = row % 2 && cols > 1 ? 0.5 : 0;
        // The first above-grade course beds 8 mm into the buried course below.
        // The lower course's crown follows the same seat, so the wall skin
        // meets at one plane instead of overlapping along its outside face.
        const foundationSeatM = 0.008;
        const seatAbove = row === foundationRow ? foundationSeatM : 0;
        const seatBelow = row === foundationRow + 1 ? foundationSeatM : 0;
        for (let col = 0; col < cols + half; col++) {
          const start = Math.max(0, (col - half) * span / cols);
          const end = Math.min(span, (col + 1 - half) * span / cols);
          const relief = 0.006 * Math.sin(row * 71 + col * 37 + feld * 23 + settings.seed);
          block(`mauer-${seite}-${feld}-${row}-${col}`, start, end,
            top - (row + 0.5) * course - seatAbove * 0.5 - seatBelow * 0.5,
            course + seatAbove - seatBelow, settings.mauerTiefeM + relief, false);
        }
      }
      block(`kappe-${seite}-${feld}`, 0, span, top + 0.0375, 0.075, settings.mauerTiefeM + 0.08, true);
    }
  }

  for (const seite of seiten(settings.spalierSeite)) for (let feld = 0; feld < jochAnzahl; feld += 1) {
    const a = rahmen[feld], b = rahmen[feld + 1];
    const y = levels.get(seite + feld);
    const aOriginal = { ...(seite === 'links' ? a.linksFuss : a.rechtsFuss), y };
    const bOriginal = { ...(seite === 'links' ? b.linksFuss : b.rechtsFuss), y };
    const feldLaenge = distanz(aOriginal, bOriginal);
    const feldRichtung = { x: (bOriginal.x - aOriginal.x) / feldLaenge, y: 0, z: (bOriginal.z - aOriginal.z) / feldLaenge };
    const aPfostenM = seite === 'links' ? a.linksPfostenM : a.rechtsPfostenM;
    const bPfostenM = seite === 'links' ? b.linksPfostenM : b.rechtsPfostenM;
    const aProjektion = Math.max(0.35, Math.abs(feldRichtung.x * a.tangente.x + feldRichtung.z * a.tangente.z));
    const bProjektion = Math.max(0.35, Math.abs(feldRichtung.x * b.tangente.x + feldRichtung.z * b.tangente.z));
    const rahmenHoehe = settings.gitterLatteM * 1.45;
    const rahmenStielTiefeM = clamp(feldLaenge / 90, settings.gitterTiefeM, 0.045);
    const rahmenTiefe = rahmenStielTiefeM + 0.008;
    // Das Feld sitzt zwischen den inneren Pfostenflaechen. Die Schnittpunkte werden
    // gegen die lokalen Pfostenrichtungen gerechnet, damit auch eine Kurve nicht nur
    // per Augenmass ueberlappt. In der Tiefe liegt das Spalier buendig an den inneren
    // Pfostenflaechen. So darf es hoch sein, ohne die mittigen Kopfbaender zu schneiden.
    const p0Basis = verschiebe(aOriginal, feldRichtung, (aPfostenM * 0.5 - 0.004) / aProjektion, aOriginal.y);
    const p1Basis = verschiebe(bOriginal, feldRichtung, -(bPfostenM * 0.5 - 0.004) / bProjektion, bOriginal.y);
    const innenA = seite === 'links' ? { x: a.tangente.z, z: -a.tangente.x } : { x: -a.tangente.z, z: a.tangente.x };
    const innenB = seite === 'links' ? { x: b.tangente.z, z: -b.tangente.x } : { x: -b.tangente.z, z: b.tangente.x };
    const rahmenEinzugM = Math.min(0.008, rahmenTiefe * 0.25, Math.min(aPfostenM, bPfostenM) * 0.04);
    const p0 = verschiebe(p0Basis, innenA, Math.max(0, aPfostenM * 0.5 - rahmenTiefe * 0.5 - rahmenEinzugM), p0Basis.y);
    const p1 = verschiebe(p1Basis, innenB, Math.max(0, bPfostenM * 0.5 - rahmenTiefe * 0.5 - rahmenEinzugM), p1Basis.y);
    const span = distanz(p0, p1);
    const kappeHoehe = 0.075;
    const unten = mauerSeiten.has(seite)
      ? settings.mauerHoeheM + kappeHoehe + settings.holzschutzFugeM + rahmenHoehe * 0.5
      : 0.36;
    // Der Regler beschreibt die sichtbare Aussenhoehe des Holzrahmens. Er veraendert
    // weder Pfosten noch Dach. Nur bei zu niedriger Gesamthoehe wird das Spalier an
    // der Laengstraeger-Unterkante mit einer definierten Montagefuge begrenzt.
    const montageFugeObenM = 0.04;
    const traegerUnterkanteY = dachY - settings.traegerHoeheM * 0.5;
    const gewuenschteAchshoehe = settings.spalierHoeheM - rahmenHoehe;
    const maximaleAchshoehe = traegerUnterkanteY - montageFugeObenM - rahmenHoehe * 0.5 - (Math.max(p0.y, p1.y) + unten);
    const hoehe = Math.min(gewuenschteAchshoehe, maximaleAchshoehe);
    if (hoehe < 0.30) continue;
    if (trellis) {
      const postTop = y + unten + hoehe + rahmenHoehe * 0.5 + 0.09;
      for (const frame of [a, b]) frame.linksKopf.y = Math.max(frame.linksKopf.y, postTop);
    }
    const untenVon = setzeKnoten(`gitterrahmen-${seite}-${feld}-unten-von`, { ...p0, y: p0.y + unten }, 'gitteranschluss', { feld, seite });
    const untenBis = setzeKnoten(`gitterrahmen-${seite}-${feld}-unten-bis`, { ...p1, y: p1.y + unten }, 'gitteranschluss', { feld, seite });
    const obenVon = setzeKnoten(`gitterrahmen-${seite}-${feld}-oben-von`, { ...p0, y: p0.y + unten + hoehe }, 'gitteranschluss', { feld, seite });
    const obenBis = setzeKnoten(`gitterrahmen-${seite}-${feld}-oben-bis`, { ...p1, y: p1.y + unten + hoehe }, 'gitteranschluss', { feld, seite });
    const pfostenSchnittA = ebene(p0, { x: a.tangente.x, y: 0, z: a.tangente.z });
    const pfostenSchnittB = ebene(p1, { x: b.tangente.x, y: 0, z: b.tangente.z });
    const spalierMeta = { spalierHoeheSollM: settings.spalierHoeheM, spalierHoeheIstM: hoehe + rahmenHoehe, montageFugeObenM };
    setzeMitglied(`gitterrahmen-${seite}-${feld}-unten`, 'gitterrahmen', 'latte', untenVon, untenBis, rahmenTiefe, rahmenHoehe, { feld, seite, ...spalierMeta, schnittVon: pfostenSchnittA, schnittBis: pfostenSchnittB, anschluss: 'zwischen-pfosten-mit-stirnschnitt' });
    setzeMitglied(`gitterrahmen-${seite}-${feld}-oben`, 'gitterrahmen', 'latte', obenVon, obenBis, rahmenTiefe, rahmenHoehe, { feld, seite, ...spalierMeta, schnittVon: pfostenSchnittA, schnittBis: pfostenSchnittB, anschluss: 'zwischen-pfosten-mit-stirnschnitt' });
    // Die Stiele stehen zwischen den beiden durchlaufenden Riegeln. So entstehen an
    // den Ecken weder Stufen noch vierfach ineinandergeschobene Quader.
    const linksUnten = setzeKnoten(`gitterrahmen-${seite}-${feld}-links-unten`, { ...lerpPunkt(p0, p1, rahmenHoehe * 0.5 / span), y: p0.y + unten + rahmenHoehe * 0.5 }, 'gitteranschluss', { feld, seite });
    const linksOben = setzeKnoten(`gitterrahmen-${seite}-${feld}-links-oben`, { ...lerpPunkt(p0, p1, rahmenHoehe * 0.5 / span), y: p0.y + unten + hoehe - rahmenHoehe * 0.5 }, 'gitteranschluss', { feld, seite });
    const rechtsUnten = setzeKnoten(`gitterrahmen-${seite}-${feld}-rechts-unten`, { ...lerpPunkt(p0, p1, 1 - rahmenHoehe * 0.5 / span), y: p1.y + unten + rahmenHoehe * 0.5 }, 'gitteranschluss', { feld, seite });
    const rechtsOben = setzeKnoten(`gitterrahmen-${seite}-${feld}-rechts-oben`, { ...lerpPunkt(p0, p1, 1 - rahmenHoehe * 0.5 / span), y: p1.y + unten + hoehe - rahmenHoehe * 0.5 }, 'gitteranschluss', { feld, seite });
    setzeMitglied(`gitterrahmen-${seite}-${feld}-links`, 'gitterrahmen', 'latte', linksUnten, linksOben, rahmenHoehe, rahmenStielTiefeM, { feld, seite, querAchse: feldRichtung, anschluss: 'stiel-zwischen-riegeln-mit-ruecksprung' });
    setzeMitglied(`gitterrahmen-${seite}-${feld}-rechts`, 'gitterrahmen', 'latte', rechtsUnten, rechtsOben, rahmenHoehe, rahmenStielTiefeM, { feld, seite, querAchse: feldRichtung, anschluss: 'stiel-zwischen-riegeln-mit-ruecksprung' });

    const innenX = rahmenHoehe, innenY = rahmenHoehe * 0.5;
    const innenSpan = Math.max(0.2, span - innenX * 2), innenHoehe = Math.max(0.2, hoehe - innenY * 2);
    const schichtTiefe = Math.min(settings.gitterTiefeM * 0.62, rahmenStielTiefeM * 0.48);
    const gitterEinbindungM = Math.min(0.01, settings.gitterLatteM * 0.16, rahmenHoehe * 0.14);
    const schnittFuer = (segment, ende, knotenPunkt) => {
      const x = ende === 'von' ? segment.x0 : segment.x1;
      const y = ende === 'von' ? segment.y0 : segment.y1;
      if (Math.abs(x) < 1e-5 || Math.abs(x - innenSpan) < 1e-5) return ebene(knotenPunkt, feldRichtung);
      if (Math.abs(y) < 1e-5 || Math.abs(y - innenHoehe) < 1e-5) return ebene(knotenPunkt, { x: 0, y: 1, z: 0 });
      throw new Error(`Lattice segment ${seite}/${feld} misses the frame.`);
    };
    for (const [index, segment] of gitterSegmente(innenSpan, innenHoehe, settings.gitterRasterM).entries()) {
      const endpunkt = (x, y) => {
        if (Math.abs(x) < 1e-5) return { x: x - gitterEinbindungM, y };
        if (Math.abs(x - innenSpan) < 1e-5) return { x: x + gitterEinbindungM, y };
        if (Math.abs(y) < 1e-5) return { x, y: y - gitterEinbindungM };
        if (Math.abs(y - innenHoehe) < 1e-5) return { x, y: y + gitterEinbindungM };
        throw new Error(`Lattice segment ${seite}/${feld} misses the frame.`);
      };
      const start = endpunkt(segment.x0, segment.y0), end = endpunkt(segment.x1, segment.y1);
      const vonBasis = lerpPunkt(p0, p1, (innenX + start.x) / span), bisBasis = lerpPunkt(p0, p1, (innenX + end.x) / span);
      const von = setzeKnoten(`gitter-${seite}-${feld}-${index}-von`, { ...vonBasis, y: vonBasis.y + unten + innenY + start.y }, 'gitteranschluss', { feld, seite });
      const bis = setzeKnoten(`gitter-${seite}-${feld}-${index}-bis`, { ...bisBasis, y: bisBasis.y + unten + innenY + end.y }, 'gitteranschluss', { feld, seite });
      const richtung = segment.y1 > segment.y0 ? 1 : -1;
      setzeMitglied(`gitter-${seite}-${feld}-${index}`, 'rankgitter', 'latte', von, bis, schichtTiefe, settings.gitterLatteM, {
        feld, seite, winkel: richtung > 0 ? 45 : -45, schicht: richtung > 0 ? 'vorn' : 'hinten',
        querVersatz: richtung * schichtTiefe * 0.5,
        schnittVon: schnittFuer(segment, 'von', von), schnittBis: schnittFuer(segment, 'bis', bis),
        anschluss: 'zweilagiges-rankgitter-mit-rahmenschnitt'
      });
    }
  }

  const plan = { version: PERGOLA_PLAN_VERSION, kind: trellis ? 'trellis' : 'pergola-fachwerk', closed, settings,
    // Public paths use left = -Z when walking in the +X direction.
    supportAxes: trellis ? [] : rahmen.map(r => ({ station: r.station,
      left: punkt({ ...r.rechtsXZ, y:r.rechtsY }), right: punkt({ ...r.linksXZ, y:r.linksY }) })),
    clearWidthM: trellis ? 0 : settings.supportWidthM - (settings.stonePiers ? Math.max(settings.pfostenM + 0.16, 0.34) + 0.10 // the cap of a pier
      : Math.max(...rahmen.map(r => (r.linksPfostenM + r.rechtsPfostenM) / 2))),
    eavesWidthM: trellis ? 0 : settings.breiteM + 2 * settings.dachUeberstandM,
    laufmeter: Number(tabelle.gesamt.toFixed(4)), jochAnzahl, knoten, mitglieder,
    ...(stoffbahnen.length ? { stoffbahnen, stoffschlaufen } : {}) };
  plan.diagnose = pruefePergolaPlan(plan); plan.kostenGrenzen = pergolaKostenGrenzen(plan); return plan;
}

export function pruefePergolaPlan(plan) {
  const knoten = new Map((plan?.knoten || []).map(eintrag => [eintrag.id, eintrag]));
  const fehler = [], schluessel = new Set(), verwendung = new Map(), nachRolle = {};
  let maxSchlankheit = 0, holz = 0, gitterlatten = 0, mauerteile = 0;
  for (const mitglied of plan?.mitglieder || []) {
    const von = knoten.get(mitglied.von), bis = knoten.get(mitglied.bis);
    if (!von || !bis) { fehler.push(`${mitglied.id}: missing joint`); continue; }
    const laenge = distanz(von, bis);
    if (!(laenge > 0.08)) fehler.push(`${mitglied.id}: degenerate length ${laenge.toFixed(3)} m`);
    const staerke = Math.min(finite(mitglied.breite, 0), finite(mitglied.hoehe, 0));
    const minimum = mitglied.rolle === 'rankgitter' ? 0.012 : mitglied.rolle === 'holznagel' ? 0.018 : mitglied.rolle === 'gitterrahmen' ? 0.02 : mitglied.rolle === 'mauerabdeckung' ? 0.06 : mitglied.rolle === 'dachlamelle' ? 0.055 : 0.08;
    if (staerke < minimum || staerke > 1.2) fehler.push(`${mitglied.id}: invalid section ${staerke.toFixed(3)} m`);
    const key = `${mitglied.art}:${[mitglied.von, mitglied.bis].sort().join('|')}`;
    if (schluessel.has(key)) fehler.push(`${mitglied.id}: duplicate member`); schluessel.add(key);
    verwendung.set(von.id, (verwendung.get(von.id) || 0) + 1); verwendung.set(bis.id, (verwendung.get(bis.id) || 0) + 1);
    nachRolle[mitglied.rolle] = (nachRolle[mitglied.rolle] || 0) + 1;
    if (istHolz(mitglied.rolle)) {
      holz += 1; if (mitglied.rolle === 'rankgitter' || mitglied.rolle === 'gitterrahmen') gitterlatten += 1;
      const tragendeStaerke = mitglied.rolle === 'rankgitter' ? Math.max(mitglied.breite, mitglied.hoehe) : staerke;
      const schlankheit = laenge / Math.max(tragendeStaerke, EPSILON); maxSchlankheit = Math.max(maxSchlankheit, schlankheit);
      // Gitterlatten werden an jeder Kreuzung gegenseitig gehalten; ihre wirksame
      // freie Laenge ist das Raster, nicht die volle, durchlaufende Diagonale.
      const grenze = mitglied.rolle === 'rankgitter' || mitglied.rolle === 'gitterrahmen' ? 110 : mitglied.rolle === 'dachlamelle' ? 60 : mitglied.rolle === 'laengstraeger' ? 24 : mitglied.rolle === 'querbalken' ? 28 : mitglied.rolle === 'strebe' ? 24 : 22;
      if (schlankheit > grenze + 0.01) fehler.push(`${mitglied.id}: slenderness ratio ${schlankheit.toFixed(1)} > ${grenze}`);
    } else mauerteile += 1;
  }
  const freieKnoten = [...knoten.keys()].filter(id => !verwendung.has(id));
  if (freieKnoten.length) fehler.push(`unused joints: ${freieKnoten.join(', ')}`);
  const fundamente = (plan?.knoten || []).filter(eintrag => eintrag.rolle === 'fundament').length;
  const expectedFootings = (plan.jochAnzahl + (plan.closed ? 0 : 1)) * (plan.kind === 'trellis' ? 1 : 2);
  if (fundamente !== expectedFootings) fehler.push(`footing count ${fundamente}, expected ${expectedFootings}`);
  if ((plan?.mitglieder || []).some(eintrag => eintrag.rolle === 'rankdraht')) fehler.push('wire is unsupported in timber lattice');
  const dachlamellen = nachRolle.dachlamelle || 0;
  if (plan.kind !== 'trellis' && dachlamellen < 2) fehler.push('missing roof slats');
  const diagnose = { ok: fehler.length === 0, fehler, knoten: knoten.size, mitglieder: plan?.mitglieder?.length || 0, holz, gitterlatten, mauerteile, fundamente, dachlamellen, nachRolle, maxSchlankheit: Number(maxSchlankheit.toFixed(1)) };
  if (fehler.length) throw new Error(`Invalid frame. Check bay size and terrain grade. ${fehler.join('; ')}`);
  return diagnose;
}
