// Fachwerk wird zuerst als pruefbarer Bauplan erzeugt und erst danach als Geometrie.
//
// Der Plan kennt ausschliesslich reale Anschlussknoten. Eine Strebe darf deshalb nicht
// an einer optisch passend wirkenden Stelle enden, sondern nur an einem Knoten auf einem
// Stiel. Diese Trennung ist der Kern des Demo-Generators: Fehler werden am Plan gefunden,
// bevor verschmolzene Dreiecke sie verdecken.

import { balken, pfeiler, strebe } from './holzbau.js';

// Produktiver, versionierter Konstruktionsvertrag. Der alte Exportname bleibt als
// Quellcode-Alias erhalten, damit Demo und gezielte Vergleiche nicht gleichzeitig
// umgebaut werden muessen; auch der alte String wird noch erkannt.
export const FACHWERK_MODUS_V1 = 'fachwerk-v1';
export const FACHWERK_LAB_MODUS = FACHWERK_MODUS_V1;
export const istFachwerkV1 = modus => modus === FACHWERK_MODUS_V1 || modus === 'fachwerk-lab-v1';

// Komplexitaetsbudget fuer EINE bereits verschmolzene Weggeometrie. Die Formeln lassen
// bewusst Luft fuer spaetere konstruktive Verbesserungen, wachsen aber nur mit realer
// Weglaenge bzw. Steigungszahl - nicht mit beliebigen Detailwünschen.
export const FACHWERK_KOSTENVERTRAG_V1 = Object.freeze({
    geometrien: 1,
    boardwalk: Object.freeze({ dreieckeJeM: 260, grundDreiecke: 250, verticesJeM: 500, grundVertices: 500, bauteileJeM: 20, grundBauteile: 20 }),
    timberstairs: Object.freeze({ dreieckeJeM: 180, dreieckeJeSteigung: 35, grundDreiecke: 400, verticesJeM: 360, verticesJeSteigung: 90, grundVertices: 600, bauteileJeM: 15, bauteileJeSteigung: 2, grundBauteile: 30 })
});

export function fachwerkKostenGrenzen({ bauart, laufmeter, steigungen = 0 }) {
    const meter = Math.max(0, Number(laufmeter) || 0);
    const stufen = Math.max(0, Math.round(Number(steigungen) || 0));
    const budget = bauart === 'timberstairs'
        ? FACHWERK_KOSTENVERTRAG_V1.timberstairs
        : FACHWERK_KOSTENVERTRAG_V1.boardwalk;
    return bauart === 'timberstairs'
        ? Object.freeze({
            geometrien: 1,
            dreiecke: Math.ceil(budget.grundDreiecke + budget.dreieckeJeM * meter + budget.dreieckeJeSteigung * stufen),
            vertices: Math.ceil(budget.grundVertices + budget.verticesJeM * meter + budget.verticesJeSteigung * stufen),
            bauteile: Math.ceil(budget.grundBauteile + budget.bauteileJeM * meter + budget.bauteileJeSteigung * stufen)
        })
        : Object.freeze({
            geometrien: 1,
            dreiecke: Math.ceil(budget.grundDreiecke + budget.dreieckeJeM * meter),
            vertices: Math.ceil(budget.grundVertices + budget.verticesJeM * meter),
            bauteile: Math.ceil(budget.grundBauteile + budget.bauteileJeM * meter)
        });
}

const clamp = (wert, min, max) => Math.max(min, Math.min(max, wert));
const abstand = (a, b) => Math.hypot(b.x - a.x, b.y - a.y, b.z - a.z);
const punkt = quelle => ({ x: Number(quelle.x), y: Number(quelle.y), z: Number(quelle.z) });
const strebenMass = (von, bis) => clamp(abstand(von, bis) / 16, 0.14, 0.30);

export function planeFachwerk({ bauart = 'boardwalk', breite = 1.4, joche = [], closed = false }) {
    const sortiert = [...joche]
        .filter(joch => Number.isFinite(joch?.station))
        .sort((a, b) => a.station - b.station);
    const knoten = [];
    const mitglieder = [];
    const knotenNachId = new Map();

    const setzeKnoten = (id, quelle, rolle, meta = {}) => {
        if (knotenNachId.has(id)) return knotenNachId.get(id);
        const neu = { id, rolle, ...punkt(quelle), ...meta };
        knoten.push(neu);
        knotenNachId.set(id, neu);
        return neu;
    };
    const setzeMitglied = (id, rolle, art, von, bis, staerke, extra = {}) => {
        mitglieder.push({ id, rolle, art, von, bis, staerke, ...extra });
    };

    const tragArt = bauart === 'timberstairs' ? 'stiel' : 'stelze';
    const stielUnten = clamp(Number(breite) * 0.40, 0.22, 0.28);
    const stielOben = clamp(stielUnten - 0.08, 0.16, 0.20);
    const nutzbareJoche = [];

    for (let index = 0; index < sortiert.length; index += 1) {
        const eingang = sortiert[index];
        const id = `joch-${index}`;
        const seiten = {};
        for (const seite of ['links', 'rechts']) {
            const quelle = eingang[seite];
            if (!quelle) continue;
            const hoehe = Number(quelle.kopfY) - Number(quelle.fussY);
            if (!(hoehe > 0.12)) continue;
            if (hoehe > 30) throw new RangeError('A timber post exceeds 30 m including embedment. Shorten the crossing or use a bridge.');
            const fuss = setzeKnoten(`${id}-${seite}-fuss`, {
                x: quelle.x, y: quelle.fussY, z: quelle.z
            }, 'fundament', { joch: index, seite, groundY: quelle.groundY });
            const kopf = setzeKnoten(`${id}-${seite}-kopf`, {
                x: quelle.x, y: quelle.kopfY, z: quelle.z
            }, 'auflager', { joch: index, seite });
            seiten[seite] = {
                fuss, kopf, hoehe,
                gierung: Number(quelle.gierung) || 0,
                untenStaerke: stielUnten,
                obenStaerke: stielOben
            };
        }

        // Ein gemeinsamer Riegel kann nur dort liegen, wo beide Stiele noch existieren.
        // Er sitzt deutlich ueber der Gruendung, aber nie knapp unter dem Auflager.
        if (seiten.links && seiten.rechts) {
            const fussNiveau = Math.max(seiten.links.fuss.y, seiten.rechts.fuss.y);
            const kopfNiveau = Math.min(seiten.links.kopf.y, seiten.rechts.kopf.y);
            const frei = kopfNiveau - fussNiveau;
            if (frei > 0.58) {
                // Das ausgesteifte Fach liegt unter dem Auflager. Bei hohen Stielen darf
                // es nicht mitwachsen, sonst wird eine Viermeter-Treppe zu einem Stapel
                // aus Fachwerkgeschossen. Maximal 1,35 m halten Diagonalen kurz und lassen
                // darunter einen ruhigen, massiven Stiel stehen.
                const oberesFeld = clamp(frei * 0.45, 0.45, 1.35);
                const riegelY = Math.max(fussNiveau + 0.28, kopfNiveau - oberesFeld);
                const links = setzeKnoten(`${id}-links-riegel`, {
                    x: seiten.links.fuss.x, y: riegelY, z: seiten.links.fuss.z
                }, 'riegelanschluss', { joch: index, seite: 'links' });
                const rechts = setzeKnoten(`${id}-rechts-riegel`, {
                    x: seiten.rechts.fuss.x, y: riegelY, z: seiten.rechts.fuss.z
                }, 'riegelanschluss', { joch: index, seite: 'rechts' });
                setzeMitglied(`${id}-querriegel`, 'querriegel', 'querriegel', links.id, rechts.id, strebenMass(links, rechts));
                seiten.links.riegel = links;
                seiten.rechts.riegel = rechts;

                // Tie deep piers across the stream at real intermediate joints.
                // Use the narrowest shaft section to bound each unsupported run.
                if (frei > 4.20) {
                    const count = Math.max(2, Math.ceil((riegelY - fussNiveau) / (18 * stielOben)));
                    for (let i = 1; i < count; i++) {
                        const suffix = i === 1 ? '' : '-' + i;
                        const y = fussNiveau + (riegelY - fussNiveau) * i / count;
                        const pin = seite => setzeKnoten(`${id}-${seite}-sockel${suffix}`,
                            { ...seiten[seite].fuss, y }, 'sockelanschluss', { joch: index, seite });
                        const l = pin('links'), r = pin('rechts');
                        setzeMitglied(`${id}-sockelriegel${suffix}`, 'sockelriegel', 'querriegel',
                            l.id, r.id, strebenMass(l, r));
                    }
                }

                // Jedes zweite Joch steift die Querrichtung aus. Hohe Joche werden in
                // Teilfelder von hoechstens rund 1,45 m zerlegt; die Zwischenriegel sind
                // reale Anschlussknoten, keine frei schwebenden Knicke in einer Strebe.
                if (frei > 0.90 && index % 2 === 0) {
                    const feldHoehe = Math.max(seiten.links.kopf.y - links.y, seiten.rechts.kopf.y - rechts.y);
                    const etagen = Math.max(1, Math.ceil(feldHoehe / 1.45));
                    const linksKnoten = [links];
                    const rechtsKnoten = [rechts];
                    for (let etage = 1; etage < etagen; etage += 1) {
                        const anteil = etage / etagen;
                        const linksMitte = setzeKnoten(`${id}-links-quer-${etage}v${etagen}`, {
                            x: links.x,
                            y: links.y + (seiten.links.kopf.y - links.y) * anteil,
                            z: links.z
                        }, 'zwischenanschluss', { joch: index, seite: 'links' });
                        const rechtsMitte = setzeKnoten(`${id}-rechts-quer-${etage}v${etagen}`, {
                            x: rechts.x,
                            y: rechts.y + (seiten.rechts.kopf.y - rechts.y) * anteil,
                            z: rechts.z
                        }, 'zwischenanschluss', { joch: index, seite: 'rechts' });
                        linksKnoten.push(linksMitte);
                        rechtsKnoten.push(rechtsMitte);
                        setzeMitglied(`${id}-zwischenriegel-${etage}`, 'zwischenriegel', 'querriegel',
                            linksMitte.id, rechtsMitte.id, strebenMass(linksMitte, rechtsMitte));
                    }
                    linksKnoten.push(seiten.links.kopf);
                    rechtsKnoten.push(seiten.rechts.kopf);
                    for (let etage = 0; etage < etagen; etage += 1) {
                        const von = (index + etage) % 2 === 0 ? linksKnoten[etage] : rechtsKnoten[etage];
                        const bis = (index + etage) % 2 === 0 ? rechtsKnoten[etage + 1] : linksKnoten[etage + 1];
                        let strebenVon = von;
                        let schnittVon;
                        if (etage === 0 && von.rolle === 'riegelanschluss') {
                            // Start the diagonal on the tie's top shoulder and
                            // cut it level there. The brace remains housed in the
                            // post, while its side no longer doubles the tie face.
                            const tieStaerke = strebenMass(links, rechts);
                            strebenVon = setzeKnoten(`${id}-${von.seite}-querstrebenauflager`, {
                                x: von.x, y: von.y + tieStaerke * 0.5, z: von.z
                            }, 'strebenauflager', { joch: index, seite: von.seite });
                            schnittVon = {
                                punkt: { x: strebenVon.x, y: strebenVon.y, z: strebenVon.z },
                                normale: { x: 0, y: 1, z: 0 }
                            };
                        }
                        setzeMitglied(`${id}-querstrebe-${etage}`, 'querstrebe', 'strebe',
                            strebenVon.id, bis.id, strebenMass(strebenVon, bis), { schnittVon });
                    }
                }
            }
        }
        nutzbareJoche.push({ id, station: eingang.station, seiten });
    }

    // Die Laengsaussteifung gehoert dem FELD zwischen zwei Jochen. Hohe oder stark
    // ansteigende Felder werden durch echte Laengsriegel in Etagen geteilt. Dadurch kann
    // eine Viermeter-Treppe nicht wieder eine einzige 3,8-m-Latte als Diagonale bekommen.
    for (let feld = 0; feld < nutzbareJoche.length - (closed ? 0 : 1); feld += 1) {
        const a = nutzbareJoche[feld];
        const b = nutzbareJoche[(feld + 1) % nutzbareJoche.length];
        for (const seite of ['links', 'rechts']) {
            const sa = a.seiten[seite];
            const sb = b.seiten[seite];
            if (!sa?.riegel || !sb?.riegel) continue;
            const feldHoehe = Math.max(sa.kopf.y - sa.riegel.y, sb.kopf.y - sb.riegel.y);
            const etagen = Math.max(1, Math.ceil(feldHoehe / 1.45));
            const aKnoten = [sa.riegel];
            const bKnoten = [sb.riegel];
            for (let etage = 1; etage < etagen; etage += 1) {
                const anteil = etage / etagen;
                const aMitte = setzeKnoten(`${a.id}-${seite}-laeng-${etage}v${etagen}`, {
                    x: sa.riegel.x,
                    y: sa.riegel.y + (sa.kopf.y - sa.riegel.y) * anteil,
                    z: sa.riegel.z
                }, 'zwischenanschluss', { joch: feld, seite });
                const bMitte = setzeKnoten(`${b.id}-${seite}-laeng-${etage}v${etagen}`, {
                    x: sb.riegel.x,
                    y: sb.riegel.y + (sb.kopf.y - sb.riegel.y) * anteil,
                    z: sb.riegel.z
                }, 'zwischenanschluss', { joch: feld + 1, seite });
                aKnoten.push(aMitte);
                bKnoten.push(bMitte);
                setzeMitglied(`feld-${feld}-${seite}-laengsriegel-${etage}`, 'laengsriegel', 'riegel',
                    aMitte.id, bMitte.id, strebenMass(aMitte, bMitte), { feld });
            }
            aKnoten.push(sa.kopf);
            bKnoten.push(sb.kopf);
            for (let etage = 0; etage < etagen; etage += 1) {
                const von = (feld + etage) % 2 === 0 ? aKnoten[etage] : aKnoten[etage + 1];
                const bis = (feld + etage) % 2 === 0 ? bKnoten[etage + 1] : bKnoten[etage];
                if (abstand(von, bis) < 0.35) continue;
                setzeMitglied(`feld-${feld}-${seite}-laengsstrebe-${etage}`, 'laengsstrebe', 'strebe',
                    von.id, bis.id, strebenMass(von, bis), { feld });
            }
        }
    }

    // Erst jetzt werden die Stiele kompiliert: alle Riegel- und Strebenanschluesse sind
    // bekannt. Jeder Anschluss teilt die Achse in ein statisch pruefbares Segment, die
    // Querschnittsverjuengung bleibt ueber alle Segmente kontinuierlich.
    for (let jochIndex = 0; jochIndex < nutzbareJoche.length; jochIndex += 1) {
        const joch = nutzbareJoche[jochIndex];
        for (const seite of ['links', 'rechts']) {
            const stiel = joch.seiten[seite];
            if (!stiel) continue;
            const anschluesse = knoten
                .filter(knotenpunkt => knotenpunkt.joch === jochIndex && knotenpunkt.seite === seite
                    && knotenpunkt.rolle !== 'strebenauflager'
                    && Math.hypot(knotenpunkt.x - stiel.fuss.x, knotenpunkt.z - stiel.fuss.z) < 1e-6
                    && knotenpunkt.y >= stiel.fuss.y - 1e-6 && knotenpunkt.y <= stiel.kopf.y + 1e-6)
                .sort((a, b) => a.y - b.y)
                .filter((eintrag, index, liste) => index === 0 || Math.abs(eintrag.y - liste[index - 1].y) > 1e-6);
            const staerkeBei = y => {
                const anteil = clamp((y - stiel.fuss.y) / Math.max(1e-6, stiel.kopf.y - stiel.fuss.y), 0, 1);
                return stiel.untenStaerke + (stiel.obenStaerke - stiel.untenStaerke) * anteil;
            };
            for (let segment = 0; segment < anschluesse.length - 1; segment += 1) {
                const a = anschluesse[segment], b = anschluesse[segment + 1];
                const id = `${joch.id}-${seite}-stiel-${segment}`;
                // At a sheer bank only one pile may continue below the last
                // tie. Join its timber lengths inside a 24 cm splice collar.
                const count = Math.ceil((b.y - a.y) / (18 * staerkeBei(b.y)));
                let prev = a;
                for (let i = 1; i <= count; i++) {
                    const y = a.y + (b.y - a.y) * i / count;
                    const joint = `${id}-splice-${i}`;
                    const next = i === count ? b : setzeKnoten(joint, { ...a, y }, 'splice', { joch: jochIndex, seite });
                    const obenStaerke = staerkeBei(next.y);
                    setzeMitglied(i === 1 ? id : id + '-' + i, 'tragstiel', tragArt, prev.id, next.id,
                        obenStaerke, { obenStaerke, untenStaerke: staerkeBei(prev.y), gierung: stiel.gierung });
                    if (i < count) {
                        const collar = Math.min(0.30, obenStaerke + 0.045);
                        const lo = setzeKnoten(joint + '-lo', { ...a, y: y - 0.12 }, 'splice-end');
                        const hi = setzeKnoten(joint + '-hi', { ...a, y: y + 0.12 }, 'splice-end');
                        setzeMitglied(joint + '-collar', 'splice', 'manschette', lo.id, hi.id, collar,
                            { obenStaerke: collar, untenStaerke: collar, gierung: stiel.gierung });
                    }
                    prev = next;
                }
            }
        }
    }

    const plan = {
        version: 1,
        modus: FACHWERK_MODUS_V1,
        bauart,
        jochAnzahl: nutzbareJoche.length,
        knoten,
        mitglieder
    };
    plan.diagnose = pruefeFachwerkPlan(plan);
    return plan;
}

export function pruefeFachwerkPlan(plan) {
    const knoten = new Map((plan?.knoten || []).map(eintrag => [eintrag.id, eintrag]));
    const fehler = [];
    const schluessel = new Set();
    const verwendung = new Map();
    let maxSchlankheit = 0;

    for (const mitglied of plan?.mitglieder || []) {
        const von = knoten.get(mitglied.von);
        const bis = knoten.get(mitglied.bis);
        if (!von || !bis) {
            fehler.push(`${mitglied.id}: missing connection node`);
            continue;
        }
        const laenge = abstand(von, bis);
        if (!(laenge > 0.10)) fehler.push(`${mitglied.id}: degenerate length ${laenge.toFixed(3)} m`);
        if (!(mitglied.staerke >= 0.12 && mitglied.staerke <= 0.30)) {
            fehler.push(`${mitglied.id}: invalid section thickness ${mitglied.staerke}`);
        }
        const key = `${mitglied.art}:${[mitglied.von, mitglied.bis].sort().join('|')}`;
        if (schluessel.has(key)) fehler.push(`${mitglied.id}: duplicate member`);
        schluessel.add(key);
        verwendung.set(von.id, (verwendung.get(von.id) || 0) + 1);
        verwendung.set(bis.id, (verwendung.get(bis.id) || 0) + 1);
        const schlankheit = laenge / mitglied.staerke;
        if (schlankheit > 18.01) fehler.push(`${mitglied.id}: slenderness ratio ${schlankheit.toFixed(1)} > 18`);
        maxSchlankheit = Math.max(maxSchlankheit, schlankheit);
    }

    const freieKnoten = [...knoten.keys()].filter(id => !verwendung.has(id));
    if (freieKnoten.length) fehler.push(`unused joints: ${freieKnoten.join(', ')}`);
    const nachRolle = {};
    for (const mitglied of plan?.mitglieder || []) {
        nachRolle[mitglied.rolle] = (nachRolle[mitglied.rolle] || 0) + 1;
    }
    const diagnose = {
        ok: fehler.length === 0,
        fehler,
        knoten: knoten.size,
        mitglieder: plan?.mitglieder?.length || 0,
        nachRolle,
        maxSchlankheit: Number(maxSchlankheit.toFixed(1))
    };
    if (fehler.length) throw new Error(`Invalid frame. Check span and grade. ${fehler.join('; ')}`);
    return diagnose;
}

export function baueFachwerkPlan(THREE, plan) {
    const knoten = new Map(plan.knoten.map(eintrag => [eintrag.id, eintrag]));
    return plan.mitglieder.map(mitglied => {
        const von = knoten.get(mitglied.von);
        const bis = knoten.get(mitglied.bis);
        let gebaut = null;
        if (mitglied.rolle === 'tragstiel' || mitglied.rolle === 'splice') {
            gebaut = pfeiler(THREE, {
                fuss: von,
                kopf: bis,
                obenStaerke: mitglied.obenStaerke,
                untenStaerke: mitglied.untenStaerke,
                gierung: mitglied.gierung,
                art: mitglied.art
            });
            // Only the lowest segment of a braced post owns its footing.
            if (gebaut && von.rolle === 'fundament') gebaut.bauteil.groundY = von.groundY;
        } else if (['querriegel', 'sockelriegel', 'zwischenriegel', 'laengsriegel'].includes(mitglied.rolle)) {
            gebaut = balken(THREE, {
                von,
                bis,
                breite: mitglied.staerke,
                hoehe: mitglied.staerke,
                art: mitglied.art
            });
        } else if (Number.isFinite(mitglied.breite) && Number.isFinite(mitglied.hoehe)) {
            gebaut = balken(THREE, {
                von, bis, breite: mitglied.breite, hoehe: mitglied.hoehe,
                bezug: 'mitte', art: mitglied.art,
                schnittVon: mitglied.schnittVon, schnittBis: mitglied.schnittBis
            });
        } else {
            gebaut = strebe(THREE, {
                von, bis, staerke: mitglied.staerke, art: mitglied.art,
                schnittVon: mitglied.schnittVon, schnittBis: mitglied.schnittBis
            });
        }
        return { gebaut, mitglied };
    }).filter(eintrag => eintrag.gebaut);
}
