// Kompiliert einen geprueften Pergolaplan in Holz, Stein und Stoff. Die Grammatik bleibt in pergola-planer.js; hier werden
// ausschliesslich Bauteilachsen in die gemeinsamen Holzprimitive uebersetzt.

import { ausgeklinkterBalken, balken, pfostenMitZapfen, rundstab, stiel, strebe, verschmelze, zapfenBalken } from './holzbau.js';
import { setzeHolzUv, setzeWeltUv } from './uv-weltmass.js';
import { pruefePergolaPlan } from './pergola-planer.js';

const FINAL_FARBEN = Object.freeze({
  pfosten: '#765237',
  querbalken: '#8c6744',
  laengstraeger: '#805b3c',
  dachlamelle: '#a47b52',
  strebe: '#68452f',
  rankgitter: '#936b45',
  gitterrahmen: '#7f593a',
  holznagel: '#3d2719',
  mauer: '#b3aa93',
  mauerabdeckung: '#d1c8b4',
  steinpfeiler: '#827c70',
  pfeilerabdeckung: '#c4bcae'
});

const ROLLEN_FARBEN = Object.freeze({
  pfosten: '#14b8a6',
  querbalken: '#f59e0b',
  laengstraeger: '#2563eb',
  dachlamelle: '#eab308',
  strebe: '#ef4444',
  rankgitter: '#a855f7',
  gitterrahmen: '#7c3aed',
  holznagel: '#111827',
  mauer: '#94a3b8',
  mauerabdeckung: '#e2e8f0',
  steinpfeiler: '#64748b',
  pfeilerabdeckung: '#cbd5e1'
});

const FABRIK_FARBEN = Object.freeze({
  terracotta: '#a94e31', sand: '#c6b28f', ivory: '#e7dfc9', sage: '#89977d'
});

function hash01(seed) {
  const wert = Math.sin(seed * 12.9898 + 78.233) * 43758.5453123;
  return wert - Math.floor(wert);
}

function faerbe(THREE, geometry, rolle, seed, rollenfarben) {
  const stoff = rolle === 'stoffbahn' || rolle === 'stoffschlaufe';
  const basis = new THREE.Color(stoff
    ? rolle === 'stoffschlaufe' ? '#6d4939' : FABRIK_FARBEN[geometry.userData.fabricColor] || FABRIK_FARBEN.terracotta
    : (rollenfarben ? ROLLEN_FARBEN : FINAL_FARBEN)[rolle] || '#8b6847');
  const variation = stoff ? rolle === 'stoffschlaufe' ? 1 : 0.94 + hash01(seed) * 0.08
    : rollenfarben || rolle === 'mauerabdeckung' || rolle === 'pfeilerabdeckung' ? 1 :
      rolle === 'mauer' || rolle === 'steinpfeiler' ? 0.81 + hash01(seed) * 0.32 : 0.92 + hash01(seed) * 0.14;
  const farbe = basis.multiplyScalar(variation);
  const anzahl = geometry.attributes.position.count;
  const farben = new Float32Array(anzahl * 3);
  for (let index = 0; index < anzahl; index += 1) {
    farben[index * 3] = farbe.r;
    farben[index * 3 + 1] = farbe.g;
    farben[index * 3 + 2] = farbe.b;
  }
  geometry.setAttribute('color', new THREE.BufferAttribute(farben, 3));
  return geometry;
}

function dreiecke(geometry) {
  if (!geometry) return 0;
  return (geometry.index ? geometry.index.count : geometry.attributes.position.count) / 3;
}

function clothPanelGeometry(THREE, panel) {
  const { entlangSegmente: uCount, querSegmente: vCount } = panel;
  const positions = [], uvs = [], indices = [];
  const lerpPoint = (a, b, t) => ({ x: a.x + (b.x - a.x) * t, y: a.y + (b.y - a.y) * t, z: a.z + (b.z - a.z) * t });
  for (let i = 0; i <= uCount; i++) {
    const u = i / uCount;
    const left = lerpPoint(panel.von.left, panel.bis.left, u);
    const right = lerpPoint(panel.von.right, panel.bis.right, u);
    const sag = Math.sin(Math.PI * u) * panel.sagM;
    for (let j = 0; j <= vCount; j++) {
      const v = j / vCount;
      const point = lerpPoint(left, right, v);
      const fold = .012 * Math.sin(Math.PI * u) ** 2 * Math.sin(Math.PI * panel.folds * v);
      positions.push(point.x, point.y - sag - fold, point.z);
      uvs.push(u * Math.hypot(panel.bis.left.x - panel.von.left.x, panel.bis.left.z - panel.von.left.z),
        v * Math.hypot(panel.von.right.x - panel.von.left.x, panel.von.right.z - panel.von.left.z));
    }
  }
  for (let i = 0; i < uCount; i++) for (let j = 0; j < vCount; j++) {
    const a = i * (vCount + 1) + j, b = a + 1, d = (i + 1) * (vCount + 1) + j, c = d + 1;
    // Across × along faces upward, so the double-sided cloth has a clear outside normal.
    indices.push(a, b, c, a, c, d);
  }
  const geometry = new THREE.BufferGeometry();
  geometry.setAttribute('position', new THREE.Float32BufferAttribute(positions, 3));
  geometry.setAttribute('uv', new THREE.Float32BufferAttribute(uvs, 2));
  geometry.setIndex(indices);
  geometry.computeVertexNormals();
  geometry.computeBoundingBox();
  geometry.computeBoundingSphere();
  geometry.userData.fabricColor = panel.fabricColor;
  return geometry;
}

function clothLoopGeometry(THREE, loop) {
  const drop = loop.mountPoint.y - loop.position.y;
  const geometry = new THREE.TorusGeometry(.024, .004, 6, 10);
  const height = .028 * Math.cos(Math.PI / 10);
  geometry.scale(1,(drop+.002)/(2*height),1);
  const direction = new THREE.Vector3(loop.direction.x, loop.direction.y, loop.direction.z).normalize();
  const rotation = new THREE.Quaternion().setFromUnitVectors(new THREE.Vector3(0, 0, 1), direction);
  geometry.applyMatrix4(new THREE.Matrix4().compose(
    new THREE.Vector3(loop.position.x, loop.position.y+drop/2, loop.position.z), rotation, new THREE.Vector3(1, 1, 1)));
  geometry.computeBoundingBox();
  geometry.computeBoundingSphere();
  geometry.userData.fabricColor = loop.fabricColor;
  return geometry;
}

export function kompilierePergola(THREE, plan, { rollenfarben = false } = {}) {
  if (!THREE?.BufferGeometry) throw new Error('Pergola compiler requires Three.js.');
  pruefePergolaPlan(plan);
  const knoten = new Map(plan.knoten.map(eintrag => [eintrag.id, eintrag]));
  const holzGeometrien = [];
  const mauerGeometrien = [];
  const bauteile = [];
  const offsets = new Map([[holzGeometrien, 0], [mauerGeometrien, 0]]);

  for (let index = 0; index < plan.mitglieder.length; index += 1) {
    const mitglied = plan.mitglieder[index];
    const beam = mitglied.rolle === 'laengstraeger';
    const von = beam ? mitglied.schnittVon.punkt : knoten.get(mitglied.von);
    const bis = beam ? mitglied.schnittBis.punkt : knoten.get(mitglied.bis);
    let gebaut = null;
    if (mitglied.rolle === 'pfosten') {
      gebaut = mitglied.zapfen ? pfostenMitZapfen(THREE, {
        fuss: von, kopf: bis, staerke: mitglied.breite, tiefe: mitglied.hoehe,
        gierung: mitglied.gierung || 0, zapfenHoehe: mitglied.zapfen.hoeheM,
        zapfenBreite: mitglied.zapfen.breiteM, zapfenTiefe: mitglied.zapfen.tiefeM, art: 'pfosten'
      }) : stiel(THREE, {
        fuss: von, kopf: bis, staerke: mitglied.breite, tiefe: mitglied.hoehe,
        gierung: mitglied.gierung || 0, art: 'pfosten'
      });
    } else if (mitglied.rolle === 'querbalken' && mitglied.zapfen) {
      gebaut = zapfenBalken(THREE, {
        von, bis, breite: mitglied.breite, hoehe: mitglied.hoehe,
        zapfenLaenge: mitglied.zapfen.laengeM, zapfenBreite: mitglied.zapfen.breiteM,
        zapfenHoehe: mitglied.zapfen.hoeheM, zapfenHochVersatz: mitglied.zapfen.hochVersatzM,
        art: mitglied.art
      });
    } else if (mitglied.rolle === 'holznagel') {
      gebaut = rundstab(THREE, { von, bis, durchmesser: mitglied.breite, art: mitglied.art });
    } else if (mitglied.rolle === 'strebe') {
      gebaut = strebe(THREE, {
        von, bis, staerke: mitglied.breite, art: 'strebe',
        schnittVon: mitglied.schnittVon, schnittBis: mitglied.schnittBis
      });
    } else if (mitglied.rolle === 'dachlamelle' && mitglied.ausklinkungen?.length) {
      gebaut = ausgeklinkterBalken(THREE, {
        von,
        bis,
        breite: mitglied.breite,
        hoehe: mitglied.hoehe,
        ausklinkungen: mitglied.ausklinkungen,
        art: mitglied.art
      });
    } else {
      gebaut = balken(THREE, {
        von,
        bis,
        breite: mitglied.breite,
        hoehe: mitglied.hoehe,
        schnittVon: mitglied.schnittVon,
        schnittBis: mitglied.schnittBis,
        querVersatz: mitglied.querVersatz || 0,
        querAchse: mitglied.querAchse,
        art: mitglied.art
      });
    }
    if (!gebaut) continue;
    faerbe(THREE, gebaut.geometry, mitglied.rolle, plan.settings.seed + index * 17, rollenfarben);
    const stein = ['mauer', 'mauerabdeckung', 'steinpfeiler', 'pfeilerabdeckung'].includes(mitglied.rolle);
    const ziel = stein ? mauerGeometrien : holzGeometrien;
    if (ziel === holzGeometrien) setzeHolzUv(THREE, gebaut.geometry, von, bis);
    else setzeWeltUv(THREE, gebaut.geometry);
    ziel.push(gebaut.geometry);
    const triangleStart = offsets.get(ziel), triangleCount = dreiecke(gebaut.geometry);
    offsets.set(ziel, triangleStart + triangleCount);
    const steinMeta = ['steinpfeiler', 'pfeilerabdeckung'].includes(mitglied.rolle)
      ? Object.fromEntries(['rahmen', 'seite', 'kurs', 'ankerId', 'anschluss']
        .filter(key => mitglied[key] !== undefined).map(key => [key, mitglied[key]]))
      : {};
    bauteile.push({ ...gebaut.bauteil, ...steinMeta, id: mitglied.id, rolle: mitglied.rolle, triangleStart, triangleCount });
  }

  const stoffGeometrien = [], stoffBauteile = [];
  let stoffOffset = 0;
  for (const [index, panel] of (plan.stoffbahnen ?? []).entries()) {
    const geometry = clothPanelGeometry(THREE, { ...panel, fabricColor: plan.settings.fabricColor });
    faerbe(THREE, geometry, 'stoffbahn', plan.settings.seed + index * 29, rollenfarben);
    setzeWeltUv(THREE, geometry);
    const triangleCount = dreiecke(geometry), bounds = geometry.boundingBox;
    stoffBauteile.push({ id: panel.id, rolle: 'stoffbahn', material: 'fabric', triangleStart: stoffOffset, triangleCount,
      from: panel.von.left, to: panel.bis.right,
      bounds: { min: { x: bounds.min.x, y: bounds.min.y, z: bounds.min.z }, max: { x: bounds.max.x, y: bounds.max.y, z: bounds.max.z } },
      stationStart: panel.stationStart, stationEnd: panel.stationEnd, supportIds: panel.supportIds });
    stoffOffset += triangleCount;
    stoffGeometrien.push(geometry);
  }
  for (const [index, loop] of (plan.stoffschlaufen ?? []).entries()) {
    const geometry = clothLoopGeometry(THREE, { ...loop, fabricColor: plan.settings.fabricColor });
    faerbe(THREE, geometry, 'stoffschlaufe', plan.settings.seed + 5003 + index * 17, rollenfarben);
    setzeWeltUv(THREE, geometry);
    const triangleCount = dreiecke(geometry), bounds = geometry.boundingBox;
    stoffBauteile.push({ id: loop.id, rolle: 'stoffschlaufe', material: 'fabric', triangleStart: stoffOffset, triangleCount,
      from: loop.position, to: loop.mountPoint,
      bounds: { min: { x: bounds.min.x, y: bounds.min.y, z: bounds.min.z }, max: { x: bounds.max.x, y: bounds.max.y, z: bounds.max.z } },
      station: loop.station, side: loop.side, supportId: loop.supportId });
    stoffOffset += triangleCount;
    stoffGeometrien.push(geometry);
  }

  const holzGeometry = holzGeometrien.length ? verschmelze(THREE, holzGeometrien) : null;
  const mauerGeometry = mauerGeometrien.length ? verschmelze(THREE, mauerGeometrien) : null;
  const stoffGeometry = stoffGeometrien.length ? verschmelze(THREE, stoffGeometrien) : null;
  const geometrien = Number(Boolean(holzGeometry)) + Number(Boolean(mauerGeometry)) + Number(Boolean(stoffGeometry));
  const triangleCount = dreiecke(holzGeometry) + dreiecke(mauerGeometry) + dreiecke(stoffGeometry);
  const vertexCount = (holzGeometry?.attributes.position.count || 0) + (mauerGeometry?.attributes.position.count || 0) + (stoffGeometry?.attributes.position.count || 0);
  const grenzen = plan.kostenGrenzen;
  if (geometrien > grenzen.geometrien || triangleCount > grenzen.dreiecke || vertexCount > grenzen.vertices || bauteile.length > grenzen.bauteile) {
    holzGeometry?.dispose?.();
    mauerGeometry?.dispose?.();
    stoffGeometry?.dispose?.();
    throw new Error(`Pergola exceeds budget. ${geometrien}/${grenzen.geometrien} batches, ${triangleCount}/${grenzen.dreiecke} triangles, ${vertexCount}/${grenzen.vertices} vertices, ${bauteile.length}/${grenzen.bauteile} parts`);
  }
  return {
    kind: 'pergola-fachwerk',
    plan,
    holzGeometry,
    mauerGeometry,
    bauteile: [...bauteile, ...stoffBauteile],
    stoffGeometry,
    metrics: Object.freeze({
      geometrien,
      dreiecke: triangleCount,
      vertices: vertexCount,
      bauteile: bauteile.length,
      holzBauteile: bauteile.filter(eintrag => !['mauer', 'mauerabdeckung', 'steinpfeiler', 'pfeilerabdeckung'].includes(eintrag.rolle)).length,
      gitterBauteile: bauteile.filter(eintrag => eintrag.rolle === 'rankgitter' || eintrag.rolle === 'gitterrahmen').length,
      mauerBauteile: bauteile.filter(eintrag => ['mauer', 'mauerabdeckung', 'steinpfeiler', 'pfeilerabdeckung'].includes(eintrag.rolle)).length,
      stoffBauteile: stoffBauteile.length,
      drawCalls: geometrien,
      kostenGrenzen: grenzen
    })
  };
}
