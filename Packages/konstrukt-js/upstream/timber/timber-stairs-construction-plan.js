const finite = (value, fallback) => (Number.isFinite(Number(value)) ? Number(value) : fallback);
const clamp = (value, min, max) => Math.max(min, Math.min(max, value));

const TARGET_RISER_M = 0.17;
const MIN_RISER_M = 0.13;
const MAX_RISER_M = 0.21;

export function planTimberStairsConstruction({ length, startY, endY, settings = {} }) {
    const totalLength = finite(length, 0);
    if (!(totalLength > 0.4)) return null;

    const width = clamp(finite(settings.width, 1.1), 0.5, 3);
    const rise = (finite(endY, startY) - finite(startY, 0)) + finite(settings.rise, 0);
    const targetRiser = clamp(finite(settings.targetRiser, TARGET_RISER_M), MIN_RISER_M, MAX_RISER_M);
    // Never emit zero-length treads beyond the path end on a short, steep run.
    const maxSteps = Math.max(1, Math.min(60, Math.floor(totalLength / 0.24)));
    const riseCount = clamp(Math.round(Math.abs(rise) / targetRiser), 1, maxSteps);
    const riser = rise / riseCount;
    const going = Math.min(totalLength / riseCount, 0.65);
    const stairLength = Math.min(totalLength, riseCount * going);
    const landingLength = Math.max(0, totalLength - stairLength);
    const topY = finite(startY, 0) + riser * riseCount;

    const stringerHeight = clamp(width * 0.22, 0.16, 0.36);
    const stringerWidth = clamp(width * 0.055, 0.04, 0.09);
    const treadThickness = clamp(width * 0.045, 0.035, 0.07);
    const postSize = clamp(width * 0.09, 0.07, 0.16);
    const braceSize = clamp(width * 0.055, 0.045, 0.10);
    // Keep the outside stringer face just inside the tread and riser edge. The
    // small timber reveal removes a coincident seam without shortening either
    // bearing shoulder or the walking surface.
    const stringerReveal = clamp(width * 0.005, 0.004, 0.012);
    const stringerOffset = width * 0.5 - stringerWidth * 0.5 - stringerReveal;

    const stringerFields = Array.from({ length: riseCount }, (_, index) => Object.freeze({
        role: 'stringer-field',
        from: index * going,
        to: Math.min(stairLength, (index + 1) * going)
    }));
    if (landingLength > 0.01) {
        const fieldCount = Math.max(1, Math.round(landingLength / Math.max(0.4, going)));
        for (let index = 0; index < fieldCount; index += 1) {
            stringerFields.push(Object.freeze({
                role: 'landing-stringer-field',
                from: stairLength + (index / fieldCount) * landingLength,
                to: stairLength + ((index + 1) / fieldCount) * landingLength
            }));
        }
    }

    const nose = Math.min(0.05, going * 0.12);
    const treadFields = Array.from({ length: riseCount }, (_, index) => Object.freeze({
        role: 'tread',
        index,
        front: clamp(index * going - nose, 0, stairLength),
        back: clamp((index + 1) * going, 0, stairLength),
        topY: finite(startY, 0) + riser * (index + 1)
    }));

    const landingBoards = [];
    if (landingLength > 0.01) {
        const targetSpacing = clamp(width * 0.13, 0.10, 0.22);
        const count = Math.max(1, Math.round(landingLength / targetSpacing));
        const spacing = landingLength / count;
        const gap = Math.min(0.012, spacing * 0.12);
        for (let index = 0; index < count; index += 1) {
            landingBoards.push(Object.freeze({
                role: 'landing-board',
                index,
                from: stairLength + index * spacing + gap * 0.5,
                to: stairLength + (index + 1) * spacing - gap * 0.5
            }));
        }
    }

    const postSpacing = clamp(finite(settings.postSpacing, 1.8), 0.8, 4);
    let bayCount = Math.max(1, Math.round(totalLength / postSpacing));
    // A longitudinal brace climbs one bay and up to 1.35 m, and may be 18 times its 30 cm section.
    const braceLength = bays => Math.hypot(totalLength / bays, Math.abs(riser * riseCount) * Math.min(1, totalLength / bays / stairLength) + 1.35);
    while (braceLength(bayCount) > 5.4 && totalLength / bayCount > 0.8) bayCount += 1;
    const frameStations = Array.from({ length: bayCount + 1 }, (_, index) => Object.freeze({
        role: 'support-frame',
        index,
        station: clamp(index * (totalLength / bayCount), 0, totalLength)
    }));

    return Object.freeze({
        contract: 'timber-stairs-construction-plan-v1',
        totalLength,
        width,
        rise,
        riseCount,
        riser,
        going,
        stairLength,
        landingLength,
        topY,
        stringerHeight,
        stringerWidth,
        treadThickness,
        postSize,
        braceSize,
        stringerReveal,
        stringerOffset,
        nose,
        stringerFields: Object.freeze(stringerFields),
        treadFields: Object.freeze(treadFields),
        landingBoards: Object.freeze(landingBoards),
        bayCount,
        baySpacing: totalLength / bayCount,
        frameStations: Object.freeze(frameStations)
    });
}
