import * as THREE from 'three';
import data from 'lucia:scene';
import { connectLuciaSession } from 'lucia:session';

const MAX_FLOW_STEPS = 2048;
const GAMEPAD_DEADZONE = 0.18;

const GAMEPAD_BUTTON_INDICES = {
    A: 0, CROSS: 0,
    B: 1, CIRCLE: 1,
    X: 2, SQUARE: 2,
    Y: 3, TRIANGLE: 3,
    LEFTBUMPER: 4, LB: 4, L1: 4,
    RIGHTBUMPER: 5, RB: 5, R1: 5,
    BACK: 8, SELECT: 8, VIEW: 8,
    START: 9, MENU: 9,
    DPADUP: 12, UP: 12,
    DPADDOWN: 13, DOWN: 13,
    DPADLEFT: 14, LEFT: 14,
    DPADRIGHT: 15, RIGHT: 15,
};

function parseBool(value, fallback = false) {
    if (typeof value === 'boolean') return value;
    if (typeof value === 'number') return value !== 0;
    const text = String(value ?? '').trim().toLowerCase();
    if (!text) return fallback;
    if (text === 'true' || text === '1' || text === 'yes' || text === 'on') return true;
    if (text === 'false' || text === '0' || text === 'no' || text === 'off') return false;
    return fallback;
}

function parseFloatVal(value, fallback = 0) {
    if (typeof value === 'number') return Number.isFinite(value) ? value : fallback;
    const text = String(value ?? '').trim();
    if (!text) return fallback;
    const parsed = Number.parseFloat(text);
    return Number.isFinite(parsed) ? parsed : fallback;
}

function parseIntVal(value, fallback = 0) {
    if (typeof value === 'number') return Number.isFinite(value) ? Math.trunc(value) : fallback;
    const text = String(value ?? '').trim();
    if (!text) return fallback;
    const parsed = Number.parseInt(text, 10);
    return Number.isFinite(parsed) ? parsed : Math.trunc(parseFloatVal(text, fallback));
}

function parseVec3(value, fallback = [0, 0, 0]) {
    if (Array.isArray(value) && value.length >= 3) {
        return [parseFloatVal(value[0], fallback[0]), parseFloatVal(value[1], fallback[1]), parseFloatVal(value[2], fallback[2])];
    }
    const text = String(value ?? '').replace(/[,;()]/g, ' ').trim();
    if (!text) return [...fallback];
    const parts = text.split(/\s+/).map(p => Number.parseFloat(p));
    if (!Number.isFinite(parts[0])) return [...fallback];
    return [parts[0], Number.isFinite(parts[1]) ? parts[1] : fallback[1], Number.isFinite(parts[2]) ? parts[2] : fallback[2]];
}

function formatFloat(value) {
    if (!Number.isFinite(value)) return '0';
    return String(Number(value.toPrecision(6)));
}

function formatVec3(vec) {
    return `${formatFloat(vec[0])}, ${formatFloat(vec[1])}, ${formatFloat(vec[2])}`;
}

function normalizeKeyName(raw) {
    const upper = String(raw ?? '').trim().toUpperCase();
    if (upper === 'SPACE') return ' ';
    if (upper === 'ENTER' || upper === 'RETURN') return 'ENTER';
    if (upper === 'ESCAPE' || upper === 'ESC') return 'ESCAPE';
    if (upper === 'TAB') return 'TAB';
    if (upper === 'LEFT' || upper === 'ARROWLEFT') return 'ARROWLEFT';
    if (upper === 'RIGHT' || upper === 'ARROWRIGHT') return 'ARROWRIGHT';
    if (upper === 'UP' || upper === 'ARROWUP') return 'ARROWUP';
    if (upper === 'DOWN' || upper === 'ARROWDOWN') return 'ARROWDOWN';
    if (upper === 'SHIFT' || upper === 'LEFTSHIFT' || upper === 'RIGHTSHIFT') return 'SHIFT';
    return upper;
}

function decodeBase64(dataUrl) {
    const comma = dataUrl.indexOf(',');
    const b64 = comma >= 0 ? dataUrl.slice(comma + 1) : dataUrl;
    const bin = atob(b64);
    const bytes = new Uint8Array(bin.length);
    for (let i = 0; i < bin.length; ++i) bytes[i] = bin.charCodeAt(i);
    return bytes.buffer;
}

function createAudioPlayer(audioMap) {
    let ctx = null;
    const buffers = new Map();
    const pending = new Map();
    const activeSources = new Set();

    function ensureContext() {
        if (!ctx && typeof AudioContext !== 'undefined') {
            ctx = new AudioContext();
        }
        if (ctx && ctx.state === 'suspended') {
            ctx.resume().catch(() => {});
        }
        return ctx;
    }

    async function loadBuffer(key) {
        if (buffers.has(key)) return buffers.get(key);
        if (pending.has(key)) return pending.get(key);
        const url = audioMap?.[key];
        const audioCtx = ensureContext();
        if (!url || !audioCtx) return null;
        const promise = audioCtx.decodeAudioData(decodeBase64(url))
            .then(decoded => {
                buffers.set(key, decoded);
                pending.delete(key);
                return decoded;
            })
            .catch(() => {
                pending.delete(key);
                return null;
            });
        pending.set(key, promise);
        return promise;
    }

    return {
        unlock: ensureContext,
        play(rawPath, volume = 1, pitch = 1, loop = false) {
            const key = String(rawPath ?? '').replace(/\\/g, '/').replace(/^\.\//, '');
            if (!audioMap?.[key]) return;
            const audioCtx = ensureContext();
            if (!audioCtx) return;
            loadBuffer(key).then(buffer => {
                if (!buffer || !ctx) return;
                const source = ctx.createBufferSource();
                const gain = ctx.createGain();
                source.buffer = buffer;
                source.loop = Boolean(loop);
                source.playbackRate.value = Math.min(4, Math.max(0.1, pitch));
                gain.gain.value = Math.min(4, Math.max(0, volume));
                source.connect(gain);
                gain.connect(ctx.destination);
                activeSources.add(source);
                source.onended = () => activeSources.delete(source);
                source.start();
            });
        },
        stopAll() {
            for (const source of activeSources) {
                try { source.stop(); } catch {}
            }
            activeSources.clear();
        },
    };
}

function formatTextValue(prefix, value, suffix, decimals = 0) {
    const d = Math.min(4, Math.max(0, Math.trunc(decimals)));
    let num = Number.isFinite(value) ? value : 0;
    if (d === 0) num = Math.round(num);
    if (Object.is(num, -0) || num === 0) num = 0;
    return `${prefix}${num.toFixed(d)}${suffix}`;
}

function scaleCssPixelsForPixelGrid(cssText) {
    return cssText.replace(/(?<![\w-])(-?(?:\d+\.?\d*|\.\d+))px\b/g, (match, num) => {
        if (Number.parseFloat(num) === 0) return match;
        return `calc(${num} * var(--lucia-px, 1px))`;
    });
}

function mountUiDocuments(entities, fonts, pixelPerfectMode, onButtonClick) {
    const byId = new Map();
    const roots = [];
    const styles = [];
    if (typeof document === 'undefined' || typeof DOMParser === 'undefined') {
        return { byId, roots, dispose() {} };
    }

    const fontFaceRules = (fonts ?? []).map(f =>
        `@font-face { font-family: "${String(f.family).replace(/"/g, '')}"; src: url("${f.url}") format("truetype"); font-weight: normal; font-style: normal; font-display: block; }`
    );
    const baseStyle = document.createElement('style');
    baseStyle.textContent = [
        ...fontFaceRules,
        '.lucia-hud-layer { position: fixed; inset: 0; pointer-events: none; overflow: hidden; font-family: system-ui, -apple-system, sans-serif; box-sizing: border-box; image-rendering: pixelated; -webkit-font-smoothing: none; font-smooth: never; }',
        '.lucia-hud-layer *, .lucia-hud-layer *::before, .lucia-hud-layer *::after { box-sizing: border-box; image-rendering: pixelated; -webkit-font-smoothing: none; }',
        '.lucia-hud-layer .hidden { display: none !important; }',
        '.lucia-hud-layer button { font-family: inherit; cursor: pointer; appearance: none; }',
        '.lucia-hud-layer .progress-bar { position: relative; overflow: hidden; background-color: var(--ui_color_progress_track, rgba(0, 0, 0, 0.5)); }',
        '.lucia-hud-layer .progress-bar-fill { height: 100%; width: 100%; background-color: var(--ui_color_progress_fill, rgba(80, 220, 130, 0.95)); }',
    ].join('\n');
    document.head.appendChild(baseStyle);
    styles.push(baseStyle);

    const parser = new DOMParser();

    function buildNode(xmlNode) {
        if (xmlNode.nodeType !== 1) return null;
        const tag = xmlNode.tagName.toLowerCase();
        let el;
        if (tag === 'label') {
            el = document.createElement('span');
            el.textContent = xmlNode.getAttribute('text') ?? '';
        } else if (tag === 'button') {
            el = document.createElement('button');
            el.type = 'button';
            el.textContent = xmlNode.getAttribute('text') ?? '';
        } else if (tag === 'progress') {
            el = document.createElement('div');
            el.className = 'progress-bar';
            const fill = document.createElement('div');
            fill.className = 'progress-bar-fill';
            el.appendChild(fill);
            const maxVal = parseFloatVal(xmlNode.getAttribute('max'), 1);
            el.dataset.max = String(maxVal > 0 ? maxVal : 1);
            if (xmlNode.hasAttribute('value')) {
                const pct = Math.max(0, Math.min(100, (parseFloatVal(xmlNode.getAttribute('value'), 0) / (maxVal > 0 ? maxVal : 1)) * 100));
                fill.style.width = `${pct}%`;
            }
        } else {
            el = document.createElement('div');
        }

        const id = xmlNode.getAttribute('id');
        if (id) {
            el.id = id;
            byId.set(id, el);
        }
        const cls = xmlNode.getAttribute('class');
        if (cls) {
            for (const token of cls.split(/\s+/).filter(Boolean)) el.classList.add(token);
        }
        if (tag === 'button' && id) {
            el.addEventListener('click', event => {
                event.stopPropagation();
                onButtonClick(id);
            });
        }
        if (el.classList.contains('hud-hit') || tag === 'button') {
            el.addEventListener('pointerdown', event => event.stopPropagation());
            el.addEventListener('contextmenu', event => event.preventDefault());
        }
        for (const child of xmlNode.childNodes) {
            const built = buildNode(child);
            if (built) el.appendChild(built);
        }
        return el;
    }

    for (const row of entities) {
        if (!row.uiDocument) continue;
        if (row.uiDocument.style) {
            const styleEl = document.createElement('style');
            styleEl.textContent = pixelPerfectMode ? scaleCssPixelsForPixelGrid(row.uiDocument.style) : row.uiDocument.style;
            document.head.appendChild(styleEl);
            styles.push(styleEl);
        }
        const doc = parser.parseFromString(row.uiDocument.layout, 'text/xml');
        const rootXml = doc.documentElement;
        if (!rootXml || rootXml.tagName.toLowerCase() === 'parsererror') continue;
        const container = document.createElement('div');
        container.className = 'lucia-hud-layer';
        container.style.zIndex = String(10 + (row.uiDocument.sortOrder ?? 0));
        const builtRoot = buildNode(rootXml);
        if (builtRoot) container.appendChild(builtRoot);
        document.body.appendChild(container);
        roots.push(container);
    }

    return {
        byId,
        roots,
        dispose() {
            for (const root of roots) root.remove();
            for (const style of styles) style.remove();
        },
    };
}

function compareValues(a, b, op) {
    switch (String(op ?? '').toLowerCase()) {
    case 'equal': case '==': return a === b;
    case 'not_equal': case 'notequal': case '!=': return a !== b;
    case 'greater': case '>': return a > b;
    case 'greater_or_equal': case 'greaterorequal': case '>=': return a >= b;
    case 'less': case '<': return a < b;
    case 'less_or_equal': case 'lessorequal': case '<=': return a <= b;
    default: return false;
    }
}

function applyFloatOp(a, b, op) {
    switch (String(op ?? 'add').toLowerCase()) {
    case 'add': case '+': return a + b;
    case 'subtract': case 'sub': case '-': return a - b;
    case 'multiply': case 'mul': case '*': return a * b;
    case 'divide': case 'div': case '/': return Math.abs(b) > 1e-8 ? a / b : 0;
    case 'min': return Math.min(a, b);
    case 'max': return Math.max(a, b);
    case 'mod': case '%': return Math.abs(b) > 1e-8 ? a % b : 0;
    default: return a + b;
    }
}

function evaluateGraph(model, ctx, depth = 0, stepCounter = { count: 0 }) {
    const nodesById = new Map();
    const incoming = new Map();
    const outgoing = new Map();
    let entry = null;

    for (const node of model.nodes ?? []) {
        nodesById.set(node.id, node);
        if (!entry && node.typeId === 'Entry') entry = node;
    }
    if (!entry) return false;

    for (const link of model.links ?? []) {
        const srcPin = link.sourcePinId ?? link.sourcePortId;
        const dstPin = link.targetPinId ?? link.targetPortId;
        incoming.set(`${link.targetNodeId}\x1f${dstPin}`, { ...link, sourcePin: srcPin, targetPin: dstPin });
        const outKey = `${link.sourceNodeId}\x1f${srcPin}`;
        if (!outgoing.has(outKey)) outgoing.set(outKey, []);
        outgoing.get(outKey).push({ ...link, sourcePin: srcPin, targetPin: dstPin });
    }

    const cache = new Map();
    const active = new Set();
    let finished = false;

    function param(node, key, fallback = '') {
        const raw = node.parameters?.[key];
        if (raw === undefined || raw === null) return fallback;
        if (typeof raw === 'object' && 'value' in raw) return String(raw.value);
        return String(raw);
    }

    function evalInput(node, pinId, expectedType, fallbackKey = pinId) {
        const link = incoming.get(`${node.id}\x1f${pinId}`);
        if (link) {
            const source = nodesById.get(link.sourceNodeId);
            if (source) return evalOutput(source, link.sourcePin, expectedType);
        }
        const raw = param(node, fallbackKey, '');
        if (expectedType === 'bool') return parseBool(raw, false);
        if (expectedType === 'float') return parseFloatVal(raw, 0);
        if (expectedType === 'int') return parseIntVal(raw, 0);
        if (expectedType === 'float3') return parseVec3(raw, [0, 0, 0]);
        if (expectedType === 'entity') {
            if (!raw.trim() || raw === 'self') return ctx.self;
            return ctx.findEntityByName(raw);
        }
        return raw;
    }

    function evalEntity(node, pinId) {
        const val = evalInput(node, pinId, 'entity', pinId);
        if (val && typeof val === 'object' && val.isObject3D) return val;
        if (typeof val === 'string') {
            if (!val.trim() || val === 'self') return ctx.self;
            return ctx.findEntityByName(val);
        }
        return null;
    }

    function evalOutput(source, pinId, expectedType) {
        const key = `${source.id}\x1f${pinId}${source.typeId === 'GetVariable' ? `\x1f${expectedType}` : ''}`;
        if (cache.has(key)) return cache.get(key);
        if (active.has(key)) return null;
        active.add(key);
        const result = computeOutput(source, pinId, expectedType);
        active.delete(key);
        cache.set(key, result);
        return result;
    }

    function computeOutput(source, pinId, expectedType) {
        switch (source.typeId) {
        case 'GetVariable': {
            const name = param(source, 'variableName', 'value');
            const store = ctx.globalNames.has(name) ? ctx.globalVars : ctx.vars;
            const raw = store.get(name) ?? '';
            if (expectedType === 'bool') return parseBool(raw, false);
            if (expectedType === 'float') return parseFloatVal(raw, 0);
            if (expectedType === 'int') return parseIntVal(raw, 0);
            if (expectedType === 'float3') return parseVec3(raw, [0, 0, 0]);
            return String(raw);
        }
        case 'FindEntityByName':
            return ctx.findEntityByName(String(evalInput(source, 'name', 'string')));
        case 'GetPosition':
            return ctx.getPosition(evalEntity(source, 'entity'));
        case 'GetPointerWorldPos': {
            const state = ctx.getPointerWorldPos(param(source, 'planeAxis', 'XY'), parseFloatVal(evalInput(source, 'planeOffset', 'float'), 0));
            if (pinId === 'leftClick') return state.leftClick;
            if (pinId === 'rightClick') return state.rightClick;
            if (pinId === 'leftDown') return state.leftDown;
            if (pinId === 'rightDown') return state.rightDown;
            if (pinId === 'leftRelease') return state.leftRelease;
            return state.worldPosition;
        }
        case 'IsKeyPressed':
            return ctx.isKeyPressed(String(evalInput(source, 'key', 'string')), param(source, 'mode', 'pressed'));
        case 'GetGamepadAxis':
            return ctx.getGamepadAxis(parseIntVal(evalInput(source, 'gamepad', 'int'), 0), param(source, 'axis', 'LeftX'));
        case 'IsGamepadButton':
            return ctx.isGamepadButton(parseIntVal(evalInput(source, 'gamepad', 'int'), 0), param(source, 'button', 'A'), param(source, 'mode', 'pressed'));
        case 'BoolOperator': {
            const a = parseBool(evalInput(source, 'a', 'bool'));
            const b = parseBool(evalInput(source, 'b', 'bool'));
            const op = param(source, 'operation', 'and').toLowerCase();
            if (op === 'or') return a || b;
            if (op === 'xor') return a !== b;
            return a && b;
        }
        case 'BoolNot':
            return !parseBool(evalInput(source, 'value', 'bool'));
        case 'FloatOperator':
            return applyFloatOp(parseFloatVal(evalInput(source, 'a', 'float')), parseFloatVal(evalInput(source, 'b', 'float')), param(source, 'operation', 'add'));
        case 'FloatClamp': {
            const v = parseFloatVal(evalInput(source, 'value', 'float'));
            return Math.min(parseFloatVal(evalInput(source, 'max', 'float'), 1), Math.max(parseFloatVal(evalInput(source, 'min', 'float'), 0), v));
        }
        case 'FloatLerp': {
            const a = parseFloatVal(evalInput(source, 'a', 'float'));
            const b = parseFloatVal(evalInput(source, 'b', 'float'));
            return a + (b - a) * parseFloatVal(evalInput(source, 't', 'float'));
        }
        case 'FloatAbs': return Math.abs(parseFloatVal(evalInput(source, 'value', 'float')));
        case 'FloatRound': return Math.round(parseFloatVal(evalInput(source, 'value', 'float')));
        case 'FloatSign': return Math.sign(parseFloatVal(evalInput(source, 'value', 'float')));
        case 'RandomFloat': {
            const min = parseFloatVal(evalInput(source, 'min', 'float'), 0);
            const max = parseFloatVal(evalInput(source, 'max', 'float'), 1);
            return min + Math.random() * (max - min);
        }
        case 'IntOperator':
            return Math.trunc(applyFloatOp(parseIntVal(evalInput(source, 'a', 'int')), parseIntVal(evalInput(source, 'b', 'int')), param(source, 'operation', 'add')));
        case 'RandomInt': {
            const min = parseIntVal(evalInput(source, 'min', 'int'), 0);
            const max = parseIntVal(evalInput(source, 'max', 'int'), 1);
            return min + Math.floor(Math.random() * Math.max(1, max - min + 1));
        }
        case 'MakeVector3':
            return [parseFloatVal(evalInput(source, 'x', 'float')), parseFloatVal(evalInput(source, 'y', 'float')), parseFloatVal(evalInput(source, 'z', 'float'))];
        case 'GetVector3XYZ': {
            const v = parseVec3(evalInput(source, 'vector', 'float3'));
            return pinId === 'x' ? v[0] : pinId === 'y' ? v[1] : v[2];
        }
        case 'Vector3Operator': {
            const a = parseVec3(evalInput(source, 'a', 'float3'));
            const b = parseVec3(evalInput(source, 'b', 'float3'));
            const op = param(source, 'operation', 'add').toLowerCase();
            if (op === 'subtract' || op === 'sub') return [a[0] - b[0], a[1] - b[1], a[2] - b[2]];
            if (op === 'multiply' || op === 'mul') return [a[0] * b[0], a[1] * b[1], a[2] * b[2]];
            return [a[0] + b[0], a[1] + b[1], a[2] + b[2]];
        }
        case 'Vector3Scale': {
            const v = parseVec3(evalInput(source, 'vector', 'float3'));
            const s = parseFloatVal(evalInput(source, 'scale', 'float'), 1);
            return [v[0] * s, v[1] * s, v[2] * s];
        }
        case 'Vector3Normalize': {
            const v = parseVec3(evalInput(source, 'vector', 'float3'));
            const len = Math.hypot(v[0], v[1], v[2]);
            return len > 1e-6 ? [v[0] / len, v[1] / len, v[2] / len] : [0, 0, 0];
        }
        case 'Vector3Magnitude': {
            const v = parseVec3(evalInput(source, 'vector', 'float3'));
            return Math.hypot(v[0], v[1], v[2]);
        }
        case 'Vector3Distance': {
            const a = parseVec3(evalInput(source, 'a', 'float3'));
            const b = parseVec3(evalInput(source, 'b', 'float3'));
            return Math.hypot(a[0] - b[0], a[1] - b[1], a[2] - b[2]);
        }
        case 'Vector3Dot': {
            const a = parseVec3(evalInput(source, 'a', 'float3'));
            const b = parseVec3(evalInput(source, 'b', 'float3'));
            return a[0] * b[0] + a[1] * b[1] + a[2] * b[2];
        }
        case 'Vector3Cross': {
            const a = parseVec3(evalInput(source, 'a', 'float3'));
            const b = parseVec3(evalInput(source, 'b', 'float3'));
            return [a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]];
        }
        case 'Vector3Lerp': {
            const a = parseVec3(evalInput(source, 'a', 'float3'));
            const b = parseVec3(evalInput(source, 'b', 'float3'));
            const t = parseFloatVal(evalInput(source, 't', 'float'), 0);
            return [a[0] + (b[0] - a[0]) * t, a[1] + (b[1] - a[1]) * t, a[2] + (b[2] - a[2]) * t];
        }
        case 'GetTime': return ctx.elapsed;
        case 'GetDeltaTime': return ctx.delta;
        case 'WasUIButtonClicked':
            return ctx.wasButtonClicked(String(evalInput(source, 'element', 'string')));
        case 'FormatText':
            return formatTextValue(
                String(evalInput(source, 'prefix', 'string')),
                parseFloatVal(evalInput(source, 'value', 'float')),
                String(evalInput(source, 'suffix', 'string')),
                parseIntVal(evalInput(source, 'decimals', 'int'), 0),
            );
        default: return param(source, pinId, '');
        }
    }

    function follow(node, pinId) {
        if (finished || stepCounter.count >= MAX_FLOW_STEPS) return;
        const list = outgoing.get(`${node.id}\x1f${pinId}`);
        if (!list) return;
        for (const link of list) {
            if (finished || stepCounter.count >= MAX_FLOW_STEPS) return;
            const target = nodesById.get(link.targetNodeId);
            if (target) executeFlow(target);
        }
    }

    function executeSequence(node) {
        const outs = (node.pins ?? [])
            .filter(pin => pin.direction === 'out' && /^out\d+$/.test(pin.id))
            .sort((a, b) => Number.parseInt(a.id.slice(3), 10) - Number.parseInt(b.id.slice(3), 10));
        for (const pin of outs) {
            if (finished || stepCounter.count >= MAX_FLOW_STEPS) return;
            follow(node, pin.id);
        }
    }

    function executeFlow(node) {
        if (stepCounter.count >= MAX_FLOW_STEPS) return;
        stepCounter.count += 1;
        switch (node.typeId) {
        case 'Sequence': executeSequence(node); return;
        case 'Group': {
            if (depth < 8 && typeof node.extensions?.subgraph === 'string' && node.extensions.subgraph.length > 0) {
                if (node._parsedSubgraph === undefined) {
                    try {
                        node._parsedSubgraph = JSON.parse(node.extensions.subgraph);
                    } catch {
                        node._parsedSubgraph = null;
                    }
                }
                if (node._parsedSubgraph && node._parsedSubgraph.kind === 'game_logic') {
                    evaluateGraph(node._parsedSubgraph, ctx, depth + 1, stepCounter);
                    cache.clear();
                }
            }
            follow(node, 'out');
            return;
        }
        case 'Branch':
            follow(node, parseBool(evalInput(node, 'condition', 'bool')) ? 'true' : 'false');
            return;
        case 'CompareFloat':
            follow(node, compareValues(parseFloatVal(evalInput(node, 'a', 'float')), parseFloatVal(evalInput(node, 'b', 'float')), param(node, 'comparison', 'greater')) ? 'true' : 'false');
            return;
        case 'CompareBool':
            follow(node, parseBool(evalInput(node, 'value', 'bool')) === parseBool(param(node, 'expected', 'true')) ? 'true' : 'false');
            return;
        case 'CompareInt':
            follow(node, compareValues(parseIntVal(evalInput(node, 'a', 'int')), parseIntVal(evalInput(node, 'b', 'int')), param(node, 'comparison', 'equal')) ? 'true' : 'false');
            return;
        case 'MoveToward': {
            const entity = evalEntity(node, 'entity');
            const target = parseVec3(evalInput(node, 'target', 'float3'));
            const speed = parseFloatVal(evalInput(node, 'speed', 'float'), 1);
            const radius = parseFloatVal(evalInput(node, 'arrivalRadius', 'float'), 0.05);
            const cur = ctx.getPosition(entity);
            const dx = target[0] - cur[0];
            const dy = target[1] - cur[1];
            const dz = target[2] - cur[2];
            const dist = Math.hypot(dx, dy, dz);
            if (dist <= radius) {
                ctx.setPosition(entity, target);
                follow(node, 'arrived');
            } else {
                const step = Math.min(dist, Math.max(0, speed) * ctx.delta);
                const k = step / dist;
                ctx.setPosition(entity, [cur[0] + dx * k, cur[1] + dy * k, cur[2] + dz * k]);
                follow(node, 'moving');
            }
            return;
        }
        case 'Finish':
            finished = true;
            return;
        default:
            executeAction(node);
            follow(node, 'out');
        }
    }

    function executeAction(node) {
        switch (node.typeId) {
        case 'SetVariable': {
            const varName = param(node, 'variableName', 'value');
            let valueType = 'string';
            const link = incoming.get(`${node.id}\x1fvalue`);
            if (link) {
                const src = nodesById.get(link.sourceNodeId);
                const pin = src?.pins?.find(p => p.id === link.sourcePin && p.direction === 'out');
                if (pin?.dataType) valueType = pin.dataType;
            }
            const val = evalInput(node, 'value', valueType, 'value');
            const store = ctx.globalNames.has(varName) ? ctx.globalVars : ctx.vars;
            if (valueType === 'float3') store.set(varName, formatVec3(parseVec3(val)));
            else if (typeof val === 'boolean') store.set(varName, val ? 'true' : 'false');
            else if (typeof val === 'number') store.set(varName, formatFloat(val));
            else store.set(varName, String(val ?? ''));
            // Subsequent flow steps in the same frame must observe the updated variable.
            cache.clear();
            break;
        }
        case 'PlaySound':
            ctx.audio.play(
                String(evalInput(node, 'clipGuid', 'string')),
                parseFloatVal(evalInput(node, 'volume', 'float'), 1),
                parseFloatVal(evalInput(node, 'pitch', 'float'), 1),
                parseBool(evalInput(node, 'loop', 'bool'), false),
            );
            break;
        case 'StopAllSounds':
            ctx.audio.stopAll();
            break;
        case 'SetPosition':
            ctx.setPosition(evalEntity(node, 'entity'), parseVec3(evalInput(node, 'position', 'float3')));
            break;
        case 'Translate': {
            const entity = evalEntity(node, 'entity');
            const cur = ctx.getPosition(entity);
            const delta = parseVec3(evalInput(node, 'delta', 'float3'));
            ctx.setPosition(entity, [cur[0] + delta[0], cur[1] + delta[1], cur[2] + delta[2]]);
            break;
        }
        case 'SetScale': {
            const entity = evalEntity(node, 'entity');
            if (entity) {
                const s = parseVec3(evalInput(node, 'scale', 'float3'));
                const sx = entity.scale.x < 0 ? -1 : 1;
                const sy = entity.scale.y < 0 ? -1 : 1;
                entity.scale.set(sx * s[0], sy * s[1], Math.max(0.0001, s[2]));
            }
            break;
        }
        case 'SetSpriteTint': {
            const entity = evalEntity(node, 'entity');
            if (entity?.material?.color) {
                const c = parseVec3(evalInput(node, 'color', 'float3'));
                const a = parseFloatVal(evalInput(node, 'alpha', 'float'), 1);
                entity.material.color.setRGB(c[0], c[1], c[2]);
                entity.material.opacity = a;
                entity.material.transparent = true;
            }
            break;
        }
        case 'SetSpriteFlip': {
            const entity = evalEntity(node, 'entity');
            if (entity) {
                const fx = parseBool(evalInput(node, 'flipX', 'bool'), false);
                const fy = parseBool(evalInput(node, 'flipY', 'bool'), false);
                entity.scale.x = (fx ? -1 : 1) * Math.abs(entity.scale.x || 1);
                entity.scale.y = (fy ? -1 : 1) * Math.abs(entity.scale.y || 1);
            }
            break;
        }
        case 'Rotate': {
            const entity = evalEntity(node, 'entity');
            if (entity) {
                const euler = parseVec3(evalInput(node, 'euler', 'float3'));
                const deg = Math.PI / 180;
                const q = new THREE.Quaternion().setFromEuler(new THREE.Euler(euler[0] * deg, euler[1] * deg, euler[2] * deg, 'YXZ'));
                entity.quaternion.premultiply(q);
            }
            break;
        }
        case 'SetEntityEnabled': {
            const entity = evalEntity(node, 'entity');
            if (entity) entity.visible = parseBool(evalInput(node, 'enabled', 'bool'), true);
            break;
        }
        case 'ShowPanel':
            ctx.showPanel(String(evalInput(node, 'panel', 'string')));
            break;
        case 'HidePanel':
            ctx.hidePanel(String(evalInput(node, 'panel', 'string')));
            break;
        case 'SetText':
            ctx.setText(String(evalInput(node, 'element', 'string')), String(evalInput(node, 'text', 'string')));
            break;
        case 'SetProgress':
            ctx.setProgress(String(evalInput(node, 'element', 'string')), parseFloatVal(evalInput(node, 'value', 'float')));
            break;
        case 'SetElementClass':
            ctx.setElementClass(
                String(evalInput(node, 'element', 'string')),
                String(evalInput(node, 'className', 'string')),
                parseBool(evalInput(node, 'enabled', 'bool'), true),
            );
            break;
        case 'Log':
            console.log('[GameLogic]', String(evalInput(node, 'message', 'string')));
            break;
        default:
            break;
        }
    }

    follow(entry, 'out');
    return true;
}

export function startGame({ scene, renderer, camera, entities }) {
    const byName = new Map();
    const graphRunners = [];
    const globalVars = new Map();
    const sortedEntities = [];
    const replicated = [];
    const audio = createAudioPlayer(data.audio ?? {});
    const pendingClickedButtons = new Set();
    let frameClickedButtons = new Set();
    const camRow = data.entities.find(row => row.id === data.cameraId && row.camera);
    const isPixelPerfectCam = Boolean(camRow?.camera?.pixelPerfect && camera.isOrthographicCamera);
    const uiOverlay = mountUiDocuments(data.entities, data.fonts ?? [], isPixelPerfectCam, id => pendingClickedButtons.add(id));
    let lastCanvasW = -1;
    let lastCanvasH = -1;
    let lastCamTop = NaN;
    const applyPixelGridScale = () => {
        if (!isPixelPerfectCam) return;
        const canvasEl = renderer.domElement;
        if (!canvasEl.clientWidth || !canvasEl.clientHeight) return;
        const dpr = (typeof window !== 'undefined' && window.devicePixelRatio) ? window.devicePixelRatio : 1;
        const ppu = camRow.camera.pixelsPerUnit ?? 32;
        const worldHeightPx = Math.max(1, (camera.top - camera.bottom) * ppu);
        const rawScale = canvasEl.clientHeight / worldHeightPx;
        // Snap 1 game pixel to an exact integer count of physical device pixels — zero blur!
        const snappedCssPx = Math.max(1, Math.round(rawScale * dpr)) / dpr;
        for (const root of uiOverlay.roots) {
            root.style.setProperty('--lucia-px', `${snappedCssPx}px`);
        }
        lastCanvasW = canvasEl.clientWidth;
        lastCanvasH = canvasEl.clientHeight;
        lastCamTop = camera.top;
    };
    applyPixelGridScale();
    if (typeof window !== 'undefined') window.addEventListener('resize', applyPixelGridScale);

    for (const row of data.entities) {
        const object = entities.get(row.id);
        if (!object) continue;
        byName.set(row.id, object);
        if (row.name) byName.set(row.name, object);
        if (row.sorting?.sortByY) {
            sortedEntities.push({ object, baseOrder: row.sorting.orderInLayer ?? 0 });
        }
        if (row.netIdentity) {
            replicated.push({ row, object, lastSent: '' });
        }
        if (row.gameLogic) {
            const vars = new Map();
            const globalNames = new Set();
            for (const v of row.gameLogic.model.variables ?? []) {
                if (v.global) {
                    globalNames.add(v.name);
                    if (!globalVars.has(v.name)) globalVars.set(v.name, String(v.value ?? ''));
                } else {
                    vars.set(v.name, String(v.value ?? ''));
                }
            }
            graphRunners.push({
                row,
                object,
                vars,
                globalNames,
                started: false,
            });
        }
    }

    // Input state
    const keysDown = new Set();
    const keysPressed = new Set();
    const prevGamepadButtons = [0, 0, 0, 0];
    const currGamepadButtons = [0, 0, 0, 0];
    const pointerNdc = new THREE.Vector2();
    const raycaster = new THREE.Raycaster();
    const plane = new THREE.Plane();
    const hitPoint = new THREE.Vector3();
    let pointerValid = false;
    let leftDown = false;
    let rightDown = false;
    let leftClick = false;
    let rightClick = false;
    let leftRelease = false;

    const canvas = renderer.domElement;
    const updatePointer = event => {
        const rect = canvas.getBoundingClientRect();
        if (rect.width <= 0 || rect.height <= 0) return;
        pointerNdc.x = ((event.clientX - rect.left) / rect.width) * 2 - 1;
        pointerNdc.y = -((event.clientY - rect.top) / rect.height) * 2 + 1;
        pointerValid = true;
    };
    const onPointerMove = event => updatePointer(event);
    const onPointerDown = event => {
        audio.unlock();
        updatePointer(event);
        if (event.button === 0) { leftDown = true; leftClick = true; }
        if (event.button === 2) { rightDown = true; rightClick = true; }
    };
    const onPointerUp = event => {
        if (event.button === 0) {
            updatePointer(event);
            leftDown = false;
            leftRelease = true;
        }
        if (event.button === 2) rightDown = false;
    };
    const onContextMenu = event => event.preventDefault();
    const onKeyDown = event => {
        audio.unlock();
        const key = normalizeKeyName(event.key);
        if (!keysDown.has(key)) keysPressed.add(key);
        keysDown.add(key);
    };
    const onKeyUp = event => {
        keysDown.delete(normalizeKeyName(event.key));
    };

    canvas.addEventListener('pointermove', onPointerMove);
    window.addEventListener('pointermove', onPointerMove);
    canvas.addEventListener('pointerdown', onPointerDown);
    window.addEventListener('pointerup', onPointerUp);
    canvas.addEventListener('contextmenu', onContextMenu);
    window.addEventListener('keydown', onKeyDown);
    window.addEventListener('keyup', onKeyUp);

    // Multiplayer: WebSocket gateway via ?session=ws://... or room-scoped BroadcastChannel 1v1 PvP.
    const params = new URLSearchParams(globalThis.location?.search ?? '');
    const sessionUrl = params.get('session');
    const rawRoom = (params.get('room') ?? 'SUNVALE').toUpperCase().replace(/[^A-Z0-9]/g, '').slice(0, 10);
    const room = rawRoom || 'SUNVALE';
    const sideParam = (params.get('side') ?? '').toLowerCase();
    const netSession = sessionUrl ? connectLuciaSession(sessionUrl) : null;
    if (netSession) {
        for (const item of replicated) {
            netSession.bind(item.row.netIdentity.netId, item.object);
        }
    }

    const roomLabelEl = uiOverlay.byId.get('mp-room-label');
    if (roomLabelEl) roomLabelEl.textContent = `ROOM: ${room}`;

    if (sideParam === 'red') {
        globalVars.set('PvpMode', 'true');
        globalVars.set('LocalTeam', '2');
        globalVars.set('NetRoomState', '2');
        globalVars.set('SelRaider', 'true');
        globalVars.set('SelBrute', 'false');
        globalVars.set('SelHexwisp', 'false');
        globalVars.set('SelBuilding', '0');
    } else if (sideParam === 'blue') {
        globalVars.set('PvpMode', 'true');
        globalVars.set('LocalTeam', '1');
        globalVars.set('NetRoomState', '1');
        globalVars.set('SelKnight', 'true');
        globalVars.set('SelBuilding', '0');
    }

    const openP2Btn = uiOverlay.byId.get('btn-mp-open-p2');
    const onOpenP2Click = () => {
        if (!parseBool(globalVars.get('PvpMode'), false)) {
            globalVars.set('PvpMode', 'true');
            globalVars.set('LocalTeam', '1');
            globalVars.set('NetRoomState', '1');
            globalVars.set('LobbyOpen', 'false');
            globalVars.set('SelKnight', 'true');
            globalVars.set('SelBuilding', '0');
        }
        if (typeof window !== 'undefined' && typeof globalThis.location !== 'undefined') {
            const p2Url = new URL(globalThis.location.href);
            p2Url.searchParams.set('room', room);
            p2Url.searchParams.set('side', 'red');
            window.open(p2Url.toString(), '_blank');
        }
    };
    if (openP2Btn) openP2Btn.addEventListener('click', onOpenP2Click);

    const SYNC_GLOBALS = [
        'Gold', 'RedGold', 'KnightHP', 'ArcherHP', 'HarvesterHP', 'VanguardHP',
        'TowerHP', 'KeepHP', 'RaiderHP', 'BruteHP', 'HexwispHP', 'FortressHP',
        'TowerState', 'TowerBuildTimer', 'TrainTimer', 'RedTrainTimer',
        'ForgeLevel', 'RedForgeLevel', 'GameResult', 'OrderPingTimer',
        'OrderPingHostile', 'PvpMode', 'WaveNumber',
    ];
    const SYNC_ENTITIES = [
        'Guard Tower', 'Build Pad', 'Rally Flag', 'Order Ping',
        'Arrow Bolt', 'Tower Bolt', 'Keep Bolt', 'Enemy Bolt', 'Hex Bolt',
        'Hit Spark', 'Explosion FX',
        'Shadow Keep', 'Shadow Fortress', 'Shadow Mine', 'Shadow Tower',
        'Shadow Knight', 'Shadow Archer', 'Shadow Harvester', 'Shadow Vanguard',
        'Shadow Raider', 'Shadow Brute', 'Shadow Hexwisp',
        'HP Bg Knight', 'HP Fill Knight', 'HP Bg Archer', 'HP Fill Archer',
        'HP Bg Harvester', 'HP Fill Harvester', 'HP Bg Vanguard', 'HP Fill Vanguard',
        'HP Bg Tower', 'HP Fill Tower', 'HP Bg Keep', 'HP Fill Keep',
        'HP Bg Raider', 'HP Fill Raider', 'HP Bg Brute', 'HP Fill Brute',
        'HP Bg Hexwisp', 'HP Fill Hexwisp', 'HP Bg Fortress', 'HP Fill Fortress',
    ];
    const BLUE_ONLY_GRAPHS = new Set([
        'RTSCombat.graph', 'RTSHarvesterAI.graph', 'RTSProduction.graph', 'RTSWaveAI.graph',
        'EnemyPatrol.graph', 'EnemyGuard.graph', 'EnemyCaster.graph',
    ]);

    const peerId = Math.random().toString(36).slice(2);
    const channel = (!netSession && typeof BroadcastChannel !== 'undefined' && replicated.length > 0)
        ? new BroadcastChannel(`lucia-standalone-sync:${room}`)
        : null;
    const remoteTargets = new Map();
    const remoteEntityTargets = new Map();
    let peerConnected = false;
    let lastHelloSent = 0;
    let lastStateSent = 0;
    let lastRedCmdSig = '';
    if (channel) {
        channel.addEventListener('message', event => {
            const msg = event.data;
            if (!msg || msg.peerId === peerId) return;
            const localTeam = parseIntVal(globalVars.get('LocalTeam'), 0);
            if (msg.type === 'hello' && msg.role === 'red' && localTeam === 1) {
                peerConnected = true;
                globalVars.set('NetRoomState', '3');
                channel.postMessage({ type: 'welcome', peerId, role: 'blue' });
            } else if (msg.type === 'welcome' && msg.role === 'blue' && localTeam === 2) {
                peerConnected = true;
                globalVars.set('NetRoomState', '3');
            } else if (msg.type === 'red_cmd' && localTeam === 1) {
                peerConnected = true;
                globalVars.set('NetRoomState', '3');
                if (msg.targets?.raider) globalVars.set('RaiderTarget', msg.targets.raider);
                if (msg.targets?.brute) globalVars.set('BruteTarget', msg.targets.brute);
                if (msg.targets?.hexwisp) globalVars.set('HexwispTarget', msg.targets.hexwisp);
                if (msg.focus !== undefined) globalVars.set('RedFocusBlue', String(msg.focus));
                if (msg.train) {
                    const rt = parseFloatVal(globalVars.get('RedTrainTimer'), 0);
                    const rg = parseFloatVal(globalVars.get('RedGold'), 0);
                    if (rt <= 0 && rg >= 85) {
                        globalVars.set('RedGold', String(rg - 85));
                        const rDead = parseFloatVal(globalVars.get('RaiderHP'), 0) <= 0
                            || parseFloatVal(globalVars.get('BruteHP'), 0) <= 0
                            || parseFloatVal(globalVars.get('HexwispHP'), 0) <= 0;
                        if (rDead) {
                            globalVars.set('RedTrainTimer', '2.5');
                        } else {
                            globalVars.set('RaiderHP', '110');
                            globalVars.set('BruteHP', '140');
                            globalVars.set('HexwispHP', '90');
                            globalVars.set('FortressHP', String(Math.min(240, parseFloatVal(globalVars.get('FortressHP'), 0) + 40)));
                        }
                    }
                }
                if (msg.forge) {
                    const rf = parseIntVal(globalVars.get('RedForgeLevel'), 0);
                    const rg = parseFloatVal(globalVars.get('RedGold'), 0);
                    if (rf === 0 && rg >= 150) {
                        globalVars.set('RedGold', String(rg - 150));
                        globalVars.set('RedForgeLevel', '1');
                    }
                }
                if (msg.reset) {
                    globalVars.set('HudCmdReset', 'true');
                }
            } else if (msg.type === 'state' && localTeam === 2) {
                peerConnected = true;
                globalVars.set('NetRoomState', '3');
                if (msg.globals) {
                    for (const [k, v] of Object.entries(msg.globals)) {
                        globalVars.set(k, String(v));
                    }
                }
                if (msg.replicated) {
                    for (const [netIdStr, entry] of Object.entries(msg.replicated)) {
                        remoteTargets.set(Number(netIdStr), entry);
                    }
                }
                if (msg.entities) {
                    for (const [name, entry] of Object.entries(msg.entities)) {
                        remoteEntityTargets.set(name, entry);
                    }
                }
            } else if (msg.type === 'transform' && localTeam === 0) {
                remoteTargets.set(msg.netId, { pos: msg.pos, visible: msg.visible });
            }
        });
    }

    function pollGamepads() {
        const pads = navigator.getGamepads?.() ?? [];
        for (let i = 0; i < 4; ++i) {
            prevGamepadButtons[i] = currGamepadButtons[i];
            let mask = 0;
            const pad = pads[i];
            if (pad?.buttons) {
                for (let b = 0; b < Math.min(31, pad.buttons.length); ++b) {
                    if (pad.buttons[b]?.pressed) mask |= (1 << b);
                }
            }
            currGamepadButtons[i] = mask;
        }
        return pads;
    }

    let elapsed = 0;
    let lastTime = performance.now();

    function makeContext(runner, dt, pads) {
        return {
            self: runner.object,
            vars: runner.vars,
            globalVars,
            globalNames: runner.globalNames,
            elapsed,
            delta: dt,
            audio,
            showPanel(id) {
                const el = uiOverlay.byId.get(id);
                if (!el) return;
                el.classList.remove('hidden');
                el.style.display = '';
                el.style.visibility = 'visible';
            },
            hidePanel(id) {
                const el = uiOverlay.byId.get(id);
                if (!el) return;
                el.style.display = 'none';
            },
            setText(id, text) {
                const el = uiOverlay.byId.get(id);
                if (!el) return;
                const next = String(text ?? '');
                if (el.textContent !== next) el.textContent = next;
            },
            setProgress(id, value) {
                const el = uiOverlay.byId.get(id);
                if (!el) return;
                const fill = el.querySelector('.progress-bar-fill');
                if (!fill) return;
                const maxVal = parseFloatVal(el.dataset.max, 1);
                const pct = maxVal > 0 ? Math.max(0, Math.min(100, (value / maxVal) * 100)) : 0;
                const nextWidth = `${pct.toFixed(2)}%`;
                if (fill.style.width !== nextWidth) fill.style.width = nextWidth;
            },
            setElementClass(id, className, enabled) {
                const el = uiOverlay.byId.get(id);
                if (!el || !className) return;
                const desired = Boolean(enabled);
                if (el.classList.contains(className) !== desired) {
                    el.classList.toggle(className, desired);
                }
            },
            wasButtonClicked(id) {
                return frameClickedButtons.has(id);
            },
            findEntityByName: name => byName.get(name) ?? null,
            // Convert between Lucia (+Z into screen) and Three.js (-Z into screen).
            getPosition: obj => obj ? [obj.position.x, obj.position.y, -obj.position.z] : [0, 0, 0],
            setPosition: (obj, pos) => {
                if (!obj) return;
                obj.position.set(pos[0], pos[1], -pos[2]);
            },
            getPointerWorldPos(planeAxis, planeOffset) {
                if (!pointerValid) {
                    return { worldPosition: [0, 0, 0], leftClick: false, rightClick: false, leftDown: false, rightDown: false, leftRelease: false };
                }
                raycaster.setFromCamera(pointerNdc, camera);
                if (String(planeAxis).toUpperCase() === 'XZ') {
                    plane.set(new THREE.Vector3(0, 1, 0), -planeOffset);
                } else {
                    // Lucia XY plane at Z = planeOffset maps to Three.js Z = -planeOffset.
                    plane.set(new THREE.Vector3(0, 0, 1), planeOffset);
                }
                const hit = raycaster.ray.intersectPlane(plane, hitPoint);
                return {
                    worldPosition: hit ? [hit.x, hit.y, -hit.z] : [0, 0, 0],
                    leftClick: Boolean(hit && leftClick),
                    rightClick: Boolean(hit && rightClick),
                    leftDown: Boolean(hit && leftDown),
                    rightDown: Boolean(hit && rightDown),
                    leftRelease: Boolean(hit && leftRelease),
                };
            },
            isKeyPressed(key, mode) {
                const normalized = normalizeKeyName(key);
                if (String(mode).toLowerCase() === 'held') return keysDown.has(normalized);
                return keysPressed.has(normalized);
            },
            getGamepadAxis(index, axis) {
                if (index < 0 || index >= 4) return 0;
                const pad = pads[index];
                if (!pad) return 0;
                const upper = String(axis ?? '').toUpperCase();
                let raw = 0;
                if (upper === 'LEFTX') raw = pad.axes?.[0] ?? 0;
                else if (upper === 'LEFTY') raw = -(pad.axes?.[1] ?? 0);
                else if (upper === 'RIGHTX') raw = pad.axes?.[2] ?? 0;
                else if (upper === 'RIGHTY') raw = -(pad.axes?.[3] ?? 0);
                else if (upper === 'LEFTTRIGGER' || upper === 'LT') raw = pad.buttons?.[6]?.value ?? 0;
                else if (upper === 'RIGHTTRIGGER' || upper === 'RT') raw = pad.buttons?.[7]?.value ?? 0;
                return Math.abs(raw) < GAMEPAD_DEADZONE ? 0 : raw;
            },
            isGamepadButton(index, button, mode) {
                if (index < 0 || index >= 4) return false;
                const bit = GAMEPAD_BUTTON_INDICES[String(button ?? '').toUpperCase()];
                if (bit === undefined) return false;
                const mask = 1 << bit;
                const down = (currGamepadButtons[index] & mask) !== 0;
                if (String(mode).toLowerCase() === 'held') return down;
                const wasDown = (prevGamepadButtons[index] & mask) !== 0;
                return down && !wasDown;
            },
        };
    }

    renderer.setAnimationLoop(() => {
        const now = performance.now();
        const dt = Math.min(0.1, Math.max(0, (now - lastTime) / 1000));
        lastTime = now;
        elapsed += dt;

        if (isPixelPerfectCam &&
            (canvas.clientWidth !== lastCanvasW || canvas.clientHeight !== lastCanvasH || camera.top !== lastCamTop)) {
            applyPixelGridScale();
        }
        const pads = pollGamepads();
        const serverConnected = netSession?.state === 'connected';
        frameClickedButtons = new Set(pendingClickedButtons);
        pendingClickedButtons.clear();

        if (serverConnected) {
            netSession.update(dt);
        }

        const localTeamNow = parseIntVal(globalVars.get('LocalTeam'), 0);
        const pvpNow = parseBool(globalVars.get('PvpMode'), false);
        const isRedGuestConnected = pvpNow && localTeamNow === 2 && peerConnected;

        if (channel && pvpNow && localTeamNow === 2 && !peerConnected && now - lastHelloSent > 750) {
            lastHelloSent = now;
            channel.postMessage({ type: 'hello', peerId, role: 'red' });
        }

        const pendingRedTrain = isRedGuestConnected && (keysPressed.has('B') || frameClickedButtons.has('btn-reinforce'));
        const pendingRedForge = isRedGuestConnected && (keysPressed.has('U') || frameClickedButtons.has('btn-upgrade-forge'));
        const pendingRedReset = isRedGuestConnected && (keysPressed.has('R') || frameClickedButtons.has('btn-reset') || frameClickedButtons.has('btn-play-again'));

        for (const runner of graphRunners) {
            if (serverConnected && runner.row.netIdentity && runner.row.netIdentity.authority === 0) {
                continue;
            }
            const gPath = runner.row.gameLogic?.path ?? '';
            const gName = gPath.split('/').pop() ?? '';
            if (isRedGuestConnected && (BLUE_ONLY_GRAPHS.has(gName) || gName === 'RTSCommander.graph')) {
                // Keep Lobby / Solo switch reachable from Red Guest tab
                if (gName === 'RTSCommander.graph' && (keysPressed.has('M') || frameClickedButtons.has('btn-mp'))) {
                    globalVars.set('LobbyOpen', parseBool(globalVars.get('LobbyOpen'), false) ? 'false' : 'true');
                }
                if (gName === 'RTSCommander.graph' && frameClickedButtons.has('btn-mp-close')) {
                    globalVars.set('LobbyOpen', 'false');
                }
                if (gName === 'RTSCommander.graph' && frameClickedButtons.has('btn-mp-solo')) {
                    globalVars.set('PvpMode', 'false');
                    globalVars.set('LocalTeam', '0');
                    globalVars.set('NetRoomState', '0');
                    globalVars.set('LobbyOpen', 'false');
                    peerConnected = false;
                }
                if (gName === 'RTSCommander.graph' && frameClickedButtons.has('btn-mp-host')) {
                    globalVars.set('PvpMode', 'true');
                    globalVars.set('LocalTeam', '1');
                    globalVars.set('NetRoomState', '1');
                    globalVars.set('LobbyOpen', 'false');
                    peerConnected = false;
                }
                continue;
            }
            const ctx = makeContext(runner, dt, pads);
            if (!runner.started) {
                runner.started = true;
                if (runner.row.gameLogic.runOnStart) evaluateGraph(runner.row.gameLogic.model, ctx);
            } else if (runner.row.gameLogic.runOnUpdate) {
                evaluateGraph(runner.row.gameLogic.model, ctx);
            }
        }

        if (channel && pvpNow && localTeamNow === 1 && now - lastStateSent >= 50) {
            lastStateSent = now;
            const globalsOut = {};
            for (const k of SYNC_GLOBALS) {
                if (globalVars.has(k)) globalsOut[k] = globalVars.get(k);
            }
            const replicatedOut = {};
            for (const item of replicated) {
                replicatedOut[item.row.netIdentity.netId] = {
                    pos: [
                        Number(item.object.position.x.toFixed(3)),
                        Number(item.object.position.y.toFixed(3)),
                        Number(item.object.position.z.toFixed(3)),
                    ],
                    visible: item.object.visible,
                };
            }
            const entitiesOut = {};
            for (const name of SYNC_ENTITIES) {
                const obj = byName.get(name);
                if (!obj) continue;
                entitiesOut[name] = {
                    pos: [Number(obj.position.x.toFixed(3)), Number(obj.position.y.toFixed(3)), Number(obj.position.z.toFixed(3))],
                    scale: [Number(obj.scale.x.toFixed(3)), Number(obj.scale.y.toFixed(3)), Number(obj.scale.z.toFixed(3))],
                    visible: obj.visible,
                };
            }
            channel.postMessage({ type: 'state', peerId, globals: globalsOut, replicated: replicatedOut, entities: entitiesOut });
        } else if (channel && isRedGuestConnected) {
            const targets = {
                raider: globalVars.get('RaiderTarget') ?? '',
                brute: globalVars.get('BruteTarget') ?? '',
                hexwisp: globalVars.get('HexwispTarget') ?? '',
            };
            const focus = globalVars.get('RedFocusBlue') ?? '0';
            const sig = `${targets.raider}|${targets.brute}|${targets.hexwisp}|${focus}`;
            if (sig !== lastRedCmdSig || pendingRedTrain || pendingRedForge || pendingRedReset) {
                lastRedCmdSig = sig;
                channel.postMessage({
                    type: 'red_cmd', peerId, targets, focus,
                    train: pendingRedTrain, forge: pendingRedForge, reset: pendingRedReset,
                });
            }
            const blend = 1 - Math.exp(-20 * dt);
            for (const item of replicated) {
                const remote = remoteTargets.get(item.row.netIdentity.netId);
                if (!remote) continue;
                item.object.position.x += (remote.pos[0] - item.object.position.x) * blend;
                item.object.position.y += (remote.pos[1] - item.object.position.y) * blend;
                item.object.position.z += (remote.pos[2] - item.object.position.z) * blend;
                item.object.visible = Boolean(remote.visible);
            }
            for (const [name, entry] of remoteEntityTargets) {
                const obj = byName.get(name);
                if (!obj) continue;
                obj.position.set(entry.pos[0], entry.pos[1], entry.pos[2]);
                obj.scale.set(entry.scale[0], entry.scale[1], entry.scale[2]);
                obj.visible = Boolean(entry.visible);
            }
        } else if (channel && !pvpNow) {
            const blend = 1 - Math.exp(-18 * dt);
            for (const item of replicated) {
                const netId = item.row.netIdentity.netId;
                const pos = [
                    Number(item.object.position.x.toFixed(3)),
                    Number(item.object.position.y.toFixed(3)),
                    Number(item.object.position.z.toFixed(3)),
                ];
                const sig = `${pos[0]},${pos[1]},${pos[2]},${item.object.visible ? 1 : 0}`;
                if (sig !== item.lastSent) {
                    item.lastSent = sig;
                    channel.postMessage({ type: 'transform', peerId, netId, pos, visible: item.object.visible });
                    remoteTargets.delete(netId);
                } else if (remoteTargets.has(netId)) {
                    const remote = remoteTargets.get(netId);
                    item.object.position.x += (remote.pos[0] - item.object.position.x) * blend;
                    item.object.position.y += (remote.pos[1] - item.object.position.y) * blend;
                    item.object.position.z += (remote.pos[2] - item.object.position.z) * blend;
                    item.object.visible = remote.visible;
                    item.lastSent = `${Number(item.object.position.x.toFixed(3))},${Number(item.object.position.y.toFixed(3))},${Number(item.object.position.z.toFixed(3))},${item.object.visible ? 1 : 0}`;
                }
            }
        }

        for (const item of sortedEntities) {
            item.object.renderOrder = item.baseOrder * 100 - Math.round(item.object.position.y * 10);
        }

        leftClick = false;
        rightClick = false;
        leftRelease = false;
        keysPressed.clear();
        renderer.render(scene, camera);
    });

    window.addEventListener('pagehide', () => {
        renderer.setAnimationLoop(null);
        canvas.removeEventListener('pointermove', onPointerMove);
        window.removeEventListener('pointermove', onPointerMove);
        canvas.removeEventListener('pointerdown', onPointerDown);
        window.removeEventListener('pointerup', onPointerUp);
        window.removeEventListener('resize', applyPixelGridScale);
        canvas.removeEventListener('contextmenu', onContextMenu);
        window.removeEventListener('keydown', onKeyDown);
        window.removeEventListener('keyup', onKeyUp);
        if (openP2Btn) openP2Btn.removeEventListener('click', onOpenP2Click);
        audio.stopAll();
        uiOverlay.dispose();
        netSession?.close();
        channel?.close();
    });
}
