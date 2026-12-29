// A member is placed from two physical endpoints and a local cross section.
// Keep those endpoints alongside its box so a sloping rail can be checked at
// the joint that carries it. See tests/timber.test.js for the bearing checks.

const finite = (wert, ersatz) => (wert != null && Number.isFinite(Number(wert)) ? Number(wert) : ersatz);

// Shorter spans change the number of supports rather than inflating each post.
export const TRAGSTUETZEN_STANDARD_M = 0.24;
export function tragstuetzenStaerke() { return TRAGSTUETZEN_STANDARD_M; }

// Der Bauteil-Datensatz.
//
// `von`/`bis` sind die ACHSE - bei einem Balken die Mittellinie seiner Laenge, bei einem
// Stiel Fuss und Kopf. Die Huellenwerte stehen zusaetzlich dabei, weil grobe Filter
// (welches Bauteil liegt in diesem Bereich?) damit billiger sind.
function bauteilAus(geometry, art, von, bis, breite, hoehe) {
    geometry.computeBoundingBox();
    const box = geometry.boundingBox;
    return {
        art,
        von: { x: von.x, y: von.y, z: von.z },
        bis: { x: bis.x, y: bis.y, z: bis.z },
        laenge: Math.hypot(bis.x - von.x, bis.y - von.y, bis.z - von.z),
        breite,
        hoehe,
        x: (box.min.x + box.max.x) * 0.5,
        z: (box.min.z + box.max.z) * 0.5,
        untenY: box.min.y,
        obenY: box.max.y,
        spanneX: box.max.x - box.min.x,
        spanneZ: box.max.z - box.min.z
    };
}

// Die drei Achsen eines Bauteils, das von `von` nach `bis` laeuft.
//
// `laengs` ist die Richtung des Bauteils, `quer` steht waagerecht dazu, `hoch` ergibt sich
// als Kreuzprodukt. Damit ist die Basis rechtshaendig und orthonormal, ohne dass irgendwo
// ein Winkel vorkommt.
//
// Senkrechte Bauteile brauchen eine Sonderbehandlung: `quer` waere dort das Kreuzprodukt
// mit sich selbst, also null. Fuer sie zeigt `quer` nach Osten - bei einem quadratischen
// Querschnitt ist die Wahl ohnehin beliebig.
function achsenBasis(THREE, von, bis, querHinweis = null) {
    const dx = bis.x - von.x;
    const dy = bis.y - von.y;
    const dz = bis.z - von.z;
    const laenge = Math.hypot(dx, dy, dz);
    if (!(laenge > 1e-9)) return null;
    const laengs = new THREE.Vector3(dx / laenge, dy / laenge, dz / laenge);
    const waagerecht = Math.hypot(dx, dz);
    const hinweisLaenge = querHinweis ? Math.hypot(querHinweis.x || 0, querHinweis.y || 0, querHinweis.z || 0) : 0;
    const quer = waagerecht > 1e-6
        ? new THREE.Vector3(-dz / waagerecht, 0, dx / waagerecht)
        : hinweisLaenge > 1e-6
            ? new THREE.Vector3(querHinweis.x / hinweisLaenge, querHinweis.y / hinweisLaenge, querHinweis.z / hinweisLaenge)
            : new THREE.Vector3(1, 0, 0);
    const hoch = new THREE.Vector3().crossVectors(quer, laengs).normalize();
    return { laengs, quer, hoch, laenge };
}

// Ein BALKEN auf der Sehne zwischen zwei Punkten.
//
//   von, bis     die beiden Enden der Achse
//   breite       Abmessung QUER zur Laufrichtung, waagerecht
//   hoehe        Abmessung senkrecht zur Achse
//   ueberstand   Zugabe an beiden Enden (fuer Stoesse, die sich beruehren sollen)
//   bezug        wo die Achse im Querschnitt liegt:
//                'mitte' (Vorgabe), 'oben' (Achse ist die Oberkante, der Balken haengt
//                darunter) oder 'unten' (Achse ist die Unterkante).
//
// `bezug: 'oben'` ist der Normalfall unter einem Belag: man kennt die Unterseite der
// Bohlen und will den Traeger buendig darunter. Der Versatz laeuft dabei entlang der
// EIGENEN Hochachse des Balkens, nicht entlang der Weltachse - sonst rutscht er am Hang
// seitlich unter dem Belag hervor.
function schnittPunkt(basis, anker, querVersatz, hochVersatz, schnitt) {
    const basisPunkt = {
        x: anker.x + basis.quer.x * querVersatz + basis.hoch.x * hochVersatz,
        y: anker.y + basis.quer.y * querVersatz + basis.hoch.y * hochVersatz,
        z: anker.z + basis.quer.z * querVersatz + basis.hoch.z * hochVersatz
    };
    if (!schnitt?.punkt || !schnitt?.normale) return basisPunkt;
    const normale = schnitt.normale;
    const nenner = normale.x * basis.laengs.x + normale.y * basis.laengs.y + normale.z * basis.laengs.z;
    if (Math.abs(nenner) < 1e-7) return basisPunkt;
    const zaehler = normale.x * (schnitt.punkt.x - basisPunkt.x)
        + normale.y * (schnitt.punkt.y - basisPunkt.y)
        + normale.z * (schnitt.punkt.z - basisPunkt.z);
    const t = zaehler / nenner;
    return {
        x: basisPunkt.x + basis.laengs.x * t,
        y: basisPunkt.y + basis.laengs.y * t,
        z: basisPunkt.z + basis.laengs.z * t
    };
}

function geschnittenerQuader(THREE, basis, von, bis, breite, hoehe, bezug, querVersatz, schnittVon, schnittBis) {
    const hochBezug = bezug === 'oben' ? -hoehe * 0.5 : bezug === 'unten' ? hoehe * 0.5 : 0;
    const ecke = (anker, q, h, schnitt) => schnittPunkt(
        basis, anker, querVersatz + q * breite * 0.5, hochBezug + h * hoehe * 0.5, schnitt
    );
    const s00 = ecke(von, -1, -1, schnittVon), s01 = ecke(von, 1, -1, schnittVon);
    const s11 = ecke(von, 1, 1, schnittVon), s10 = ecke(von, -1, 1, schnittVon);
    const e00 = ecke(bis, -1, -1, schnittBis), e01 = ecke(bis, 1, -1, schnittBis);
    const e11 = ecke(bis, 1, 1, schnittBis), e10 = ecke(bis, -1, 1, schnittBis);
    const positionen = [], uvs = [], indizes = [];
    const flaeche = (a, b, c, d) => {
        const start = positionen.length / 3;
        for (const p of [a, b, c, d]) positionen.push(p.x, p.y, p.z);
        uvs.push(0, 0, 1, 0, 1, 1, 0, 1);
        indizes.push(start, start + 1, start + 2, start, start + 2, start + 3);
    };
    flaeche(s00, s01, s11, s10); // Stirnseite von
    flaeche(e00, e10, e11, e01); // Stirnseite bis
    flaeche(s00, e00, e01, s01); // unten
    flaeche(s10, s11, e11, e10); // oben
    flaeche(s00, s10, e10, e00); // quer -
    flaeche(s01, e01, e11, s11); // quer +
    const geometry = new THREE.BufferGeometry();
    geometry.setAttribute('position', new THREE.Float32BufferAttribute(positionen, 3));
    geometry.setAttribute('uv', new THREE.Float32BufferAttribute(uvs, 2));
    geometry.setIndex(indizes);
    geometry.computeVertexNormals();
    return geometry;
}

export function balken(THREE, { von, bis, breite, hoehe, ueberstand = 0, bezug = 'mitte', art = 'balken', schnittVon = null, schnittBis = null, querVersatz = 0, querAchse = null }) {
    const basis = achsenBasis(THREE, von, bis, querAchse);
    if (!basis) return null;
    const b = Math.max(0.005, finite(breite, 0.08));
    const h = Math.max(0.005, finite(hoehe, 0.08));
    let geometry;
    if (schnittVon || schnittBis || Math.abs(querVersatz) > 1e-9) {
        geometry = geschnittenerQuader(THREE, basis, von, bis, b, h, bezug, querVersatz, schnittVon, schnittBis);
    } else {
        geometry = new THREE.BoxGeometry(basis.laenge + 2 * Math.max(0, ueberstand), h, b);
        geometry.applyMatrix4(new THREE.Matrix4().makeBasis(basis.laengs, basis.hoch, basis.quer));
        const versatz = bezug === 'oben' ? -h * 0.5 : bezug === 'unten' ? h * 0.5 : 0;
        geometry.translate(
            (von.x + bis.x) * 0.5 + basis.hoch.x * versatz + basis.quer.x * querVersatz,
            (von.y + bis.y) * 0.5 + basis.hoch.y * versatz + basis.quer.y * querVersatz,
            (von.z + bis.z) * 0.5 + basis.hoch.z * versatz + basis.quer.z * querVersatz
        );
    }
    return { geometry, bauteil: bauteilAus(geometry, art, von, bis, b, h) };
}

// Ein Balken mit rechteckigen Sitz-Ausklinkungen von unten. Die Oberkante bleibt
// durchgehend; nur in den angegebenen Laengsintervallen wird die Unterseite um
// `tiefeM` angehoben. So kann ein Sparren formschluessig ueber Pfetten greifen,
// statt lediglich als unverbundener Quader daraufzuliegen.
export function ausgeklinkterBalken(THREE, { von, bis, breite, hoehe, ausklinkungen = [], art = 'balken' }) {
    const basis = achsenBasis(THREE, von, bis);
    if (!basis) return null;
    const b = Math.max(0.005, finite(breite, 0.08));
    const h = Math.max(0.005, finite(hoehe, 0.08));
    const ausschnitte = ausklinkungen.map(eintrag => ({
        vonM: Math.max(0, Math.min(basis.laenge, finite(eintrag.vonM, 0))),
        bisM: Math.max(0, Math.min(basis.laenge, finite(eintrag.bisM, 0))),
        tiefeM: Math.max(0, Math.min(h * 0.45, finite(eintrag.tiefeM, 0)))
    })).filter(eintrag => eintrag.bisM - eintrag.vonM > 1e-5 && eintrag.tiefeM > 1e-5);
    const schnitte = [...new Set([0, basis.laenge, ...ausschnitte.flatMap(eintrag => [eintrag.vonM, eintrag.bisM])])].sort((a, b2) => a - b2);
    // Extrude the notched side profile as one continuous solid. Individual
    // touching boxes would leave two hidden end caps at each seat boundary.
    const outline = [];
    let previousDepth = -1;
    const corner = (x, y) => outline.push(new THREE.Vector2(x, y));
    for (let i = 0; i < schnitte.length - 1; i++) {
        const start = schnitte[i], end = schnitte[i + 1], mid = (start + end) / 2;
        const depth = ausschnitte.find(cut => mid > cut.vonM && mid < cut.bisM)?.tiefeM ?? 0;
        if (depth === previousDepth) continue;
        if (i) corner(start, previousDepth - h / 2);
        corner(start, depth - h / 2);
        previousDepth = depth;
    }
    corner(basis.laenge, previousDepth - h / 2);
    corner(basis.laenge, h / 2);
    corner(0, h / 2);
    const n = outline.length, positions = [], indices = [];
    function vertex(p, side) {
        const v = new THREE.Vector3().copy(von)
            .addScaledVector(basis.laengs, p.x)
            .addScaledVector(basis.hoch, p.y)
            .addScaledVector(basis.quer, side * b / 2);
        positions.push(v.x, v.y, v.z);
    }
    for (const side of [-1, 1]) for (const p of outline) vertex(p, side);
    for (const [i, j, k] of THREE.ShapeUtils.triangulateShape(outline, [])) {
        indices.push(i, k, j, n + i, n + j, n + k);
    }
    for (let i = 0; i < n; i++) {
        const p = outline[i], q = outline[(i + 1) % n], v = positions.length / 3;
        vertex(p, -1); vertex(q, -1); vertex(q, 1); vertex(p, 1);
        indices.push(v, v+1, v+2, v, v+2, v+3);
    }
    const geometry = new THREE.BufferGeometry();
    geometry.setAttribute('position', new THREE.Float32BufferAttribute(positions, 3));
    geometry.setIndex(indices);
    geometry.computeVertexNormals();
    return { geometry, bauteil: bauteilAus(geometry, art, von, bis, b, h) };
}

// Ein STIEL: senkrecht von Fuss zu Kopf.
//
// Bewusst eine eigene Funktion und nicht `balken` mit senkrechter Achse: ein Stiel hat
// einen quadratischen Querschnitt und eine Gierung, die aus dem Wegverlauf kommt, nicht
// aus seiner eigenen Achse. `gierung` ist der EINZIGE Winkel in diesem Modul - er dreht
// den Querschnitt um die Hochachse und kann deshalb nichts kippen.
export function stiel(THREE, { fuss, kopf, staerke, tiefe = null, gierung = 0, art = 'stiel' }) {
    const untenY = Math.min(fuss.y, kopf.y);
    const obenY = Math.max(fuss.y, kopf.y);
    const laenge = obenY - untenY;
    if (!(laenge > 1e-6)) return null;
    const s = Math.max(0.005, finite(staerke, 0.08));
    const t = Math.max(0.005, finite(tiefe, s));
    const geometry = new THREE.BoxGeometry(s, laenge, t);
    geometry.rotateY(gierung);
    geometry.translate(fuss.x, untenY + laenge * 0.5, fuss.z);
    return {
        geometry,
        bauteil: bauteilAus(geometry, art, { x: fuss.x, y: untenY, z: fuss.z }, { x: fuss.x, y: obenY, z: fuss.z }, s, laenge)
    };
}

// Ein Pfostenkopf mit sichtbarer Schulter und einem reduzierten, in den
// Laengstraeger reichenden Zapfen. Hauptschaft und Zapfen bleiben ein semantisches
// Bauteil, werden aber aus zwei hartkantigen Quadern kompiliert.
export function pfostenMitZapfen(THREE, {
    fuss, kopf, staerke, tiefe = null, gierung = 0,
    zapfenHoehe, zapfenBreite, zapfenTiefe = null, art = 'pfosten'
}) {
    const hauptteil = stiel(THREE, { fuss, kopf, staerke, tiefe, gierung, art });
    if (!hauptteil) return null;
    const hoehe = Math.max(0.02, finite(zapfenHoehe, 0.10));
    const breite = Math.max(0.02, Math.min(finite(zapfenBreite, 0.09), finite(staerke, 0.20) * 0.72));
    const zTiefe = Math.max(0.02, Math.min(finite(zapfenTiefe, breite), finite(tiefe, staerke) * 0.72));
    const zapfenFuss = { x: kopf.x, y: kopf.y - Math.min(0.008, hoehe * 0.08), z: kopf.z };
    const zapfenKopf = { x: kopf.x, y: kopf.y + hoehe, z: kopf.z };
    const zapfen = stiel(THREE, { fuss: zapfenFuss, kopf: zapfenKopf, staerke: breite, tiefe: zTiefe, gierung, art: 'zapfen' });
    if (!zapfen) return hauptteil;
    // House the tenon's lower end inside the shoulder stock. The seat height
    // remains unchanged, and the tenon cap no longer lies on the beam underside.
    const geometry = verschmelze(THREE, [hauptteil.geometry, zapfen.geometry]);
    const bauteil = bauteilAus(geometry, art, fuss, zapfenKopf, Math.max(staerke, finite(tiefe, staerke)), zapfenKopf.y - fuss.y);
    bauteil.schulterY = kopf.y;
    bauteil.zapfen = { hoehe, breite, tiefe: zTiefe };
    return { geometry, bauteil };
}

// Ein Riegel mit echten, reduzierten Endzapfen. Die angegebene Achse beschreibt
// die beiden Schultern; die Zapfen verlaengern sie beidseitig in die Auflager.
export function zapfenBalken(THREE, {
    von, bis, breite, hoehe, zapfenLaenge, zapfenBreite, zapfenHoehe,
    zapfenHochVersatz = 0, art = 'balken'
}) {
    const basis = achsenBasis(THREE, von, bis);
    if (!basis) return null;
    const laenge = Math.max(0.02, finite(zapfenLaenge, 0.055));
    const zBreite = Math.max(0.02, Math.min(finite(zapfenBreite, breite * 0.52), breite * 0.72));
    const zHoehe = Math.max(0.02, Math.min(finite(zapfenHoehe, hoehe * 0.48), hoehe * 0.68));
    const entlang = (anker, vorzeichen) => ({
        x: anker.x + basis.laengs.x * laenge * vorzeichen,
        y: anker.y + basis.laengs.y * laenge * vorzeichen,
        z: anker.z + basis.laengs.z * laenge * vorzeichen
    });
    const aussenVon = entlang(von, -1), aussenBis = entlang(bis, 1);
    const versatz = finite(zapfenHochVersatz, 0);
    const verschoben = punktWert => ({
        x: punktWert.x + basis.hoch.x * versatz,
        y: punktWert.y + basis.hoch.y * versatz,
        z: punktWert.z + basis.hoch.z * versatz
    });
    const teile = [
        balken(THREE, { von, bis, breite, hoehe, art }),
        balken(THREE, { von: verschoben(aussenVon), bis: verschoben(von), breite: zBreite, hoehe: zHoehe, art: 'zapfen' }),
        balken(THREE, { von: verschoben(bis), bis: verschoben(aussenBis), breite: zBreite, hoehe: zHoehe, art: 'zapfen' })
    ].filter(Boolean);
    const geometry = verschmelze(THREE, teile.map(teil => teil.geometry));
    const bauteil = bauteilAus(geometry, art, aussenVon, aussenBis, breite, hoehe);
    bauteil.schultern = { von: { ...von }, bis: { ...bis } };
    bauteil.zapfen = { laenge, breite: zBreite, hoehe: zHoehe, hochVersatz: versatz };
    return { geometry, bauteil };
}

// Ein runder Holznagel zwischen zwei Achspunkten. Zehn Seiten reichen fuer
// 24-30-mm-Nagel im Modell und halten die Anschlussdetails im gemeinsamen Holz-Batch.
export function rundstab(THREE, { von, bis, durchmesser = 0.028, segmente = 10, art = 'holznagel' }) {
    const basis = achsenBasis(THREE, von, bis);
    if (!basis) return null;
    const d = Math.max(0.008, finite(durchmesser, 0.028));
    const radial = Math.max(6, Math.round(finite(segmente, 10)));
    const geometry = new THREE.CylinderGeometry(d * 0.5, d * 0.5, basis.laenge, radial, 1, false);
    geometry.applyMatrix4(new THREE.Matrix4().makeBasis(basis.quer, basis.laengs, basis.hoch));
    geometry.translate((von.x + bis.x) * 0.5, (von.y + bis.y) * 0.5, (von.z + bis.z) * 0.5);
    return { geometry, bauteil: bauteilAus(geometry, art, von, bis, d, d) };
}

// Ein massiver, leicht ausgestellter PFEILER. Anders als ein gleichfoermiger Quader
// bleibt sein Fuss in der bodennahen Perspektive als Volumen lesbar und laeuft nicht
// scheinbar zu einer Brettkante aus. Vier Seiten, getrennte Deckel und ein klarer
// quadratischer Querschnitt; keine Kamera- oder Bildschirm-Skalierung.
export function pfeiler(THREE, {
    fuss, kopf, obenStaerke = 0.20, untenStaerke = 0.28, gierung = 0, art = 'stiel'
}) {
    const untenY = Math.min(fuss.y, kopf.y);
    const obenY = Math.max(fuss.y, kopf.y);
    const laenge = obenY - untenY;
    if (!(laenge > 1e-6)) return null;
    const oben = Math.max(0.05, finite(obenStaerke, 0.20));
    const unten = Math.max(oben, finite(untenStaerke, 0.28));
    // CylinderGeometry mit vier Segmenten ist ein sauber geschlossener quadratischer
    // Pyramidenstumpf. Radius = Seitenlaenge / sqrt(2), Drehung 45 Grad richtet die
    // Flaechen statt der Ecken an den lokalen Achsen aus.
    const rundGeometrie = new THREE.CylinderGeometry(
        oben / Math.SQRT2, unten / Math.SQRT2, laenge, 4, 1, false
    );
    // CylinderGeometry liefert am Mantel radiale, ueber die vier Kanten gemittelte
    // Normalen. Das laesst den quadratischen Pfeiler rundgeschliffen und verdreht
    // erscheinen. Getrennte Dreiecks-Vertices erzeugen stattdessen vier bewusst
    // harte, ebene Holzflaechen; die beiden Deckel bleiben ebenfalls getrennt.
    const geometry = rundGeometrie.toNonIndexed();
    rundGeometrie.dispose();
    geometry.computeVertexNormals();
    geometry.rotateY(Math.PI * 0.25 + gierung);
    geometry.translate(fuss.x, untenY + laenge * 0.5, fuss.z);
    const bauteil = bauteilAus(
        geometry, art,
        { x: fuss.x, y: untenY, z: fuss.z },
        { x: fuss.x, y: obenY, z: fuss.z },
        unten, laenge
    );
    bauteil.obenBreite = oben;
    bauteil.untenBreite = unten;
    return { geometry, bauteil };
}

// Eine STREBE: schraeg zwischen zwei Punkten, quadratischer Querschnitt.
export function strebe(THREE, { von, bis, staerke, art = 'strebe', schnittVon = null, schnittBis = null }) {
    const gebaut = balken(THREE, { von, bis, breite: staerke, hoehe: staerke, bezug: 'mitte', art, schnittVon, schnittBis });
    return gebaut;
}

// Eine BOHLE aus vier Eckpunkten, mit Dicke nach unten.
//
// Vier Ecken statt Laenge mal Breite, weil eine Bohle in einer Kurve aussen laenger ist
// als innen. Aus Quadern gebaut klaffte der Belag auf der Aussenseite jeder Kurve
// keilfoermig auf und ueberlappte sich innen.
export function bohle(THREE, { ecken, dicke, underside, art = 'bohle' }) {
    if (!ecken || ecken.length !== 4) return null;
    const d = Math.max(0.002, finite(dicke, 0.04));
    const points = [...ecken, ...ecken.map((p, i) => ({ ...p, y: underside?.[i] ?? p.y - d }))];
    const vertices = [], indices = [];
    // A separate normal fan for every face prevents rounded plank edges.
    const quad = (...ids) => {
        const first = vertices.length / 3;
        for (const id of ids) {
            const p = points[id];
            vertices.push(p.x, p.y, p.z);
        }
        indices.push(first, first+1, first+2, first, first+2, first+3);
    };
    quad(0, 1, 2, 3);
    quad(4, 7, 6, 5);
    for (let a = 0; a < 4; a++) {
        const b = (a + 1) % 4;
        quad(a, a+4, b+4, b);
    }
    const geometry = new THREE.BufferGeometry();
    geometry.setAttribute('position', new THREE.Float32BufferAttribute(vertices, 3));
    geometry.setIndex(indices);
    geometry.computeVertexNormals();
    // Die Achse einer Bohle ist ihre Mittellinie in Laufrichtung: Mitte der ersten Kante
    // bis Mitte der gegenueberliegenden.
    const mitte = (a, b) => ({ x: (a.x + b.x) * 0.5, y: (a.y + b.y) * 0.5, z: (a.z + b.z) * 0.5 });
    const von = mitte(ecken[0], ecken[1]);
    const bis = mitte(ecken[3], ecken[2]);
    const breite = Math.hypot(ecken[1].x - ecken[0].x, ecken[1].z - ecken[0].z);
    return { geometry, bauteil: bauteilAus(geometry, art, von, bis, breite, d), grain: [ecken[0], ecken[1]] };
}

// Plausible Abmessungen je Bauart, in Metern.
//
// Kein Schoenheitsmass, sondern eine Notbremse: ein Bauteil ausserhalb dieser Baender ist
// kein schlecht proportioniertes Bauteil, sondern ein Rechenfehler. Eine Latte von drei
// Metern Breite oder ein Traeger von null Hoehe entsteht nur, wenn irgendwo eine Groesse
// durchgerutscht ist. Der Konstruktionsvertrag prueft dagegen.
export const HOLZMASSE = Object.freeze({
    balken: { breite: [0.03, 0.30], hoehe: [0.03, 0.40], laenge: [0.10, 12] },
    traeger: { breite: [0.03, 0.30], hoehe: [0.03, 0.40], laenge: [0.10, 12] },
    riegel: { breite: [0.02, 0.25], hoehe: [0.02, 0.25], laenge: [0.10, 6] },
    querriegel: { breite: [0.02, 0.25], hoehe: [0.02, 0.25], laenge: [0.10, 6] },
    wange: { breite: [0.04, 0.30], hoehe: [0.10, 0.60], laenge: [0.30, 14] },
    stiel: { breite: [0.03, 0.30], hoehe: [0.05, 6], laenge: [0.05, 6] },
    pfosten: { breite: [0.03, 0.30], hoehe: [0.05, 6], laenge: [0.05, 6] },
    stelze: { breite: [0.03, 0.30], hoehe: [0.05, 6], laenge: [0.05, 6] },
    latte: { breite: [0.015, 0.40], hoehe: [0.05, 3], laenge: [0.05, 3] },
    strebe: { breite: [0.02, 0.20], hoehe: [0.02, 0.20], laenge: [0.10, 6] },
    bohle: { breite: [0.04, 4], hoehe: [0.01, 0.12], laenge: [0.05, 6] },
    trittstufe: { breite: [0.15, 4], hoehe: [0.02, 0.14], laenge: [0.10, 4] },
    setzstufe: { breite: [0.02, 0.08], hoehe: [0.03, 0.30], laenge: [0.45, 4] }
});

// Alle Bauteile zu EINER Geometrie zusammenfassen.
//
// Lag als dritte Kopie im Steg-Compiler. Sie fuehrt Position, Normale, Farbe und
// Texturspur mit - vergisst man eine davon, faellt das erst im fertigen Bild auf: ohne
// Farbe ist alles weiss, ohne uv-Spur bleibt jede spaetere Textur unsichtbar.
export function verschmelze(THREE, teile) {
  let ecken = 0;
  let indizes = 0;
  for (const teil of teile) {
    ecken += teil.attributes.position.count;
    indizes += teil.index ? teil.index.count : teil.attributes.position.count;
  }
  const positionen = new Float32Array(ecken * 3);
  const normalen = new Float32Array(ecken * 3);
  const farben = new Float32Array(ecken * 3);
  const uvs = new Float32Array(ecken * 2);
  const alleIndizes = new Uint32Array(indizes);
  let eckenCursor = 0;
  let indexCursor = 0;
  for (const teil of teile) {
    const position = teil.attributes.position;
    const normale = teil.attributes.normal;
    const farbe = teil.attributes.color;
    const uv = teil.attributes.uv;
    for (let i = 0; i < position.count; i += 1) {
      const ziel = eckenCursor + i;
      uvs[ziel * 2] = uv ? uv.getX(i) : 0;
      uvs[ziel * 2 + 1] = uv ? uv.getY(i) : 0;
      positionen[ziel * 3] = position.getX(i);
      positionen[ziel * 3 + 1] = position.getY(i);
      positionen[ziel * 3 + 2] = position.getZ(i);
      if (normale) {
        normalen[ziel * 3] = normale.getX(i);
        normalen[ziel * 3 + 1] = normale.getY(i);
        normalen[ziel * 3 + 2] = normale.getZ(i);
      }
      farben[ziel * 3] = farbe ? farbe.getX(i) : 1;
      farben[ziel * 3 + 1] = farbe ? farbe.getY(i) : 1;
      farben[ziel * 3 + 2] = farbe ? farbe.getZ(i) : 1;
    }
    if (teil.index) {
      for (let i = 0; i < teil.index.count; i += 1) alleIndizes[indexCursor + i] = teil.index.getX(i) + eckenCursor;
      indexCursor += teil.index.count;
    } else {
      for (let i = 0; i < position.count; i += 1) alleIndizes[indexCursor + i] = eckenCursor + i;
      indexCursor += position.count;
    }
    eckenCursor += position.count;
    teil.dispose?.();
  }
  const geometry = new THREE.BufferGeometry();
  geometry.setAttribute('position', new THREE.Float32BufferAttribute(positionen, 3));
  geometry.setAttribute('normal', new THREE.Float32BufferAttribute(normalen, 3));
  geometry.setAttribute('color', new THREE.Float32BufferAttribute(farben, 3));
  geometry.setAttribute('uv', new THREE.Float32BufferAttribute(uvs, 2));
  geometry.setIndex(new THREE.BufferAttribute(alleIndizes, 1));
  geometry.computeBoundingBox();
  geometry.computeBoundingSphere();
  return geometry;
}
