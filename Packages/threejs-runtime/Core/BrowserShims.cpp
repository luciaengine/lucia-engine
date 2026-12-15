#include "BrowserShims.h"

#include "QuickJsRuntime.h"

#include "Logger/Logger.h"

#include <stb_image.h>

#include <algorithm>
#include <cstring>
#include <fstream>
#include <random>
#include <string_view>

namespace GameEngine::ThreeJsRuntime
{

namespace
{

constexpr size_t kMaxRecordedLogs = 256;

const char* kDomShimScript = R"JS(
(function(global) {
    class EventTargetShim {
        constructor() { this._listeners = new Map(); }
        addEventListener(type, listener, options) {
            if (typeof listener !== 'function') return;
            const capture = typeof options === 'boolean' ? options : Boolean(options && options.capture);
            let list = this._listeners.get(type);
            if (!list) { list = []; this._listeners.set(type, list); }
            if (!list.some((e) => e.listener === listener && e.capture === capture)) {
                list.push({ listener, capture, once: Boolean(options && options.once) });
            }
        }
        removeEventListener(type, listener, options) {
            const list = this._listeners.get(type);
            if (!list) return;
            const capture = typeof options === 'boolean' ? options : Boolean(options && options.capture);
            const idx = list.findIndex((e) => e.listener === listener && e.capture === capture);
            if (idx >= 0) list.splice(idx, 1);
        }
        dispatchEvent(event) {
            if (!event || !event.type) return true;
            event.target = event.target ?? this;
            event.currentTarget = this;
            event.preventDefault = event.preventDefault ?? (() => {});
            event.stopPropagation = event.stopPropagation ?? (() => {});
            const list = this._listeners.get(event.type);
            if (!list) return true;
            for (const entry of [...list]) {
                if (entry.once) this.removeEventListener(event.type, entry.listener, entry.capture);
                entry.listener.call(this, event);
            }
            return !event.defaultPrevented;
        }
    }

    class TextEncoderShim {
        encode(text = '') { return __luciaUtf8Encode(String(text)); }
    }

    class TextDecoderShim {
        decode(input) {
            if (!input) return '';
            if (input instanceof ArrayBuffer) return __luciaUtf8Decode(new Uint8Array(input));
            if (ArrayBuffer.isView(input)) {
                return __luciaUtf8Decode(new Uint8Array(input.buffer, input.byteOffset, input.byteLength));
            }
            return '';
        }
    }

    class BlobShim {
        constructor(parts = [], options = {}) {
            this.type = String(options.type || '');
            const chunks = [];
            let total = 0;
            for (const part of parts) {
                let bytes;
                if (part instanceof Uint8Array) bytes = part;
                else if (ArrayBuffer.isView(part)) bytes = new Uint8Array(part.buffer, part.byteOffset, part.byteLength);
                else if (part instanceof ArrayBuffer) bytes = new Uint8Array(part);
                else bytes = __luciaUtf8Encode(String(part));
                chunks.push(bytes);
                total += bytes.byteLength;
            }
            this._bytes = new Uint8Array(total);
            let offset = 0;
            for (const c of chunks) {
                this._bytes.set(c, offset);
                offset += c.byteLength;
            }
            this.size = total;
        }
        async arrayBuffer() { return this._bytes.slice().buffer; }
        async text() { return __luciaUtf8Decode(this._bytes); }
    }

    class URLShim {
        constructor(input, base) {
            const raw = String(input);
            if (raw.startsWith('blob:') || raw.startsWith('data:')) {
                this.href = raw;
                this.protocol = raw.slice(0, raw.indexOf(':') + 1);
                this.origin = 'null';
                this.pathname = raw;
                this.search = '';
                this.hash = '';
                return;
            }
            const hashIdx = raw.indexOf('#');
            this.hash = hashIdx >= 0 ? raw.slice(hashIdx) : '';
            const noHash = hashIdx >= 0 ? raw.slice(0, hashIdx) : raw;
            const qIdx = noHash.indexOf('?');
            this.search = qIdx >= 0 ? noHash.slice(qIdx) : '';
            let pathPart = qIdx >= 0 ? noHash.slice(0, qIdx) : noHash;
            if (base && !pathPart.startsWith('file://') && !pathPart.startsWith('http://') && !pathPart.startsWith('https://') && !pathPart.startsWith('/')) {
                const baseHref = typeof base === 'string' ? base : (base.href || String(base));
                const baseClean = baseHref.split(/[?#]/)[0];
                const lastSlash = baseClean.lastIndexOf('/');
                const prefix = lastSlash >= 0 ? baseClean.slice(0, lastSlash + 1) : '';
                pathPart = prefix + pathPart;
            }
            const schemeMatch = pathPart.match(/^([a-zA-Z][a-zA-Z0-9+.-]*:\/\/[^/]*)(.*)$/);
            if (schemeMatch) {
                this.origin = schemeMatch[1];
                this.protocol = this.origin.slice(0, this.origin.indexOf(':') + 1);
                pathPart = schemeMatch[2] || '/';
            } else {
                this.origin = 'file://';
                this.protocol = 'file:';
            }
            const parts = pathPart.split('/');
            const norm = [];
            for (const seg of parts) {
                if (!seg || seg === '.') continue;
                if (seg === '..') { if (norm.length > 0) norm.pop(); }
                else norm.push(seg);
            }
            this.pathname = (pathPart.startsWith('/') ? '/' : '') + norm.join('/');
            this.href = (this.origin === 'file://' ? 'file://' : this.origin) + this.pathname + this.search + this.hash;
        }
        toString() { return this.href; }
        static createObjectURL(blob) {
            const bytes = blob && blob._bytes ? blob._bytes : new Uint8Array(0);
            return __luciaCreateObjectUrl(bytes);
        }
        static revokeObjectURL(url) { __luciaRevokeObjectUrl(String(url)); }
    }

    class URLSearchParamsShim {
        constructor(init = '') {
            this._entries = [];
            if (typeof init === 'string') {
                const raw = init.startsWith('?') ? init.slice(1) : init;
                if (raw.length > 0) {
                    for (const part of raw.split('&')) {
                        if (!part) continue;
                        const eq = part.indexOf('=');
                        const k = decodeURIComponent((eq >= 0 ? part.slice(0, eq) : part).replace(/\+/g, ' '));
                        const v = decodeURIComponent((eq >= 0 ? part.slice(eq + 1) : '').replace(/\+/g, ' '));
                        this._entries.push([k, v]);
                    }
                }
            } else if (Array.isArray(init)) {
                for (const item of init) {
                    if (item && item.length >= 2) this._entries.push([String(item[0]), String(item[1])]);
                }
            } else if (init && typeof init === 'object') {
                for (const [k, v] of Object.entries(init)) this._entries.push([String(k), String(v)]);
            }
        }
        get(name) {
            const key = String(name);
            const found = this._entries.find(([k]) => k === key);
            return found ? found[1] : null;
        }
        getAll(name) {
            const key = String(name);
            return this._entries.filter(([k]) => k === key).map(([, v]) => v);
        }
        has(name) {
            const key = String(name);
            return this._entries.some(([k]) => k === key);
        }
        set(name, value) {
            const key = String(name);
            const val = String(value);
            let replaced = false;
            const next = [];
            for (const entry of this._entries) {
                if (entry[0] === key) {
                    if (!replaced) { next.push([key, val]); replaced = true; }
                } else {
                    next.push(entry);
                }
            }
            if (!replaced) next.push([key, val]);
            this._entries = next;
        }
        delete(name) {
            const key = String(name);
            this._entries = this._entries.filter(([k]) => k !== key);
        }
        toString() {
            return this._entries.map(([k, v]) => `${encodeURIComponent(k)}=${encodeURIComponent(v)}`).join('&');
        }
        [Symbol.iterator]() { return this._entries[Symbol.iterator](); }
    }

    class HTMLElementShim extends EventTargetShim {
        constructor(tagName = 'div') {
            super();
            this.tagName = String(tagName).toUpperCase();
            this.nodeName = this.tagName;
            this.id = '';
            this.hidden = false;
            this.checked = true;
            this.textContent = '';
            this.innerText = '';
            this.dataset = {};
            this._attributes = new Map();
            this.style = { width: '', height: '', touchAction: '' };
            this._classes = new Set();
            const classes = this._classes;
            this.classList = {
                add(...tokens) { for (const t of tokens) classes.add(String(t)); },
                remove(...tokens) { for (const t of tokens) classes.delete(String(t)); },
                toggle(token, force) {
                    const key = String(token);
                    if (force === undefined) {
                        if (classes.has(key)) { classes.delete(key); return false; }
                        classes.add(key);
                        return true;
                    }
                    if (force) { classes.add(key); return true; }
                    classes.delete(key);
                    return false;
                },
                contains(token) { return classes.has(String(token)); },
            };
            this.children = [];
            this.ownerDocument = null;
            this.parentNode = null;
            this.parentElement = null;
        }
        getRootNode() { return this.ownerDocument || global.document; }
        appendChild(child) {
            if (child && typeof child === 'object') {
                child.parentNode = this;
                child.parentElement = this;
                this.children.push(child);
            }
            return child;
        }
        setPointerCapture() {}
        releasePointerCapture() {}
        contains() { return false; }
        focus() {}
        blur() {}
        setAttribute(k, v) { this._attributes.set(String(k), String(v)); }
        getAttribute(k) { return this._attributes.get(String(k)) ?? null; }
        removeAttribute(k) { this._attributes.delete(String(k)); }
        remove() {
            if (this.parentNode && Array.isArray(this.parentNode.children)) {
                const idx = this.parentNode.children.indexOf(this);
                if (idx >= 0) this.parentNode.children.splice(idx, 1);
            }
            this.parentNode = null;
            this.parentElement = null;
        }
    }

    class Canvas2DContextShim {
        constructor(canvas) {
            this.canvas = canvas;
            this.fillStyle = '#000000';
            this.strokeStyle = '#000000';
            this.font = '10px sans-serif';
            this.textAlign = 'start';
            this.textBaseline = 'alphabetic';
            this.lineWidth = 1;
            this.globalAlpha = 1;
            this._stack = [];
        }
        _ensureRgba() {
            const w = Math.max(1, this.canvas.width | 0);
            const h = Math.max(1, this.canvas.height | 0);
            const need = w * h * 4;
            if (!this.canvas.__luciaRgba || this.canvas.__luciaRgba.length !== need) {
                this.canvas.__luciaRgba = new Uint8Array(need);
            }
            return { w, h, data: this.canvas.__luciaRgba };
        }
        _parseColor(style) {
            const s = String(style || '#000').trim();
            if (s.startsWith('#')) {
                const hex = s.slice(1);
                if (hex.length === 3 || hex.length === 4) {
                    const r = parseInt(hex[0] + hex[0], 16) || 0;
                    const g = parseInt(hex[1] + hex[1], 16) || 0;
                    const b = parseInt(hex[2] + hex[2], 16) || 0;
                    const a = hex.length === 4 ? (parseInt(hex[3] + hex[3], 16) || 0) : 255;
                    return [r, g, b, a];
                }
                if (hex.length === 6 || hex.length === 8) {
                    const r = parseInt(hex.slice(0, 2), 16) || 0;
                    const g = parseInt(hex.slice(2, 4), 16) || 0;
                    const b = parseInt(hex.slice(4, 6), 16) || 0;
                    const a = hex.length === 8 ? (parseInt(hex.slice(6, 8), 16) || 0) : 255;
                    return [r, g, b, a];
                }
            }
            const m = s.match(/rgba?\(\s*([\d.]+)\s*,\s*([\d.]+)\s*,\s*([\d.]+)(?:\s*,\s*([\d.]+))?\s*\)/i);
            if (m) {
                return [
                    Math.max(0, Math.min(255, Number(m[1]) | 0)),
                    Math.max(0, Math.min(255, Number(m[2]) | 0)),
                    Math.max(0, Math.min(255, Number(m[3]) | 0)),
                    m[4] !== undefined ? Math.max(0, Math.min(255, Math.round(Number(m[4]) * 255))) : 255,
                ];
            }
            if (s === 'white') return [255, 255, 255, 255];
            if (s === 'red') return [255, 0, 0, 255];
            if (s === 'green') return [0, 128, 0, 255];
            if (s === 'blue') return [0, 0, 255, 255];
            if (s === 'transparent') return [0, 0, 0, 0];
            return [0, 0, 0, 255];
        }
        fillRect(x, y, rw, rh) {
            const { w, h, data } = this._ensureRgba();
            const [r, g, b, a] = this._parseColor(this.fillStyle);
            const alpha = Math.max(0, Math.min(255, Math.round(a * this.globalAlpha)));
            const x0 = Math.max(0, Math.floor(Number(x) || 0));
            const y0 = Math.max(0, Math.floor(Number(y) || 0));
            const x1 = Math.min(w, Math.ceil((Number(x) || 0) + (Number(rw) || 0)));
            const y1 = Math.min(h, Math.ceil((Number(y) || 0) + (Number(rh) || 0)));
            for (let py = y0; py < y1; ++py) {
                for (let px = x0; px < x1; ++px) {
                    const idx = (py * w + px) * 4;
                    data[idx] = r; data[idx + 1] = g; data[idx + 2] = b; data[idx + 3] = alpha;
                }
            }
        }
        clearRect(x, y, rw, rh) {
            const { w, h, data } = this._ensureRgba();
            const x0 = Math.max(0, Math.floor(Number(x) || 0));
            const y0 = Math.max(0, Math.floor(Number(y) || 0));
            const x1 = Math.min(w, Math.ceil((Number(x) || 0) + (Number(rw) || 0)));
            const y1 = Math.min(h, Math.ceil((Number(y) || 0) + (Number(rh) || 0)));
            for (let py = y0; py < y1; ++py) {
                for (let px = x0; px < x1; ++px) {
                    const idx = (py * w + px) * 4;
                    data[idx] = 0; data[idx + 1] = 0; data[idx + 2] = 0; data[idx + 3] = 0;
                }
            }
        }
        strokeRect() {}
        beginPath() {}
        closePath() {}
        moveTo() {}
        lineTo() {}
        arc() {}
        fill() {}
        stroke() {}
        fillText() {}
        strokeText() {}
        measureText(t) { return { width: String(t || '').length * 8 }; }
        save() { this._stack.push({ fillStyle: this.fillStyle, strokeStyle: this.strokeStyle, globalAlpha: this.globalAlpha }); }
        restore() { const s = this._stack.pop(); if (s) Object.assign(this, s); }
        translate() {}
        rotate() {}
        scale() {}
        setTransform() {}
        createLinearGradient() { return { addColorStop() {} }; }
        createRadialGradient() { return { addColorStop() {} }; }
        createImageData(w, h) {
            const cw = Math.max(1, w | 0);
            const ch = Math.max(1, h | 0);
            return { width: cw, height: ch, data: new Uint8ClampedArray(cw * ch * 4) };
        }
        getImageData(x, y, rw, rh) {
            const { w, h, data } = this._ensureRgba();
            const cw = Math.max(1, rw | 0);
            const ch = Math.max(1, rh | 0);
            const out = new Uint8ClampedArray(cw * ch * 4);
            const sx = x | 0; const sy = y | 0;
            for (let py = 0; py < ch; ++py) {
                const yy = sy + py;
                if (yy < 0 || yy >= h) continue;
                for (let px = 0; px < cw; ++px) {
                    const xx = sx + px;
                    if (xx < 0 || xx >= w) continue;
                    const si = (yy * w + xx) * 4;
                    const di = (py * cw + px) * 4;
                    out[di] = data[si]; out[di + 1] = data[si + 1]; out[di + 2] = data[si + 2]; out[di + 3] = data[si + 3];
                }
            }
            return { width: cw, height: ch, data: out };
        }
        putImageData(imgData, dx, dy) {
            if (!imgData || !imgData.data) return;
            const { w, h, data } = this._ensureRgba();
            const sx = dx | 0; const sy = dy | 0;
            for (let py = 0; py < (imgData.height | 0); ++py) {
                const yy = sy + py;
                if (yy < 0 || yy >= h) continue;
                for (let px = 0; px < (imgData.width | 0); ++px) {
                    const xx = sx + px;
                    if (xx < 0 || xx >= w) continue;
                    const si = (py * imgData.width + px) * 4;
                    const di = (yy * w + xx) * 4;
                    data[di] = imgData.data[si]; data[di + 1] = imgData.data[si + 1]; data[di + 2] = imgData.data[si + 2]; data[di + 3] = imgData.data[si + 3];
                }
            }
        }
        drawImage() {}
    }

    class HTMLCanvasElementShim extends HTMLElementShim {
        constructor() {
            super('canvas');
            this._width = __luciaViewport.width;
            this._height = __luciaViewport.height;
            this.__luciaRgba = null;
            this._ctx2d = null;
        }
        get clientWidth() {
            const parsed = parseFloat(this.style.width);
            return Number.isFinite(parsed) && parsed > 0 ? parsed : __luciaViewport.width;
        }
        get clientHeight() {
            const parsed = parseFloat(this.style.height);
            return Number.isFinite(parsed) && parsed > 0 ? parsed : __luciaViewport.height;
        }
        get width() { return this._width; }
        set width(v) { this._width = Number(v) || 0; this.__luciaRgba = null; }
        get height() { return this._height; }
        set height(v) { this._height = Number(v) || 0; this.__luciaRgba = null; }
        getBoundingClientRect() {
            return { left: 0, top: 0, width: this.clientWidth, height: this.clientHeight, right: this.clientWidth, bottom: this.clientHeight };
        }
        getContext(type) {
            if (type === '2d') {
                if (!this._ctx2d) this._ctx2d = new Canvas2DContextShim(this);
                return this._ctx2d;
            }
            return null;
        }
    }

    class ImageShim extends EventTargetShim {
        constructor() {
            super();
            this.width = 0;
            this.height = 0;
            this.naturalWidth = 0;
            this.naturalHeight = 0;
            this.complete = false;
            this.onload = null;
            this.onerror = null;
            this.crossOrigin = null;
            this._src = '';
            this.__luciaRgba = null;
        }
        get src() { return this._src; }
        set src(value) {
            this._src = String(value || '');
            queueMicrotask(() => {
                const decoded = __luciaDecodeImage(this._src);
                if (decoded && decoded.width > 0 && decoded.height > 0) {
                    this.width = decoded.width;
                    this.height = decoded.height;
                    this.naturalWidth = decoded.width;
                    this.naturalHeight = decoded.height;
                    this.__luciaRgba = decoded.rgba;
                    this.complete = true;
                    const ev = { type: 'load', target: this };
                    if (typeof this.onload === 'function') this.onload(ev);
                    this.dispatchEvent(ev);
                } else {
                    this.complete = false;
                    const errEv = { type: 'error', target: this };
                    if (typeof this.onerror === 'function') this.onerror(errEv);
                    this.dispatchEvent(errEv);
                }
            });
        }
    }

    class DocumentShim extends EventTargetShim {
        constructor() {
            super();
            this.visibilityState = 'visible';
            this.baseURI = __luciaBaseUri;
            this.body = new HTMLElementShim('body');
            this.body.ownerDocument = this;
            this.documentElement = this.body;
        }
        createElement(tag) {
            const lower = String(tag).toLowerCase();
            if (lower === 'canvas') {
                const c = new HTMLCanvasElementShim();
                c.ownerDocument = this;
                return c;
            }
            if (lower === 'img') return new ImageShim();
            const el = new HTMLElementShim(lower);
            el.ownerDocument = this;
            return el;
        }
        createElementNS(_ns, tag) { return this.createElement(tag); }
        getElementById(id) {
            if (!this._elementsById) this._elementsById = new Map();
            const key = String(id);
            let el = this._elementsById.get(key);
            if (!el) {
                el = new HTMLElementShim('div');
                el.id = key;
                el.ownerDocument = this;
                this._elementsById.set(key, el);
            }
            return el;
        }
        querySelector(selector) {
            const sel = String(selector || '').trim();
            if (sel.toLowerCase() === 'canvas') {
                if (!this._primaryCanvas) this._primaryCanvas = this.createElement('canvas');
                return this._primaryCanvas;
            }
            if (sel.startsWith('#') && sel.length > 1) {
                return this.getElementById(sel.slice(1));
            }
            return null;
        }
    }

    async function fetchShim(input) {
        const url = typeof input === 'string' ? input : (input && input.url ? input.url : String(input));
        const bytes = __luciaReadLocalFile(url);
        if (!bytes) {
            return {
                ok: false,
                status: 404,
                url,
                async arrayBuffer() { return new ArrayBuffer(0); },
                async text() { return ''; },
                async json() { throw new Error('HTTP 404 for ' + url); },
                async blob() { return new BlobShim([]); },
            };
        }
        return {
            ok: true,
            status: 200,
            url,
            async arrayBuffer() { return bytes.slice().buffer; },
            async text() { return __luciaUtf8Decode(bytes); },
            async json() { return JSON.parse(__luciaUtf8Decode(bytes)); },
            async blob() { return new BlobShim([bytes]); },
        };
    }

    async function createImageBitmapShim(source) {
        if (source instanceof ImageShim && source.__luciaRgba) {
            return {
                width: source.width,
                height: source.height,
                __luciaRgba: source.__luciaRgba,
                close() {},
            };
        }
        if (source instanceof BlobShim) {
            const decoded = __luciaDecodeImage(source._bytes);
            if (decoded) {
                return {
                    width: decoded.width,
                    height: decoded.height,
                    __luciaRgba: decoded.rgba,
                    close() {},
                };
            }
        }
        throw new Error('createImageBitmap: unsupported or invalid image source');
    }

    // ---- Web Audio API shim backed by native C++ WebAudioEngine / miniaudio ----
    // Param IDs match C++ WebAudioEngine::AudioParamId:
    // 0:Gain, 1:Frequency, 2:Detune, 3:Q, 4:Pan, 5:PlaybackRate, 6:Threshold, 7:Knee, 8:Ratio, 9:Attack, 10:Release
    class AudioParamShim {
        constructor(nodeId, paramId, initialValue, defaultMin = -3.4e38, defaultMax = 3.4e38) {
            this._nodeId = nodeId;
            this._paramId = paramId;
            this._value = initialValue;
            this.defaultValue = initialValue;
            this.minValue = defaultMin;
            this.maxValue = defaultMax;
            __luciaAudioSetParam(nodeId, paramId, initialValue);
        }
        get value() { return this._value; }
        set value(v) {
            const num = Number(v);
            if (Number.isFinite(num)) {
                this._value = num;
                __luciaAudioSetParam(this._nodeId, this._paramId, num);
            }
        }
        setValueAtTime(v, t) {
            const num = Number(v);
            this._value = num;
            __luciaAudioScheduleParam(this._nodeId, this._paramId, 0, Number(t) || 0, num, 0);
            return this;
        }
        linearRampToValueAtTime(v, t) {
            const num = Number(v);
            this._value = num;
            __luciaAudioScheduleParam(this._nodeId, this._paramId, 1, Number(t) || 0, num, 0);
            return this;
        }
        exponentialRampToValueAtTime(v, t) {
            const num = Number(v);
            this._value = num;
            __luciaAudioScheduleParam(this._nodeId, this._paramId, 2, Number(t) || 0, num, 0);
            return this;
        }
        setTargetAtTime(v, t, tc) {
            const num = Number(v);
            __luciaAudioScheduleParam(this._nodeId, this._paramId, 3, Number(t) || 0, num, Math.max(1e-5, Number(tc) || 0.01));
            return this;
        }
        setValueCurveAtTime(values, t, dur) {
            if (values && values.length > 0) this.linearRampToValueAtTime(values[values.length - 1], (Number(t) || 0) + (Number(dur) || 0));
            return this;
        }
        cancelScheduledValues(t) {
            __luciaAudioCancelParam(this._nodeId, this._paramId, Number(t) || 0, false);
            return this;
        }
        cancelAndHoldAtTime(t) {
            __luciaAudioCancelParam(this._nodeId, this._paramId, Number(t) || 0, true);
            return this;
        }
    }

    class AudioBufferShim {
        constructor(channels, length, sampleRate) {
            this.numberOfChannels = Math.max(1, channels | 0);
            this.length = Math.max(0, length | 0);
            this.sampleRate = Number(sampleRate) || 48000;
            this.duration = this.length / this.sampleRate;
            this._id = __luciaAudioCreateBuffer(this.numberOfChannels, this.length, this.sampleRate);
            this._channels = [];
            for (let i = 0; i < this.numberOfChannels; ++i) this._channels.push(new Float32Array(this.length));
        }
        getChannelData(ch) {
            const idx = ch | 0;
            if (idx < 0 || idx >= this._channels.length) throw new RangeError('Invalid channel index');
            return this._channels[idx];
        }
        _flush() {
            for (let i = 0; i < this._channels.length; ++i) {
                __luciaAudioSetBufferChannel(this._id, i, this._channels[i]);
            }
        }
    }

    class AudioNodeShim extends EventTargetShim {
        constructor(context, nodeId) {
            super();
            this.context = context;
            this._id = nodeId;
            this.numberOfInputs = 1;
            this.numberOfOutputs = 1;
        }
        connect(dest) {
            if (dest && typeof dest === 'object' && typeof dest._id === 'number') {
                __luciaAudioConnect(this._id, dest._id);
            }
            return dest;
        }
        disconnect(dest) {
            const dstId = (dest && typeof dest === 'object' && typeof dest._id === 'number') ? dest._id : 0;
            __luciaAudioDisconnect(this._id, dstId);
        }
    }

    class GainNodeShim extends AudioNodeShim {
        constructor(context) {
            super(context, __luciaAudioCreateNode(1));
            this.gain = new AudioParamShim(this._id, 0, 1.0);
        }
    }

    class StereoPannerNodeShim extends AudioNodeShim {
        constructor(context) {
            super(context, __luciaAudioCreateNode(2));
            this.pan = new AudioParamShim(this._id, 4, 0.0, -1.0, 1.0);
        }
    }

    class BiquadFilterNodeShim extends AudioNodeShim {
        constructor(context) {
            super(context, __luciaAudioCreateNode(3));
            this._type = 'lowpass';
            this.frequency = new AudioParamShim(this._id, 1, 350.0);
            this.detune = new AudioParamShim(this._id, 2, 0.0);
            this.Q = new AudioParamShim(this._id, 3, 1.0);
            this.gain = new AudioParamShim(this._id, 0, 0.0);
        }
        get type() { return this._type; }
        set type(v) {
            this._type = String(v);
            __luciaAudioSetNodeOption(this._id, 'biquadType', this._type);
        }
    }

    class DynamicsCompressorNodeShim extends AudioNodeShim {
        constructor(context) {
            super(context, __luciaAudioCreateNode(4));
            this.threshold = new AudioParamShim(this._id, 6, -24.0);
            this.knee = new AudioParamShim(this._id, 7, 30.0);
            this.ratio = new AudioParamShim(this._id, 8, 12.0);
            this.attack = new AudioParamShim(this._id, 9, 0.003);
            this.release = new AudioParamShim(this._id, 10, 0.25);
            this.reduction = 0.0;
        }
    }

    class OscillatorNodeShim extends AudioNodeShim {
        constructor(context) {
            super(context, __luciaAudioCreateNode(5));
            this.numberOfInputs = 0;
            this._type = 'sine';
            this.frequency = new AudioParamShim(this._id, 1, 440.0);
            this.detune = new AudioParamShim(this._id, 2, 0.0);
            this.onended = null;
        }
        get type() { return this._type; }
        set type(v) {
            this._type = String(v);
            __luciaAudioSetNodeOption(this._id, 'oscType', this._type);
        }
        start(when = 0) { __luciaAudioStartSource(this._id, Number(when) || 0, 0, -1); }
        stop(when = 0) { __luciaAudioStopSource(this._id, Number(when) || 0); }
    }

    class AudioBufferSourceNodeShim extends AudioNodeShim {
        constructor(context) {
            super(context, __luciaAudioCreateNode(6));
            this.numberOfInputs = 0;
            this._buffer = null;
            this._loop = false;
            this._loopStart = 0;
            this._loopEnd = 0;
            this.playbackRate = new AudioParamShim(this._id, 5, 1.0);
            this.detune = new AudioParamShim(this._id, 2, 0.0);
            this.onended = null;
        }
        get buffer() { return this._buffer; }
        set buffer(buf) {
            this._buffer = buf;
            if (buf && typeof buf._flush === 'function') buf._flush();
            __luciaAudioSetNodeOption(this._id, 'bufferId', buf ? String(buf._id) : '0');
        }
        get loop() { return this._loop; }
        set loop(v) {
            this._loop = Boolean(v);
            __luciaAudioSetNodeOption(this._id, 'loop', this._loop ? '1' : '0');
        }
        get loopStart() { return this._loopStart; }
        set loopStart(v) {
            this._loopStart = Number(v) || 0;
            __luciaAudioSetNodeOption(this._id, 'loopStart', String(this._loopStart));
        }
        get loopEnd() { return this._loopEnd; }
        set loopEnd(v) {
            this._loopEnd = Number(v) || 0;
            __luciaAudioSetNodeOption(this._id, 'loopEnd', String(this._loopEnd));
        }
        start(when = 0, offset = 0, duration = -1) {
            if (this._buffer && typeof this._buffer._flush === 'function') this._buffer._flush();
            __luciaAudioStartSource(this._id, Number(when) || 0, Number(offset) || 0, duration === undefined ? -1 : Number(duration));
        }
        stop(when = 0) { __luciaAudioStopSource(this._id, Number(when) || 0); }
    }

    class AudioContextShim extends EventTargetShim {
        constructor(options = {}) {
            super();
            this.sampleRate = 48000;
            this.destination = new AudioNodeShim(this, 1);
            this.destination.numberOfOutputs = 0;
            // Match desktop auto-unlocked native runtime or resume seamlessly
            __luciaAudioResume();
        }
        get state() { return __luciaAudioState(); }
        get currentTime() { return __luciaAudioCurrentTime(); }
        async resume() { __luciaAudioResume(); }
        async suspend() { __luciaAudioSuspend(); }
        async close() { __luciaAudioClose(); }
        createGain() { return new GainNodeShim(this); }
        createStereoPanner() { return new StereoPannerNodeShim(this); }
        createBiquadFilter() { return new BiquadFilterNodeShim(this); }
        createDynamicsCompressor() { return new DynamicsCompressorNodeShim(this); }
        createOscillator() { return new OscillatorNodeShim(this); }
        createBufferSource() { return new AudioBufferSourceNodeShim(this); }
        createBuffer(channels, length, sampleRate) {
            return new AudioBufferShim(channels, length, sampleRate || this.sampleRate);
        }
    }

    const windowEvents = new EventTargetShim();
    global.EventTarget = EventTargetShim;
    global.TextEncoder = TextEncoderShim;
    global.TextDecoder = TextDecoderShim;
    global.Blob = BlobShim;
    global.URL = URLShim;
    global.URLSearchParams = URLSearchParamsShim;
    global.Image = ImageShim;
    global.HTMLCanvasElement = HTMLCanvasElementShim;
    global.HTMLElement = HTMLElementShim;
    global.AudioContext = AudioContextShim;
    global.webkitAudioContext = AudioContextShim;
    global.GainNode = GainNodeShim;
    global.StereoPannerNode = StereoPannerNodeShim;
    global.BiquadFilterNode = BiquadFilterNodeShim;
    global.DynamicsCompressorNode = DynamicsCompressorNodeShim;
    global.OscillatorNode = OscillatorNodeShim;
    global.AudioBufferSourceNode = AudioBufferSourceNodeShim;
    global.AudioBuffer = AudioBufferShim;
    global.fetch = fetchShim;
    global.createImageBitmap = createImageBitmapShim;
    global.matchMedia = (q) => ({
        matches: false,
        media: String(q || ''),
        addEventListener() {},
        removeEventListener() {},
        addListener() {},
        removeListener() {},
    });
    global.crypto = global.crypto || {};
    global.crypto.getRandomValues = (typedArray) => {
        if (typedArray && ArrayBuffer.isView(typedArray)) {
            const view = new Uint8Array(typedArray.buffer, typedArray.byteOffset, typedArray.byteLength);
            const randomBytes = __luciaRandomBytes(view.byteLength);
            view.set(randomBytes);
        }
        return typedArray;
    };
    global.loadingProgress = global.loadingProgress || (() => {});
    const storageMap = new Map();
    global.localStorage = {
        getItem(k) { return storageMap.has(String(k)) ? storageMap.get(String(k)) : null; },
        setItem(k, v) { storageMap.set(String(k), String(v)); },
        removeItem(k) { storageMap.delete(String(k)); },
        clear() { storageMap.clear(); },
    };
    global.history = { state: null, replaceState() {}, pushState() {} };
    global.document = new DocumentShim();
    global.__threertGpuCanvas = new HTMLCanvasElementShim();
    global.__threertExitCode = 0;
    global.__native = {
        sys: {
            exit(code = 0) {
                global.__threertExitCode = code | 0;
            },
        },
    };
    global.navigator = { userAgent: 'LuciaEngine/Native', maxTouchPoints: 0 };
    global.location = { href: __luciaBaseUri, search: '', hash: '', pathname: '/', origin: 'null', protocol: 'file:' };
    global.window = global;
    global.self = global;
    Object.defineProperty(global, 'innerWidth', { get: () => __luciaViewport.width, configurable: true });
    Object.defineProperty(global, 'innerHeight', { get: () => __luciaViewport.height, configurable: true });
    Object.defineProperty(global, 'devicePixelRatio', { get: () => __luciaViewport.dpr, configurable: true });
    global.addEventListener = (t, l, o) => windowEvents.addEventListener(t, l, o);
    global.removeEventListener = (t, l, o) => windowEvents.removeEventListener(t, l, o);
    global.dispatchEvent = (e) => windowEvents.dispatchEvent(e);
})(globalThis);
)JS";

} // namespace

BrowserShims::~BrowserShims()
{
    Shutdown();
}

BrowserShims* BrowserShims::FromContext(JSContext* ctx)
{
    return static_cast<BrowserShims*>(JS_GetRuntimeOpaque(JS_GetRuntime(ctx)));
}

void BrowserShims::SetClockPaused(bool paused)
{
    if (m_ClockPaused == paused)
        return;
    const auto nowWall = std::chrono::steady_clock::now();
    if (!m_ClockPaused)
    {
        const double elapsedMs = std::chrono::duration<double, std::milli>(nowWall - m_LastWallTime).count();
        m_VirtualNowMs += std::max(0.0, elapsedMs);
    }
    m_LastWallTime = nowWall;
    m_ClockPaused = paused;
}

double BrowserShims::NowMs() const
{
    if (m_ClockPaused)
        return m_VirtualNowMs;
    const double elapsedMs =
        std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - m_LastWallTime).count();
    return m_VirtualNowMs + std::max(0.0, elapsedMs);
}

std::filesystem::path BrowserShims::ResolveLocalPath(std::string_view url) const
{
    std::string clean(url);
    const size_t q = clean.find_first_of("?#");
    if (q != std::string::npos)
        clean.resize(q);
    if (clean.rfind("file://", 0) == 0)
        clean = clean.substr(7);
    std::filesystem::path p(clean);
    if (p.is_relative() && !m_BaseDir.empty())
        p = (m_BaseDir / p).lexically_normal();
    return p;
}

bool BrowserShims::DecodeImageBytes(const uint8_t* bytes, size_t byteCount, DecodedImage& outImage) const
{
    if (!bytes || byteCount == 0)
        return false;
    int w = 0;
    int h = 0;
    int comp = 0;
    stbi_uc* rgba = stbi_load_from_memory(bytes, static_cast<int>(byteCount), &w, &h, &comp, 4);
    if (!rgba || w <= 0 || h <= 0)
    {
        if (rgba)
            stbi_image_free(rgba);
        return false;
    }
    outImage.Width = w;
    outImage.Height = h;
    const size_t total = static_cast<size_t>(w) * static_cast<size_t>(h) * 4u;
    outImage.Rgba.assign(rgba, rgba + total);
    stbi_image_free(rgba);
    return true;
}

JSValue BrowserShims::JsLog(JSContext* ctx, JSValueConst /*thisVal*/, int argc, JSValueConst* argv, int magic)
{
    BrowserShims* self = FromContext(ctx);
    std::string line;
    for (int i = 0; i < argc; ++i)
    {
        if (i > 0)
            line += ' ';
        const char* s = JS_ToCString(ctx, argv[i]);
        if (s)
        {
            line += s;
            JS_FreeCString(ctx, s);
        }
    }
    if (self)
    {
        if (self->m_Logs.size() >= kMaxRecordedLogs)
            self->m_Logs.erase(self->m_Logs.begin());
        self->m_Logs.push_back(line);
    }
    if (magic == 2)
        Logger::Log::Error("[ThreeJS] {}", line);
    else if (magic == 1)
        Logger::Log::Warning("[ThreeJS] {}", line);
    else
        Logger::Log::Info("[ThreeJS] {}", line);
    return JS_UNDEFINED;
}

JSValue BrowserShims::JsNowMs(JSContext* ctx, JSValueConst /*thisVal*/, int /*argc*/, JSValueConst* /*argv*/)
{
    const BrowserShims* self = FromContext(ctx);
    return JS_NewFloat64(ctx, self ? self->NowMs() : 0.0);
}

JSValue BrowserShims::JsMicrotaskJob(JSContext* ctx, int argc, JSValueConst* argv)
{
    if (argc < 1 || !JS_IsFunction(ctx, argv[0]))
        return JS_UNDEFINED;
    return JS_Call(ctx, argv[0], JS_UNDEFINED, 0, nullptr);
}

JSValue BrowserShims::JsQueueMicrotask(JSContext* ctx, JSValueConst /*thisVal*/, int argc, JSValueConst* argv)
{
    if (argc < 1 || !JS_IsFunction(ctx, argv[0]))
        return JS_ThrowTypeError(ctx, "queueMicrotask requires a function");
    JS_EnqueueJob(ctx, JsMicrotaskJob, 1, argv);
    return JS_UNDEFINED;
}

JSValue BrowserShims::JsRequestAnimationFrame(JSContext* ctx, JSValueConst /*thisVal*/, int argc, JSValueConst* argv)
{
    BrowserShims* self = FromContext(ctx);
    if (!self || argc < 1 || !JS_IsFunction(ctx, argv[0]))
        return JS_NewInt32(ctx, 0);
    const uint32_t id = self->m_NextRafId++;
    self->m_RafCallbacks.push_back({id, JS_DupValue(ctx, argv[0])});
    return JS_NewUint32(ctx, id);
}

JSValue BrowserShims::JsCancelAnimationFrame(JSContext* ctx, JSValueConst /*thisVal*/, int argc, JSValueConst* argv)
{
    BrowserShims* self = FromContext(ctx);
    if (!self || argc < 1)
        return JS_UNDEFINED;
    uint32_t id = 0;
    if (JS_ToUint32(ctx, &id, argv[0]) < 0)
        return JS_EXCEPTION;
    for (auto it = self->m_RafCallbacks.begin(); it != self->m_RafCallbacks.end(); ++it)
    {
        if (it->Id == id)
        {
            JS_FreeValue(ctx, it->Callback);
            self->m_RafCallbacks.erase(it);
            break;
        }
    }
    return JS_UNDEFINED;
}

JSValue BrowserShims::JsSetTimeout(JSContext* ctx, JSValueConst /*thisVal*/, int argc, JSValueConst* argv, int magic)
{
    BrowserShims* self = FromContext(ctx);
    if (!self || argc < 1 || !JS_IsFunction(ctx, argv[0]))
        return JS_NewInt32(ctx, 0);
    double delayMs = 0.0;
    if (argc >= 2)
        JS_ToFloat64(ctx, &delayMs, argv[1]);
    delayMs = std::max(0.0, delayMs);
    const uint32_t id = self->m_NextTimerId++;
    self->m_Timers.push_back({id, self->NowMs() + delayMs, delayMs, magic != 0, JS_DupValue(ctx, argv[0])});
    return JS_NewUint32(ctx, id);
}

JSValue BrowserShims::JsClearTimeout(JSContext* ctx, JSValueConst /*thisVal*/, int argc, JSValueConst* argv)
{
    BrowserShims* self = FromContext(ctx);
    if (!self || argc < 1)
        return JS_UNDEFINED;
    uint32_t id = 0;
    if (JS_ToUint32(ctx, &id, argv[0]) < 0)
        return JS_EXCEPTION;
    for (auto it = self->m_Timers.begin(); it != self->m_Timers.end(); ++it)
    {
        if (it->Id == id)
        {
            JS_FreeValue(ctx, it->Callback);
            self->m_Timers.erase(it);
            break;
        }
    }
    return JS_UNDEFINED;
}

JSValue BrowserShims::JsUtf8Encode(JSContext* ctx, JSValueConst /*thisVal*/, int argc, JSValueConst* argv)
{
    if (argc < 1)
        return JS_NewUint8ArrayCopy(ctx, nullptr, 0);
    size_t len = 0;
    const char* str = JS_ToCStringLen(ctx, &len, argv[0]);
    if (!str)
        return JS_EXCEPTION;
    JSValue arr = JS_NewUint8ArrayCopy(ctx, reinterpret_cast<const uint8_t*>(str), len);
    JS_FreeCString(ctx, str);
    return arr;
}

JSValue BrowserShims::JsUtf8Decode(JSContext* ctx, JSValueConst /*thisVal*/, int argc, JSValueConst* argv)
{
    if (argc < 1)
        return JS_NewString(ctx, "");
    size_t len = 0;
    uint8_t* ptr = JS_GetUint8Array(ctx, &len, argv[0]);
    if (!ptr)
        return JS_NewString(ctx, "");
    return JS_NewStringLen(ctx, reinterpret_cast<const char*>(ptr), len);
}

JSValue BrowserShims::JsReadLocalFile(JSContext* ctx, JSValueConst /*thisVal*/, int argc, JSValueConst* argv)
{
    BrowserShims* self = FromContext(ctx);
    if (!self || argc < 1)
        return JS_NULL;
    const char* url = JS_ToCString(ctx, argv[0]);
    if (!url)
        return JS_EXCEPTION;
    const std::string urlStr(url);
    JS_FreeCString(ctx, url);

    if (const auto it = self->m_BlobUrls.find(urlStr); it != self->m_BlobUrls.end())
        return JS_NewUint8ArrayCopy(ctx, it->second.data(), it->second.size());

    const std::filesystem::path path = self->ResolveLocalPath(urlStr);
    std::ifstream file(path, std::ios::binary | std::ios::ate);
    if (!file.is_open())
        return JS_NULL;
    const std::streamsize size = file.tellg();
    file.seekg(0, std::ios::beg);
    std::vector<uint8_t> bytes(static_cast<size_t>(size > 0 ? size : 0));
    if (size > 0 && !file.read(reinterpret_cast<char*>(bytes.data()), size))
        return JS_NULL;
    return JS_NewUint8ArrayCopy(ctx, bytes.data(), bytes.size());
}

JSValue BrowserShims::JsDecodeImage(JSContext* ctx, JSValueConst /*thisVal*/, int argc, JSValueConst* argv)
{
    BrowserShims* self = FromContext(ctx);
    if (!self || argc < 1)
        return JS_NULL;

    DecodedImage decoded;
    size_t byteLen = 0;
    if (uint8_t* raw = JS_GetUint8Array(ctx, &byteLen, argv[0]))
    {
        if (!self->DecodeImageBytes(raw, byteLen, decoded))
            return JS_NULL;
    }
    else
    {
        const char* src = JS_ToCString(ctx, argv[0]);
        if (!src)
            return JS_NULL;
        const std::string srcStr(src);
        JS_FreeCString(ctx, src);

        if (const auto it = self->m_BlobUrls.find(srcStr); it != self->m_BlobUrls.end())
        {
            if (!self->DecodeImageBytes(it->second.data(), it->second.size(), decoded))
                return JS_NULL;
        }
        else
        {
            const std::filesystem::path path = self->ResolveLocalPath(srcStr);
            std::ifstream file(path, std::ios::binary | std::ios::ate);
            if (!file.is_open())
                return JS_NULL;
            const std::streamsize size = file.tellg();
            file.seekg(0, std::ios::beg);
            std::vector<uint8_t> bytes(static_cast<size_t>(size > 0 ? size : 0));
            if (size <= 0 || !file.read(reinterpret_cast<char*>(bytes.data()), size) ||
                !self->DecodeImageBytes(bytes.data(), bytes.size(), decoded))
                return JS_NULL;
        }
    }

    JSValue obj = JS_NewObject(ctx);
    JS_DefinePropertyValueStr(ctx, obj, "width", JS_NewInt32(ctx, decoded.Width), JS_PROP_C_W_E);
    JS_DefinePropertyValueStr(ctx, obj, "height", JS_NewInt32(ctx, decoded.Height), JS_PROP_C_W_E);
    JS_DefinePropertyValueStr(ctx, obj, "rgba",
                              JS_NewUint8ArrayCopy(ctx, decoded.Rgba.data(), decoded.Rgba.size()), JS_PROP_C_W_E);
    return obj;
}

JSValue BrowserShims::JsCreateObjectUrl(JSContext* ctx, JSValueConst /*thisVal*/, int argc, JSValueConst* argv)
{
    BrowserShims* self = FromContext(ctx);
    if (!self || argc < 1)
        return JS_NewString(ctx, "");
    size_t len = 0;
    uint8_t* ptr = JS_GetUint8Array(ctx, &len, argv[0]);
    std::string url = "blob:lucia/" + std::to_string(self->m_NextBlobId++);
    if (ptr && len > 0)
        self->m_BlobUrls.emplace(url, std::vector<uint8_t>(ptr, ptr + len));
    else
        self->m_BlobUrls.emplace(url, std::vector<uint8_t>{});
    return JS_NewString(ctx, url.c_str());
}

JSValue BrowserShims::JsRevokeObjectUrl(JSContext* ctx, JSValueConst /*thisVal*/, int argc, JSValueConst* argv)
{
    BrowserShims* self = FromContext(ctx);
    if (!self || argc < 1)
        return JS_UNDEFINED;
    if (const char* url = JS_ToCString(ctx, argv[0]))
    {
        self->m_BlobUrls.erase(url);
        JS_FreeCString(ctx, url);
    }
    return JS_UNDEFINED;
}

JSValue BrowserShims::JsRandomBytes(JSContext* ctx, JSValueConst /*thisVal*/, int argc, JSValueConst* argv)
{
    int32_t count = 0;
    if (argc >= 1)
        JS_ToInt32(ctx, &count, argv[0]);
    const size_t n = static_cast<size_t>(std::clamp(count, 0, 65536));
    std::vector<uint8_t> bytes(n);
    std::random_device rd;
    for (size_t i = 0; i < n; ++i)
        bytes[i] = static_cast<uint8_t>(rd() & 0xFFu);
    return JS_NewUint8ArrayCopy(ctx, bytes.data(), bytes.size());
}

JSValue BrowserShims::JsAudioState(JSContext* ctx, JSValueConst /*thisVal*/, int /*argc*/, JSValueConst* /*argv*/)
{
    BrowserShims* self = FromContext(ctx);
    if (!self)
        return JS_NewString(ctx, "closed");
    if (self->m_AudioEngine.IsClosed())
        return JS_NewString(ctx, "closed");
    return JS_NewString(ctx, self->m_AudioEngine.IsRunning() ? "running" : "suspended");
}

JSValue BrowserShims::JsAudioResume(JSContext* ctx, JSValueConst /*thisVal*/, int /*argc*/, JSValueConst* /*argv*/)
{
    if (BrowserShims* self = FromContext(ctx))
        self->m_AudioEngine.Resume();
    return JS_UNDEFINED;
}

JSValue BrowserShims::JsAudioSuspend(JSContext* ctx, JSValueConst /*thisVal*/, int /*argc*/, JSValueConst* /*argv*/)
{
    if (BrowserShims* self = FromContext(ctx))
        self->m_AudioEngine.Suspend();
    return JS_UNDEFINED;
}

JSValue BrowserShims::JsAudioClose(JSContext* ctx, JSValueConst /*thisVal*/, int /*argc*/, JSValueConst* /*argv*/)
{
    if (BrowserShims* self = FromContext(ctx))
        self->m_AudioEngine.Close();
    return JS_UNDEFINED;
}

JSValue BrowserShims::JsAudioCurrentTime(JSContext* ctx, JSValueConst /*thisVal*/, int /*argc*/, JSValueConst* /*argv*/)
{
    BrowserShims* self = FromContext(ctx);
    return JS_NewFloat64(ctx, self ? self->m_AudioEngine.CurrentTime() : 0.0);
}

JSValue BrowserShims::JsAudioCreateBuffer(JSContext* ctx, JSValueConst /*thisVal*/, int argc, JSValueConst* argv)
{
    BrowserShims* self = FromContext(ctx);
    if (!self || argc < 3)
        return JS_NewUint32(ctx, 0);
    int32_t ch = 1, len = 0, sr = 48000;
    JS_ToInt32(ctx, &ch, argv[0]);
    JS_ToInt32(ctx, &len, argv[1]);
    JS_ToInt32(ctx, &sr, argv[2]);
    return JS_NewUint32(ctx, self->m_AudioEngine.CreateBuffer(static_cast<uint32_t>(std::max(1, ch)),
                                                             static_cast<uint32_t>(std::max(0, len)),
                                                             static_cast<uint32_t>(std::max(1, sr))));
}

JSValue BrowserShims::JsAudioSetBufferChannel(JSContext* ctx, JSValueConst /*thisVal*/, int argc, JSValueConst* argv)
{
    BrowserShims* self = FromContext(ctx);
    if (!self || argc < 3)
        return JS_FALSE;
    uint32_t bufId = 0, ch = 0;
    JS_ToUint32(ctx, &bufId, argv[0]);
    JS_ToUint32(ctx, &ch, argv[1]);
    size_t byteOffset = 0, byteLen = 0, bytesPerElem = 0;
    JSValue arrBuf = JS_GetTypedArrayBuffer(ctx, argv[2], &byteOffset, &byteLen, &bytesPerElem);
    if (JS_IsException(arrBuf))
        return JS_FALSE;
    size_t rawSize = 0;
    uint8_t* ptr = JS_GetArrayBuffer(ctx, &rawSize, arrBuf);
    bool ok = false;
    if (ptr && bytesPerElem == sizeof(float) && byteOffset + byteLen <= rawSize)
    {
        ok = self->m_AudioEngine.SetBufferChannelData(
            bufId, ch, reinterpret_cast<const float*>(ptr + byteOffset), byteLen / sizeof(float));
    }
    JS_FreeValue(ctx, arrBuf);
    return JS_NewBool(ctx, ok);
}

JSValue BrowserShims::JsAudioCreateNode(JSContext* ctx, JSValueConst /*thisVal*/, int argc, JSValueConst* argv)
{
    BrowserShims* self = FromContext(ctx);
    if (!self || argc < 1)
        return JS_NewUint32(ctx, 0);
    int32_t typeInt = 1;
    JS_ToInt32(ctx, &typeInt, argv[0]);
    return JS_NewUint32(ctx, self->m_AudioEngine.CreateNode(static_cast<AudioNodeType>(typeInt)));
}

JSValue BrowserShims::JsAudioConnect(JSContext* ctx, JSValueConst /*thisVal*/, int argc, JSValueConst* argv)
{
    BrowserShims* self = FromContext(ctx);
    if (self && argc >= 2)
    {
        uint32_t src = 0, dst = 0;
        JS_ToUint32(ctx, &src, argv[0]);
        JS_ToUint32(ctx, &dst, argv[1]);
        self->m_AudioEngine.Connect(src, dst);
    }
    return JS_UNDEFINED;
}

JSValue BrowserShims::JsAudioDisconnect(JSContext* ctx, JSValueConst /*thisVal*/, int argc, JSValueConst* argv)
{
    BrowserShims* self = FromContext(ctx);
    if (self && argc >= 1)
    {
        uint32_t src = 0, dst = 0;
        JS_ToUint32(ctx, &src, argv[0]);
        if (argc >= 2)
            JS_ToUint32(ctx, &dst, argv[1]);
        self->m_AudioEngine.Disconnect(src, dst);
    }
    return JS_UNDEFINED;
}

JSValue BrowserShims::JsAudioSetParam(JSContext* ctx, JSValueConst /*thisVal*/, int argc, JSValueConst* argv)
{
    BrowserShims* self = FromContext(ctx);
    if (self && argc >= 3)
    {
        uint32_t nodeId = 0, paramId = 0;
        double val = 0.0;
        JS_ToUint32(ctx, &nodeId, argv[0]);
        JS_ToUint32(ctx, &paramId, argv[1]);
        JS_ToFloat64(ctx, &val, argv[2]);
        self->m_AudioEngine.SetParamValue(nodeId, static_cast<AudioParamId>(paramId), static_cast<float>(val));
    }
    return JS_UNDEFINED;
}

JSValue BrowserShims::JsAudioScheduleParam(JSContext* ctx, JSValueConst /*thisVal*/, int argc, JSValueConst* argv)
{
    BrowserShims* self = FromContext(ctx);
    if (self && argc >= 6)
    {
        uint32_t nodeId = 0, paramId = 0, kind = 0;
        double t = 0.0, val = 0.0, tc = 0.0;
        JS_ToUint32(ctx, &nodeId, argv[0]);
        JS_ToUint32(ctx, &paramId, argv[1]);
        JS_ToUint32(ctx, &kind, argv[2]);
        JS_ToFloat64(ctx, &t, argv[3]);
        JS_ToFloat64(ctx, &val, argv[4]);
        JS_ToFloat64(ctx, &tc, argv[5]);
        self->m_AudioEngine.SetParamEvent(nodeId, static_cast<AudioParamId>(paramId),
                                          static_cast<ParamEventKind>(kind), t, static_cast<float>(val), tc);
    }
    return JS_UNDEFINED;
}

JSValue BrowserShims::JsAudioCancelParam(JSContext* ctx, JSValueConst /*thisVal*/, int argc, JSValueConst* argv)
{
    BrowserShims* self = FromContext(ctx);
    if (self && argc >= 4)
    {
        uint32_t nodeId = 0, paramId = 0;
        double t = 0.0;
        JS_ToUint32(ctx, &nodeId, argv[0]);
        JS_ToUint32(ctx, &paramId, argv[1]);
        JS_ToFloat64(ctx, &t, argv[2]);
        const bool hold = JS_ToBool(ctx, argv[3]) != 0;
        self->m_AudioEngine.CancelScheduledValues(nodeId, static_cast<AudioParamId>(paramId), t, hold);
    }
    return JS_UNDEFINED;
}

JSValue BrowserShims::JsAudioSetNodeOption(JSContext* ctx, JSValueConst /*thisVal*/, int argc, JSValueConst* argv)
{
    BrowserShims* self = FromContext(ctx);
    if (!self || argc < 3)
        return JS_UNDEFINED;
    uint32_t nodeId = 0;
    JS_ToUint32(ctx, &nodeId, argv[0]);
    const char* key = JS_ToCString(ctx, argv[1]);
    const char* val = JS_ToCString(ctx, argv[2]);
    if (key && val)
    {
        const std::string_view k(key);
        const std::string_view v(val);
        if (k == "oscType")
        {
            OscillatorWaveform wf = OscillatorWaveform::Sine;
            if (v == "square")
                wf = OscillatorWaveform::Square;
            else if (v == "sawtooth")
                wf = OscillatorWaveform::Sawtooth;
            else if (v == "triangle")
                wf = OscillatorWaveform::Triangle;
            self->m_AudioEngine.SetOscillatorType(nodeId, wf);
        }
        else if (k == "biquadType")
        {
            BiquadFilterMode mode = BiquadFilterMode::Lowpass;
            if (v == "highpass")
                mode = BiquadFilterMode::Highpass;
            else if (v == "bandpass")
                mode = BiquadFilterMode::Bandpass;
            else if (v == "lowshelf")
                mode = BiquadFilterMode::Lowshelf;
            else if (v == "highshelf")
                mode = BiquadFilterMode::Highshelf;
            else if (v == "peaking")
                mode = BiquadFilterMode::Peaking;
            else if (v == "notch")
                mode = BiquadFilterMode::Notch;
            else if (v == "allpass")
                mode = BiquadFilterMode::Allpass;
            self->m_AudioEngine.SetBiquadType(nodeId, mode);
        }
        else if (k == "bufferId")
        {
            self->m_AudioEngine.SetSourceBuffer(nodeId, static_cast<uint32_t>(std::strtoul(val, nullptr, 10)));
        }
        else if (k == "loop")
        {
            self->m_AudioEngine.SetSourceLoop(nodeId, v == "1" || v == "true", 0.0, 0.0);
        }
    }
    if (key)
        JS_FreeCString(ctx, key);
    if (val)
        JS_FreeCString(ctx, val);
    return JS_UNDEFINED;
}

JSValue BrowserShims::JsAudioStartSource(JSContext* ctx, JSValueConst /*thisVal*/, int argc, JSValueConst* argv)
{
    BrowserShims* self = FromContext(ctx);
    if (self && argc >= 4)
    {
        uint32_t nodeId = 0;
        double whenSec = 0.0, offsetSec = 0.0, durSec = -1.0;
        JS_ToUint32(ctx, &nodeId, argv[0]);
        JS_ToFloat64(ctx, &whenSec, argv[1]);
        JS_ToFloat64(ctx, &offsetSec, argv[2]);
        JS_ToFloat64(ctx, &durSec, argv[3]);
        self->m_AudioEngine.StartSource(nodeId, whenSec, offsetSec, durSec);
    }
    return JS_UNDEFINED;
}

JSValue BrowserShims::JsAudioStopSource(JSContext* ctx, JSValueConst /*thisVal*/, int argc, JSValueConst* argv)
{
    BrowserShims* self = FromContext(ctx);
    if (self && argc >= 2)
    {
        uint32_t nodeId = 0;
        double whenSec = 0.0;
        JS_ToUint32(ctx, &nodeId, argv[0]);
        JS_ToFloat64(ctx, &whenSec, argv[1]);
        self->m_AudioEngine.StopSource(nodeId, whenSec);
    }
    return JS_UNDEFINED;
}

bool BrowserShims::Install(QuickJsRuntime& runtime, const VirtualViewportConfig& viewport,
                           const std::filesystem::path& baseDir, std::string& outError)
{
    Shutdown();
    m_Runtime = &runtime;
    m_Context = runtime.Context();
    m_Viewport = viewport;
    m_BaseDir = baseDir;
    m_VirtualNowMs = 16.0;
    m_LastWallTime = std::chrono::steady_clock::now();
    m_ClockPaused = false;
    m_Logs.clear();
    m_AudioEngine.Initialize(viewport.EnableHardwareAudio, 48000);

    JS_SetRuntimeOpaque(runtime.Runtime(), this);

    JSValue global = JS_GetGlobalObject(m_Context);

    JSValue console = JS_NewObject(m_Context);
    JS_SetPropertyStr(m_Context, console, "log", JS_NewCFunctionMagic(m_Context, JsLog, "log", 0, JS_CFUNC_generic_magic, 0));
    JS_SetPropertyStr(m_Context, console, "info", JS_NewCFunctionMagic(m_Context, JsLog, "info", 0, JS_CFUNC_generic_magic, 0));
    JS_SetPropertyStr(m_Context, console, "debug", JS_NewCFunctionMagic(m_Context, JsLog, "debug", 0, JS_CFUNC_generic_magic, 0));
    JS_SetPropertyStr(m_Context, console, "warn", JS_NewCFunctionMagic(m_Context, JsLog, "warn", 0, JS_CFUNC_generic_magic, 1));
    JS_SetPropertyStr(m_Context, console, "error", JS_NewCFunctionMagic(m_Context, JsLog, "error", 0, JS_CFUNC_generic_magic, 2));
    JS_SetPropertyStr(m_Context, global, "console", console);

    JSValue perf = JS_NewObject(m_Context);
    JS_SetPropertyStr(m_Context, perf, "now", JS_NewCFunction(m_Context, JsNowMs, "now", 0));
    JS_SetPropertyStr(m_Context, global, "performance", perf);

    JS_SetPropertyStr(m_Context, global, "queueMicrotask", JS_NewCFunction(m_Context, JsQueueMicrotask, "queueMicrotask", 1));
    JS_SetPropertyStr(m_Context, global, "requestAnimationFrame",
                      JS_NewCFunction(m_Context, JsRequestAnimationFrame, "requestAnimationFrame", 1));
    JS_SetPropertyStr(m_Context, global, "cancelAnimationFrame",
                      JS_NewCFunction(m_Context, JsCancelAnimationFrame, "cancelAnimationFrame", 1));
    JS_SetPropertyStr(m_Context, global, "setTimeout",
                      JS_NewCFunctionMagic(m_Context, JsSetTimeout, "setTimeout", 1, JS_CFUNC_generic_magic, 0));
    JS_SetPropertyStr(m_Context, global, "setInterval",
                      JS_NewCFunctionMagic(m_Context, JsSetTimeout, "setInterval", 1, JS_CFUNC_generic_magic, 1));
    JS_SetPropertyStr(m_Context, global, "clearTimeout", JS_NewCFunction(m_Context, JsClearTimeout, "clearTimeout", 1));
    JS_SetPropertyStr(m_Context, global, "clearInterval", JS_NewCFunction(m_Context, JsClearTimeout, "clearInterval", 1));

    JS_SetPropertyStr(m_Context, global, "__luciaUtf8Encode", JS_NewCFunction(m_Context, JsUtf8Encode, "__luciaUtf8Encode", 1));
    JS_SetPropertyStr(m_Context, global, "__luciaUtf8Decode", JS_NewCFunction(m_Context, JsUtf8Decode, "__luciaUtf8Decode", 1));
    JS_SetPropertyStr(m_Context, global, "__luciaReadLocalFile",
                      JS_NewCFunction(m_Context, JsReadLocalFile, "__luciaReadLocalFile", 1));
    JS_SetPropertyStr(m_Context, global, "__luciaDecodeImage", JS_NewCFunction(m_Context, JsDecodeImage, "__luciaDecodeImage", 1));
    JS_SetPropertyStr(m_Context, global, "__luciaCreateObjectUrl",
                      JS_NewCFunction(m_Context, JsCreateObjectUrl, "__luciaCreateObjectUrl", 1));
    JS_SetPropertyStr(m_Context, global, "__luciaRevokeObjectUrl",
                      JS_NewCFunction(m_Context, JsRevokeObjectUrl, "__luciaRevokeObjectUrl", 1));
    JS_SetPropertyStr(m_Context, global, "__luciaRandomBytes",
                      JS_NewCFunction(m_Context, JsRandomBytes, "__luciaRandomBytes", 1));

    JS_SetPropertyStr(m_Context, global, "__luciaAudioState",
                      JS_NewCFunction(m_Context, JsAudioState, "__luciaAudioState", 0));
    JS_SetPropertyStr(m_Context, global, "__luciaAudioResume",
                      JS_NewCFunction(m_Context, JsAudioResume, "__luciaAudioResume", 0));
    JS_SetPropertyStr(m_Context, global, "__luciaAudioSuspend",
                      JS_NewCFunction(m_Context, JsAudioSuspend, "__luciaAudioSuspend", 0));
    JS_SetPropertyStr(m_Context, global, "__luciaAudioClose",
                      JS_NewCFunction(m_Context, JsAudioClose, "__luciaAudioClose", 0));
    JS_SetPropertyStr(m_Context, global, "__luciaAudioCurrentTime",
                      JS_NewCFunction(m_Context, JsAudioCurrentTime, "__luciaAudioCurrentTime", 0));
    JS_SetPropertyStr(m_Context, global, "__luciaAudioCreateBuffer",
                      JS_NewCFunction(m_Context, JsAudioCreateBuffer, "__luciaAudioCreateBuffer", 3));
    JS_SetPropertyStr(m_Context, global, "__luciaAudioSetBufferChannel",
                      JS_NewCFunction(m_Context, JsAudioSetBufferChannel, "__luciaAudioSetBufferChannel", 3));
    JS_SetPropertyStr(m_Context, global, "__luciaAudioCreateNode",
                      JS_NewCFunction(m_Context, JsAudioCreateNode, "__luciaAudioCreateNode", 1));
    JS_SetPropertyStr(m_Context, global, "__luciaAudioConnect",
                      JS_NewCFunction(m_Context, JsAudioConnect, "__luciaAudioConnect", 2));
    JS_SetPropertyStr(m_Context, global, "__luciaAudioDisconnect",
                      JS_NewCFunction(m_Context, JsAudioDisconnect, "__luciaAudioDisconnect", 2));
    JS_SetPropertyStr(m_Context, global, "__luciaAudioSetParam",
                      JS_NewCFunction(m_Context, JsAudioSetParam, "__luciaAudioSetParam", 3));
    JS_SetPropertyStr(m_Context, global, "__luciaAudioScheduleParam",
                      JS_NewCFunction(m_Context, JsAudioScheduleParam, "__luciaAudioScheduleParam", 6));
    JS_SetPropertyStr(m_Context, global, "__luciaAudioCancelParam",
                      JS_NewCFunction(m_Context, JsAudioCancelParam, "__luciaAudioCancelParam", 4));
    JS_SetPropertyStr(m_Context, global, "__luciaAudioSetNodeOption",
                      JS_NewCFunction(m_Context, JsAudioSetNodeOption, "__luciaAudioSetNodeOption", 3));
    JS_SetPropertyStr(m_Context, global, "__luciaAudioStartSource",
                      JS_NewCFunction(m_Context, JsAudioStartSource, "__luciaAudioStartSource", 4));
    JS_SetPropertyStr(m_Context, global, "__luciaAudioStopSource",
                      JS_NewCFunction(m_Context, JsAudioStopSource, "__luciaAudioStopSource", 2));

    JSValue vp = JS_NewObject(m_Context);
    JS_SetPropertyStr(m_Context, vp, "width", JS_NewInt32(m_Context, viewport.Width));
    JS_SetPropertyStr(m_Context, vp, "height", JS_NewInt32(m_Context, viewport.Height));
    JS_SetPropertyStr(m_Context, vp, "dpr", JS_NewFloat64(m_Context, viewport.DevicePixelRatio));
    JS_SetPropertyStr(m_Context, global, "__luciaViewport", vp);

    const std::string baseUri = "file://" + m_BaseDir.string() + "/";
    JS_SetPropertyStr(m_Context, global, "__luciaBaseUri", JS_NewString(m_Context, baseUri.c_str()));

    JS_FreeValue(m_Context, global);

    return runtime.EvaluateScript(kDomShimScript, "<browser-shims>", outError);
}

void BrowserShims::Shutdown()
{
    m_AudioEngine.Shutdown();
    if (m_Context)
    {
        for (RafEntry& entry : m_RafCallbacks)
            JS_FreeValue(m_Context, entry.Callback);
        for (TimerEntry& entry : m_Timers)
            JS_FreeValue(m_Context, entry.Callback);
    }
    m_RafCallbacks.clear();
    m_Timers.clear();
    m_BlobUrls.clear();
    m_VirtualNowMs = 16.0;
    m_ClockPaused = false;
    if (m_Runtime && m_Runtime->Runtime())
        JS_SetRuntimeOpaque(m_Runtime->Runtime(), nullptr);
    m_Context = nullptr;
    m_Runtime = nullptr;
}

void BrowserShims::ResizeViewport(int32_t width, int32_t height, double devicePixelRatio)
{
    m_Viewport.Width = std::max(1, width);
    m_Viewport.Height = std::max(1, height);
    m_Viewport.DevicePixelRatio = devicePixelRatio > 0.0 ? devicePixelRatio : 1.0;
    if (!m_Context)
        return;
    JSValue global = JS_GetGlobalObject(m_Context);
    JSValue vp = JS_GetPropertyStr(m_Context, global, "__luciaViewport");
    if (JS_IsObject(vp))
    {
        JS_SetPropertyStr(m_Context, vp, "width", JS_NewInt32(m_Context, m_Viewport.Width));
        JS_SetPropertyStr(m_Context, vp, "height", JS_NewInt32(m_Context, m_Viewport.Height));
        JS_SetPropertyStr(m_Context, vp, "dpr", JS_NewFloat64(m_Context, m_Viewport.DevicePixelRatio));
    }
    JS_FreeValue(m_Context, vp);
    JS_FreeValue(m_Context, global);
}

bool BrowserShims::StepFrame(QuickJsRuntime& runtime, std::string& outError)
{
    if (!m_Context)
        return true;

    const double now = NowMs();

    // Fire due timers
    std::vector<TimerEntry> dueTimers;
    std::vector<TimerEntry> remainingTimers;
    for (TimerEntry& entry : m_Timers)
    {
        if (entry.DueMs <= now)
            dueTimers.push_back(entry);
        else
            remainingTimers.push_back(entry);
    }
    m_Timers = std::move(remainingTimers);
    for (TimerEntry& entry : dueTimers)
    {
        JSValue res = JS_Call(m_Context, entry.Callback, JS_UNDEFINED, 0, nullptr);
        if (JS_IsException(res))
        {
            outError = runtime.ConsumeException();
            JS_FreeValue(m_Context, entry.Callback);
            for (const TimerEntry& rest : dueTimers)
            {
                if (rest.Id > entry.Id)
                    JS_FreeValue(m_Context, rest.Callback);
            }
            return false;
        }
        JS_FreeValue(m_Context, res);
        if (entry.Repeat)
        {
            entry.DueMs = now + entry.IntervalMs;
            m_Timers.push_back(entry);
        }
        else
        {
            JS_FreeValue(m_Context, entry.Callback);
        }
    }

    // Fire one frame's worth of rAF callbacks (re-queued rAFs run next frame)
    std::vector<RafEntry> batch;
    batch.swap(m_RafCallbacks);
    JSValue timeArg = JS_NewFloat64(m_Context, now);
    for (size_t i = 0; i < batch.size(); ++i)
    {
        JSValue res = JS_Call(m_Context, batch[i].Callback, JS_UNDEFINED, 1, &timeArg);
        JS_FreeValue(m_Context, batch[i].Callback);
        if (JS_IsException(res))
        {
            outError = runtime.ConsumeException();
            for (size_t j = i + 1; j < batch.size(); ++j)
                JS_FreeValue(m_Context, batch[j].Callback);
            JS_FreeValue(m_Context, timeArg);
            return false;
        }
        JS_FreeValue(m_Context, res);
    }
    JS_FreeValue(m_Context, timeArg);

    return runtime.DrainMicrotasks(outError);
}

} // namespace GameEngine::ThreeJsRuntime
