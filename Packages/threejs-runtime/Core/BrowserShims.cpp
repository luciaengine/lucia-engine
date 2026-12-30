#include "BrowserShims.h"

#include "QuickJsRuntime.h"

#include "Assets/ExtendedImageDecoders.h"
#include "Logger/Logger.h"
#include "Platform/HttpClient.h"

#include <stb_image.h>

#if defined(__APPLE__)
#include <CoreFoundation/CoreFoundation.h>
#include <CoreGraphics/CoreGraphics.h>
#include <ImageIO/ImageIO.h>
#endif

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cstring>
#include <fstream>
#include <random>
#include <string_view>

namespace GameEngine::ThreeJsRuntime
{

namespace
{

constexpr size_t kMaxRecordedLogs = 256;

const char* kDomShimScriptPart1 = R"JS(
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
            const inlineHandler = this['on' + event.type];
            if (typeof inlineHandler === 'function') {
                inlineHandler.call(this, event);
            }
            const list = this._listeners.get(event.type);
            if (!list) return !event.defaultPrevented;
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
            if (base && !pathPart.startsWith('file://') && !pathPart.startsWith('http://') && !pathPart.startsWith('https://')) {
                const baseHref = typeof base === 'string' ? base : (base.href || String(base));
                const baseClean = baseHref.split(/[?#]/)[0];
                if (pathPart.startsWith('/')) {
                    const m = baseClean.match(/^([a-zA-Z][a-zA-Z0-9+.-]*:\/\/[^/]*)/);
                    if (m && m[1] !== 'file://') {
                        pathPart = m[1] + pathPart;
                    }
                } else {
                    const lastSlash = baseClean.lastIndexOf('/');
                    const prefix = lastSlash >= 0 ? baseClean.slice(0, lastSlash + 1) : '';
                    pathPart = prefix + pathPart;
                }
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

    function decodeHtmlEntities(str) {
        return String(str)
            .replace(/&quot;/g, '"')
            .replace(/&apos;|&#39;/g, "'")
            .replace(/&lt;/g, '<')
            .replace(/&gt;/g, '>')
            .replace(/&amp;/g, '&')
            .replace(/&#(\d+);/g, (_m, d) => String.fromCodePoint(Number(d) || 0))
            .replace(/&#x([0-9a-fA-F]+);/g, (_m, h) => String.fromCodePoint(parseInt(h, 16) || 0));
    }

    function escapeHtmlAttr(str) {
        return String(str).replace(/&/g, '&amp;').replace(/"/g, '&quot;').replace(/</g, '&lt;').replace(/>/g, '&gt;');
    }

    function attrToDatasetKey(attr) {
        return attr.slice(5).replace(/-([a-zA-Z0-9])/g, (_m, ch) => ch.toUpperCase());
    }

    function datasetToAttrKey(key) {
        return 'data-' + String(key).replace(/[A-Z]/g, (ch) => '-' + ch.toLowerCase());
    }

    const kVoidHtmlTags = new Set([
        'area', 'base', 'br', 'col', 'embed', 'hr', 'img', 'input', 'link', 'meta',
        'param', 'source', 'track', 'wbr',
        'path', 'circle', 'rect', 'line', 'polygon', 'polyline', 'ellipse', 'use',
    ]);

    function splitSelectorParts(sel) {
        const parts = [];
        let cur = '';
        let quote = '';
        let bracket = 0;
        for (let i = 0; i < sel.length; ++i) {
            const ch = sel[i];
            if (quote) {
                cur += ch;
                if (ch === quote) quote = '';
                continue;
            }
            if (ch === '"' || ch === "'") {
                quote = ch;
                cur += ch;
            } else if (ch === '[') {
                bracket++;
                cur += ch;
            } else if (ch === ']') {
                if (bracket > 0) bracket--;
                cur += ch;
            } else if (ch === ',' && bracket === 0) {
                const t = cur.trim();
                if (t) parts.push(t);
                cur = '';
            } else {
                cur += ch;
            }
        }
        const tail = cur.trim();
        if (tail) parts.push(tail);
        return parts;
    }

    function matchCompoundSelector(el, compound) {
        if (!el || el.nodeType === 3 || !compound) return false;
        let rest = compound.trim();
        if (!rest) return false;
        if (rest === '*') return true;
        while (rest.length > 0) {
            if (rest.startsWith('[')) {
                const closeIdx = rest.indexOf(']');
                if (closeIdx < 0) return false;
                const inner = rest.slice(1, closeIdx);
                const eqIdx = inner.indexOf('=');
                if (eqIdx < 0) {
                    if (!el.hasAttribute || !el.hasAttribute(inner.trim())) return false;
                } else {
                    const key = inner.slice(0, eqIdx).trim();
                    let expected = inner.slice(eqIdx + 1).trim();
                    if ((expected.startsWith('"') && expected.endsWith('"')) ||
                        (expected.startsWith("'") && expected.endsWith("'"))) {
                        expected = expected.slice(1, -1);
                    }
                    if (!el.hasAttribute || !el.hasAttribute(key) || el.getAttribute(key) !== expected) return false;
                }
                rest = rest.slice(closeIdx + 1);
            } else if (rest.startsWith('#')) {
                const m = rest.match(/^#([a-zA-Z0-9_-]+)/);
                if (!m || el.id !== m[1]) return false;
                rest = rest.slice(m[0].length);
            } else if (rest.startsWith('.')) {
                const m = rest.match(/^\.([a-zA-Z0-9_-]+)/);
                if (!m || !el._classes || !el._classes.has(m[1])) return false;
                rest = rest.slice(m[0].length);
            } else {
                const m = rest.match(/^([a-zA-Z0-9_-]+|\*)/);
                if (!m) return false;
                if (m[1] !== '*' && el.tagName !== m[1].toUpperCase()) return false;
                rest = rest.slice(m[0].length);
            }
        }
        return true;
    }

    function matchSingleSelector(el, sel) {
        const tokens = [];
        let cur = '';
        let quote = '';
        let bracket = 0;
        for (let i = 0; i < sel.length; ++i) {
            const ch = sel[i];
            if (quote) {
                cur += ch;
                if (ch === quote) quote = '';
                continue;
            }
            if (ch === '"' || ch === "'") {
                quote = ch;
                cur += ch;
            } else if (ch === '[') {
                bracket++;
                cur += ch;
            } else if (ch === ']') {
                if (bracket > 0) bracket--;
                cur += ch;
            } else if (bracket === 0 && (ch === '>' || /\s/.test(ch))) {
                if (cur) { tokens.push(cur); cur = ''; }
                if (ch === '>') tokens.push('>');
            } else {
                cur += ch;
            }
        }
        if (cur) tokens.push(cur);
        if (tokens.length === 0) return false;
        let idx = tokens.length - 1;
        if (!matchCompoundSelector(el, tokens[idx])) return false;
        idx--;
        let ancestor = el.parentElement;
        while (idx >= 0) {
            let direct = false;
            if (tokens[idx] === '>') {
                direct = true;
                idx--;
                if (idx < 0) return false;
            }
            const part = tokens[idx];
            if (direct) {
                if (!ancestor || !matchCompoundSelector(ancestor, part)) return false;
                ancestor = ancestor.parentElement;
            } else {
                while (ancestor && !matchCompoundSelector(ancestor, part)) {
                    ancestor = ancestor.parentElement;
                }
                if (!ancestor) return false;
                ancestor = ancestor.parentElement;
            }
            idx--;
        }
        return true;
    }

    function registerSubtreeIds(node, doc) {
        if (!node || !doc || typeof node !== 'object') return;
        node.ownerDocument = doc;
        if (node.id) {
            if (!doc._elementsById) doc._elementsById = new Map();
            doc._elementsById.set(String(node.id), node);
        }
        if (Array.isArray(node.children)) {
            for (const ch of node.children) registerSubtreeIds(ch, doc);
        }
    }

    class HTMLElementShim extends EventTargetShim {
        constructor(tagName = 'div') {
            super();
            this.tagName = String(tagName).toUpperCase();
            this.nodeName = this.tagName;
            this.nodeType = 1;
            this.id = '';
            this.hidden = false;
            this.open = false;
            this.disabled = false;
            this.checked = false;
            this.value = '';
            this.innerText = '';
            this.dataset = {};
            this._capturedPointers = new Set();
            this._attributes = new Map();
            this.style = {
                width: '',
                height: '',
                touchAction: '',
                background: '',
                transform: '',
                setProperty(k, v) { this[k] = String(v); },
                getPropertyValue(k) { return this[k] || ''; },
            };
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
            this.childNodes = [];
            this.children = [];
            this.ownerDocument = null;
            this.parentNode = null;
            this.parentElement = null;
            this._selectedIndex = -1;
        }
        get options() {
            return this.children.filter((c) => c && c.tagName === 'OPTION');
        }
        get selectedIndex() {
            if (this.tagName !== 'SELECT') return -1;
            const opts = this.options;
            if (opts.length === 0) return -1;
            if (this._selectedIndex >= 0 && this._selectedIndex < opts.length) return this._selectedIndex;
            const byVal = opts.findIndex((o) => ((o.value || o.textContent) === this.value));
            if (byVal >= 0) return byVal;
            const byAttr = opts.findIndex((o) => o.hasAttribute('selected'));
            return byAttr >= 0 ? byAttr : 0;
        }
        set selectedIndex(idx) {
            if (this.tagName !== 'SELECT') return;
            const opts = this.options;
            const i = idx | 0;
            this._selectedIndex = (i >= 0 && i < opts.length) ? i : -1;
            if (this._selectedIndex >= 0) {
                const o = opts[this._selectedIndex];
                this.value = o.value || o.textContent || '';
            }
        }
        get firstChild() { return this.childNodes.length > 0 ? this.childNodes[0] : null; }
        get lastChild() { return this.childNodes.length > 0 ? this.childNodes[this.childNodes.length - 1] : null; }
        get firstElementChild() { return this.children.length > 0 ? this.children[0] : null; }
        get lastElementChild() { return this.children.length > 0 ? this.children[this.children.length - 1] : null; }
        get nextSibling() {
            if (!this.parentNode || !Array.isArray(this.parentNode.childNodes)) return null;
            const i = this.parentNode.childNodes.indexOf(this);
            return i >= 0 && i + 1 < this.parentNode.childNodes.length ? this.parentNode.childNodes[i + 1] : null;
        }
        get previousSibling() {
            if (!this.parentNode || !Array.isArray(this.parentNode.childNodes)) return null;
            const i = this.parentNode.childNodes.indexOf(this);
            return i > 0 ? this.parentNode.childNodes[i - 1] : null;
        }
        get nextElementSibling() {
            if (!this.parentNode || !Array.isArray(this.parentNode.children)) return null;
            const i = this.parentNode.children.indexOf(this);
            return i >= 0 && i + 1 < this.parentNode.children.length ? this.parentNode.children[i + 1] : null;
        }
        get previousElementSibling() {
            if (!this.parentNode || !Array.isArray(this.parentNode.children)) return null;
            const i = this.parentNode.children.indexOf(this);
            return i > 0 ? this.parentNode.children[i - 1] : null;
        }
        get textContent() {
            let out = '';
            for (const c of this.childNodes) {
                out += c && typeof c.textContent === 'string' ? c.textContent : '';
            }
            return out;
        }
        set textContent(v) {
            const s = v === undefined || v === null ? '' : String(v);
            this._clearChildren();
            if (s.length > 0) {
                this.appendChild({ nodeType: 3, textContent: s, parentNode: this });
            }
        }
        get innerHTML() {
            let out = '';
            for (const c of this.childNodes) {
                if (!c) continue;
                if (c.nodeType === 3) {
                    out += String(c.textContent || '');
                } else {
                    const tag = String(c.tagName || 'div').toLowerCase();
                    let attrs = '';
                    if (c._attributes) {
                        for (const [k, v] of c._attributes.entries()) {
                            attrs += ` ${k}="${escapeHtmlAttr(v)}"`;
                        }
                    }
                    out += `<${tag}${attrs}>${c.innerHTML || ''}</${tag}>`;
                }
            }
            return out;
        }
        set innerHTML(html) {
            this._clearChildren();
            const src = String(html ?? '');
            if (!src) return;
            const doc = this.ownerDocument || global.document;
            const stack = [this];
            let i = 0;
            const len = src.length;
            const appendText = (raw) => {
                if (!raw) return;
                const decoded = decodeHtmlEntities(raw);
                if (!decoded) return;
                stack[stack.length - 1].appendChild({ nodeType: 3, textContent: decoded });
            };
            while (i < len) {
                const lt = src.indexOf('<', i);
                if (lt < 0) {
                    appendText(src.slice(i));
                    break;
                }
                if (lt > i) {
                    appendText(src.slice(i, lt));
                }
                if (src.startsWith('<!--', lt)) {
                    const end = src.indexOf('-->', lt + 4);
                    i = end >= 0 ? end + 3 : len;
                    continue;
                }
                if (src.startsWith('</', lt)) {
                    const gt = src.indexOf('>', lt + 2);
                    if (gt < 0) break;
                    const closeTag = src.slice(lt + 2, gt).trim().toUpperCase();
                    while (stack.length > 1) {
                        const popped = stack.pop();
                        if (popped.tagName === closeTag) break;
                    }
                    i = gt + 1;
                    continue;
                }
                // Parse opening tag taking care of quoted attribute values containing '>'
                let pos = lt + 1;
                let quote = '';
                while (pos < len) {
                    const ch = src[pos];
                    if (quote) {
                        if (ch === quote) quote = '';
                    } else if (ch === '"' || ch === "'") {
                        quote = ch;
                    } else if (ch === '>') {
                        break;
                    }
                    pos++;
                }
                if (pos >= len) break;
                const tagInner = src.slice(lt + 1, pos).trim();
                i = pos + 1;
                if (!tagInner || tagInner.startsWith('!')) continue;
                let selfClosing = false;
                let cleanInner = tagInner;
                if (cleanInner.endsWith('/')) {
                    selfClosing = true;
                    cleanInner = cleanInner.slice(0, -1).trim();
                }
                const spaceMatch = cleanInner.match(/^([^\s/]+)([\s\S]*)$/);
                if (!spaceMatch) continue;
                const tagName = spaceMatch[1].toLowerCase();
                const attrSrc = spaceMatch[2];
                const el = doc.createElement(tagName);
                el.ownerDocument = doc;
                let aIdx = 0;
                while (aIdx < attrSrc.length) {
                    while (aIdx < attrSrc.length && /\s/.test(attrSrc[aIdx])) aIdx++;
                    if (aIdx >= attrSrc.length) break;
                    const nameStart = aIdx;
                    while (aIdx < attrSrc.length && !/[\s=]/.test(attrSrc[aIdx])) aIdx++;
                    const attrName = attrSrc.slice(nameStart, aIdx);
                    while (aIdx < attrSrc.length && /\s/.test(attrSrc[aIdx])) aIdx++;
                    let attrVal = '';
                    if (aIdx < attrSrc.length && attrSrc[aIdx] === '=') {
                        aIdx++;
                        while (aIdx < attrSrc.length && /\s/.test(attrSrc[aIdx])) aIdx++;
                        if (aIdx < attrSrc.length && (attrSrc[aIdx] === '"' || attrSrc[aIdx] === "'")) {
                            const q = attrSrc[aIdx++];
                            const vStart = aIdx;
                            while (aIdx < attrSrc.length && attrSrc[aIdx] !== q) aIdx++;
                            attrVal = decodeHtmlEntities(attrSrc.slice(vStart, aIdx));
                            if (aIdx < attrSrc.length && attrSrc[aIdx] === q) aIdx++;
                        } else {
                            const vStart = aIdx;
                            while (aIdx < attrSrc.length && !/\s/.test(attrSrc[aIdx])) aIdx++;
                            attrVal = decodeHtmlEntities(attrSrc.slice(vStart, aIdx));
                        }
                    }
                    if (attrName) el.setAttribute(attrName, attrVal);
                }
                stack[stack.length - 1].appendChild(el);
                if (tagName === 'script' || tagName === 'style') {
                    const closeRe = new RegExp('</' + tagName + '\\s*>', 'i');
                    const m = closeRe.exec(src.slice(i));
                    if (m) i += m.index + m[0].length;
                    continue;
                }
                if (!selfClosing && !kVoidHtmlTags.has(tagName)) {
                    stack.push(el);
                }
            }
        }
        _clearChildren() {
            for (const c of this.childNodes) {
                if (c && typeof c === 'object') {
                    c.parentNode = null;
                    if ('parentElement' in c) c.parentElement = null;
                }
            }
            this.childNodes = [];
            this.children = [];
        }
        _detachChild(child) {
            if (!child || typeof child !== 'object') return;
            const ni = this.childNodes.indexOf(child);
            if (ni >= 0) this.childNodes.splice(ni, 1);
            const ei = this.children.indexOf(child);
            if (ei >= 0) this.children.splice(ei, 1);
            if (child.parentNode === this) {
                child.parentNode = null;
                if ('parentElement' in child) child.parentElement = null;
            }
        }
        getRootNode() { return this.ownerDocument || global.document; }
        appendChild(child) {
            if (!child || typeof child !== 'object') return child;
            if (child.tagName === '#FRAGMENT') {
                const items = [...child.childNodes];
                for (const item of items) this.appendChild(item);
                return child;
            }
            if (child.parentNode && typeof child.parentNode._detachChild === 'function') {
                child.parentNode._detachChild(child);
            }
            child.parentNode = this;
            this.childNodes.push(child);
            if (child.nodeType !== 3) {
                child.parentElement = this;
                this.children.push(child);
                registerSubtreeIds(child, this.ownerDocument || global.document);
            }
            return child;
        }
        insertBefore(newNode, refNode) {
            if (!refNode) return this.appendChild(newNode);
            if (!newNode || typeof newNode !== 'object') return newNode;
            if (newNode.parentNode && typeof newNode.parentNode._detachChild === 'function') {
                newNode.parentNode._detachChild(newNode);
            }
            const idx = this.childNodes.indexOf(refNode);
            if (idx < 0) return this.appendChild(newNode);
            newNode.parentNode = this;
            this.childNodes.splice(idx, 0, newNode);
            if (newNode.nodeType !== 3) {
                newNode.parentElement = this;
                this.children = this.childNodes.filter((n) => n && n.nodeType !== 3);
                registerSubtreeIds(newNode, this.ownerDocument || global.document);
            }
            return newNode;
        }
        removeChild(child) {
            this._detachChild(child);
            return child;
        }
        append(...nodes) {
            for (const n of nodes) {
                if (typeof n === 'string') {
                    this.appendChild({ nodeType: 3, textContent: n });
                } else if (n && typeof n === 'object') {
                    this.appendChild(n);
                }
            }
        }
        prepend(...nodes) {
            let ref = this.firstChild;
            for (const n of nodes) {
                const node = typeof n === 'string' ? { nodeType: 3, textContent: n } : n;
                if (node && typeof node === 'object') this.insertBefore(node, ref);
            }
        }
        replaceChildren(...nodes) {
            this._clearChildren();
            this.append(...nodes);
        }
        cloneNode(deep = false) {
            const doc = this.ownerDocument || global.document;
            const clone = doc.createElement(this.tagName.toLowerCase());
            clone.ownerDocument = doc;
            for (const [k, v] of this._attributes.entries()) {
                clone.setAttribute(k, v);
            }
            for (const [k, v] of Object.entries(this.dataset)) {
                clone.dataset[k] = v;
            }
            for (const cls of this._classes) clone._classes.add(cls);
            for (const [k, v] of Object.entries(this.style)) {
                if (typeof v !== 'function') clone.style[k] = v;
            }
            clone.hidden = this.hidden;
            clone.open = this.open;
            clone.disabled = this.disabled;
            clone.checked = this.checked;
            if (deep) {
                for (const c of this.childNodes) {
                    if (c.nodeType === 3) {
                        clone.appendChild({ nodeType: 3, textContent: c.textContent });
                    } else if (typeof c.cloneNode === 'function') {
                        clone.appendChild(c.cloneNode(true));
                    }
                }
            }
            return clone;
        }
        getBoundingClientRect() {
            return { left: 0, top: 0, width: 0, height: 0, right: 0, bottom: 0, x: 0, y: 0 };
        }
        showModal() {
            this.open = true;
            this.setAttribute('open', '');
        }
        close() {
            this.open = false;
            this.removeAttribute('open');
        }
        matches(selector) {
            const raw = String(selector || '').trim();
            if (!raw) return false;
            for (const part of splitSelectorParts(raw)) {
                if (matchSingleSelector(this, part)) return true;
            }
            return false;
        }
        querySelector(selector) {
            for (const c of this.children) {
                if (c && typeof c.matches === 'function' && c.matches(selector)) return c;
                if (c && typeof c.querySelector === 'function') {
                    const nested = c.querySelector(selector);
                    if (nested) return nested;
                }
            }
            return null;
        }
        querySelectorAll(selector) {
            const out = [];
            for (const c of this.children) {
                if (c && typeof c.matches === 'function' && c.matches(selector)) out.push(c);
                if (c && typeof c.querySelectorAll === 'function') out.push(...c.querySelectorAll(selector));
            }
            return out;
        }
        closest(selector) {
            let cur = this;
            while (cur && typeof cur.matches === 'function') {
                if (cur.matches(selector)) return cur;
                cur = cur.parentElement;
            }
            return null;
        }
        get valueAsNumber() { return Number(this.value); }
        set valueAsNumber(v) { this.value = String(v); }
        setPointerCapture(id) { this._capturedPointers.add(id); }
        releasePointerCapture(id) {
            if (this._capturedPointers.delete(id)) {
                this.dispatchEvent({ type: 'lostpointercapture', pointerId: id, target: this });
            }
        }
        contains(other) {
            let cur = other;
            while (cur) {
                if (cur === this) return true;
                cur = cur.parentNode;
            }
            return false;
        }
        focus() {}
        blur() {}
        requestPointerLock() {
            const doc = this.ownerDocument || global.document;
            if (doc) {
                doc._pendingPointerLockElement = this;
                const p = new Promise((resolve, reject) => {
                    if (!doc._pointerLockResolvers) doc._pointerLockResolvers = [];
                    doc._pointerLockResolvers.push({ resolve, reject });
                });
                if (typeof global.__luciaSetPointerLockRequested === 'function') {
                    global.__luciaSetPointerLockRequested(true);
                }
                return p;
            }
            return Promise.resolve();
        }
        click() {
            this.dispatchEvent({ type: 'click', detail: 0, target: this });
        }
        getElementsByTagName(tag) {
            return this.querySelectorAll(String(tag || '*'));
        }
        hasAttribute(k) {
            const key = String(k);
            if (this._attributes.has(key) || this._attributes.has(key.toLowerCase())) return true;
            const lower = key.toLowerCase();
            if (lower === 'hidden') return !!this.hidden;
            if (lower === 'open') return !!this.open;
            if (lower === 'disabled') return !!this.disabled;
            if (lower === 'checked') return !!this.checked;
            if (lower.startsWith('data-')) {
                const dsKey = attrToDatasetKey(lower);
                return Object.prototype.hasOwnProperty.call(this.dataset, dsKey);
            }
            return false;
        }
        setAttribute(k, v) {
            const key = String(k);
            const lower = key.toLowerCase();
            const val = v === undefined || v === null ? '' : String(v);
            this._attributes.set(key, val);
            if (lower === 'id') {
                this.id = val;
                const doc = this.ownerDocument || global.document;
                if (doc && val) {
                    if (!doc._elementsById) doc._elementsById = new Map();
                    doc._elementsById.set(val, this);
                }
            } else if (lower === 'class') {
                this._classes.clear();
                for (const tok of val.split(/\s+/)) {
                    if (tok) this._classes.add(tok);
                }
            } else if (lower === 'hidden') {
                this.hidden = val !== 'false';
            } else if (lower === 'open') {
                this.open = val !== 'false';
            } else if (lower === 'disabled') {
                this.disabled = val !== 'false';
            } else if (lower === 'checked') {
                this.checked = val !== 'false';
            } else if (lower === 'value') {
                this.value = val;
            } else if (lower.startsWith('data-')) {
                this.dataset[attrToDatasetKey(lower)] = val;
            }
        }
        getAttribute(k) {
            const key = String(k);
            if (this._attributes.has(key)) return this._attributes.get(key);
            const lower = key.toLowerCase();
            if (this._attributes.has(lower)) return this._attributes.get(lower);
            if (lower.startsWith('data-')) {
                const dsKey = attrToDatasetKey(lower);
                if (Object.prototype.hasOwnProperty.call(this.dataset, dsKey)) {
                    return String(this.dataset[dsKey]);
                }
            }
            if (lower === 'class' && this._classes.size > 0) return Array.from(this._classes).join(' ');
            if (lower === 'id' && this.id) return this.id;
            return null;
        }
        removeAttribute(k) {
            const key = String(k);
            const lower = key.toLowerCase();
            this._attributes.delete(key);
            this._attributes.delete(lower);
            if (lower === 'class') this._classes.clear();
            else if (lower === 'hidden') this.hidden = false;
            else if (lower === 'open') this.open = false;
            else if (lower === 'disabled') this.disabled = false;
            else if (lower === 'checked') this.checked = false;
            else if (lower === 'value') this.value = '';
            else if (lower.startsWith('data-')) {
                delete this.dataset[attrToDatasetKey(lower)];
            }
        }
        remove() {
            if (this.parentNode && typeof this.parentNode._detachChild === 'function') {
                this.parentNode._detachChild(this);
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
            if (x1 <= x0 || y1 <= y0) return;
            const u32 = new Uint32Array(data.buffer, data.byteOffset, w * h);
            const packed = ((alpha & 255) << 24) | ((b & 255) << 16) | ((g & 255) << 8) | (r & 255);
            if (x0 === 0 && x1 === w && y0 === 0 && y1 === h) { u32.fill(packed); return; }
            for (let py = y0; py < y1; ++py) {
                const row = py * w;
                u32.fill(packed, row + x0, row + x1);
            }
        }
        clearRect(x, y, rw, rh) {
            const { w, h, data } = this._ensureRgba();
            const x0 = Math.max(0, Math.floor(Number(x) || 0));
            const y0 = Math.max(0, Math.floor(Number(y) || 0));
            const x1 = Math.min(w, Math.ceil((Number(x) || 0) + (Number(rw) || 0)));
            const y1 = Math.min(h, Math.ceil((Number(y) || 0) + (Number(rh) || 0)));
            if (x1 <= x0 || y1 <= y0) return;
            const u32 = new Uint32Array(data.buffer, data.byteOffset, w * h);
            if (x0 === 0 && x1 === w && y0 === 0 && y1 === h) { u32.fill(0); return; }
            for (let py = y0; py < y1; ++py) {
                const row = py * w;
                u32.fill(0, row + x0, row + x1);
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
        drawImage(source, sx, sy, sw, sh, dx, dy, dw, dh) {
            if (!source) return;
            const srcW = source.width | 0;
            const srcH = source.height | 0;
            const srcPx = source.__luciaRgba || source.data;
            if (!srcPx || srcW <= 0 || srcH <= 0) return;
            const { w, h, data } = this._ensureRgba();
            let sX = 0, sY = 0, sW = srcW, sH = srcH, dX = 0, dY = 0, dW = w, dH = h;
            if (arguments.length === 3) { dX = sx | 0; dY = sy | 0; dW = srcW; dH = srcH; }
            else if (arguments.length === 5) { dX = sx | 0; dY = sy | 0; dW = Math.max(1, sw | 0); dH = Math.max(1, sh | 0); }
            else if (arguments.length >= 9) { sX = sx | 0; sY = sy | 0; sW = Math.max(1, sw | 0); sH = Math.max(1, sh | 0); dX = dx | 0; dY = dy | 0; dW = Math.max(1, dw | 0); dH = Math.max(1, dh | 0); }
            if (sX === 0 && sY === 0 && dX === 0 && dY === 0 && sW === srcW && sH === srcH && dW === w && dH === h && srcW === w && srcH === h && srcPx.byteLength === data.byteLength) {
                data.set(srcPx);
                return;
            }
            const dstU32 = new Uint32Array(data.buffer, data.byteOffset, w * h);
            const srcAligned = (srcPx.byteOffset % 4 === 0) && (srcPx.byteLength >= srcW * srcH * 4);
            if (sW === dW && sH === dH && srcAligned) {
                const srcU32 = new Uint32Array(srcPx.buffer, srcPx.byteOffset, srcW * srcH);
                const xStart = Math.max(0, -dX, -sX);
                const xEnd = Math.min(dW, w - dX, srcW - sX);
                const yStart = Math.max(0, -dY, -sY);
                const yEnd = Math.min(dH, h - dY, srcH - sY);
                if (xEnd <= xStart || yEnd <= yStart) return;
                for (let y = yStart; y < yEnd; ++y) {
                    const si = (sY + y) * srcW + (sX + xStart);
                    const di = (dY + y) * w + (dX + xStart);
                    dstU32.set(srcU32.subarray(si, si + (xEnd - xStart)), di);
                }
                return;
            }
            const srcU32 = srcAligned ? new Uint32Array(srcPx.buffer, srcPx.byteOffset, srcW * srcH) : null;
            for (let y = 0; y < dH; ++y) {
                const yy = dY + y;
                if (yy < 0 || yy >= h) continue;
                const syIdx = Math.min(srcH - 1, Math.max(0, sY + Math.floor((y * sH) / dH)));
                const dRow = yy * w;
                const sRow = syIdx * srcW;
                for (let x = 0; x < dW; ++x) {
                    const xx = dX + x;
                    if (xx < 0 || xx >= w) continue;
                    const sxIdx = Math.min(srcW - 1, Math.max(0, sX + Math.floor((x * sW) / dW)));
                    if (srcU32) {
                        dstU32[dRow + xx] = srcU32[sRow + sxIdx];
                    } else {
                        const si = (sRow + sxIdx) * 4;
                        const di = (dRow + xx) * 4;
                        data[di] = srcPx[si]; data[di + 1] = srcPx[si + 1]; data[di + 2] = srcPx[si + 2]; data[di + 3] = srcPx[si + 3];
                    }
                }
            }
        }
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
        getContext(type, options) {
            if (type === '2d') {
                if (!this._ctx2d) this._ctx2d = new Canvas2DContextShim(this);
                return this._ctx2d;
            }
            if ((type === 'webgl2' || type === 'webgl' || type === 'experimental-webgl') &&
                typeof globalThis.__luciaCreateWebGL2Context === 'function') {
                if (!this._glCtx) this._glCtx = globalThis.__luciaCreateWebGL2Context(this, options || {});
                return this._glCtx;
            }
            if (type === 'webgpu' && typeof globalThis.__luciaCreateWebGpuContext === 'function') {
                if (!this._gpuCtx) this._gpuCtx = globalThis.__luciaCreateWebGpuContext(this, options || {});
                return this._gpuCtx;
            }
            return null;
        }
        transferControlToOffscreen() { return this; }
    }

    class ImageShim extends HTMLElementShim {
        constructor() {
            super('img');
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
        setAttribute(k, v) {
            super.setAttribute(k, v);
            if (String(k).toLowerCase() === 'src') {
                this.src = v;
            }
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
            this.hidden = false;
            this.readyState = 'complete';
            this.title = '';
            this.fonts = { ready: Promise.resolve(), load: async () => [] };
            this.baseURI = __luciaBaseUri;
            this.activeElement = null;
            this.pointerLockElement = null;
            this.onpointerlockchange = null;
            this.onpointerlockerror = null;
            this._pendingPointerLockElement = null;
            this._pointerLockResolvers = [];
            this.fullscreenElement = null;
            this.fullscreenEnabled = false;
            this.head = new HTMLElementShim('head');
            this.head.ownerDocument = this;
            this.body = new HTMLElementShim('body');
            this.body.ownerDocument = this;
            this.documentElement = this.body;
        }
        exitPointerLock() {
            this._pendingPointerLockElement = null;
            const resolvers = this._pointerLockResolvers ? this._pointerLockResolvers.splice(0) : [];
            for (const entry of resolvers) {
                entry.reject(new Error('Pointer lock exited before activation'));
            }
            if (typeof global.__luciaSetPointerLockRequested === 'function') {
                global.__luciaSetPointerLockRequested(false);
            }
            if (this.pointerLockElement !== null) {
                this.pointerLockElement = null;
                const ev = { type: 'pointerlockchange', target: this };
                if (typeof this.onpointerlockchange === 'function') this.onpointerlockchange(ev);
                this.dispatchEvent(ev);
            }
        }
        exitFullscreen() { this.fullscreenElement = null; }
        getElementsByTagName(tag) { return this.body.querySelectorAll(String(tag || '*')); }
        createTextNode(text) { return { nodeType: 3, textContent: String(text || '') }; }
        createDocumentFragment() { return new HTMLElementShim('#fragment'); }
        querySelectorAll(selector) {
            const raw = String(selector || '').trim();
            if (!raw) return [];
            const out = [];
            for (const part of splitSelectorParts(raw)) {
                for (const root of [this.head, this.body]) {
                    for (const el of root.querySelectorAll(part)) {
                        if (!out.includes(el)) out.push(el);
                    }
                }
            }
            return out;
        }
        createElement(tag) {
            const lower = String(tag).toLowerCase();
            if (lower === 'canvas') {
                const c = new HTMLCanvasElementShim();
                c.ownerDocument = this;
                return c;
            }
            if (lower === 'img') {
                const im = new ImageShim();
                im.ownerDocument = this;
                return im;
            }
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
            const raw = String(selector || '').trim();
            if (!raw) return null;
            for (const part of splitSelectorParts(raw)) {
                const found = this.body.querySelector(part) || this.head.querySelector(part);
                if (found) return found;
            }
            if (raw.toLowerCase() === 'canvas') {
                if (!this._primaryCanvas) this._primaryCanvas = this.createElement('canvas');
                return this._primaryCanvas;
            }
            if (/^#[A-Za-z0-9_-]+$/.test(raw)) {
                return this.getElementById(raw.slice(1));
            }
            return null;
        }
    }
)JS";

const char* kDomShimScriptPart2 = R"JS(
    class HeadersShim {
        constructor(init) {
            this._map = new Map();
            if (init && typeof init === 'object') {
                const entries = typeof init.entries === 'function' ? init.entries() : Object.entries(init);
                for (const [k, v] of entries) this._map.set(String(k).toLowerCase(), String(v));
            }
        }
        get(name) { return this._map.get(String(name).toLowerCase()) ?? null; }
        has(name) { return this._map.has(String(name).toLowerCase()); }
        set(name, val) { this._map.set(String(name).toLowerCase(), String(val)); }
        forEach(cb, thisArg) { for (const [k, v] of this._map.entries()) cb.call(thisArg, v, k, this); }
        entries() { return this._map.entries(); }
        [Symbol.iterator]() { return this._map.entries(); }
    }

    class ReadableStreamShim {
        constructor(bytes) {
            this._bytes = bytes;
            this._done = false;
            this.locked = false;
        }
        getReader() {
            const self = this;
            this.locked = true;
            return {
                async read() {
                    if (self._done || !self._bytes || self._bytes.byteLength === 0) {
                        self._done = true;
                        return { done: true, value: undefined };
                    }
                    self._done = true;
                    return { done: false, value: self._bytes };
                },
                releaseLock() { self.locked = false; },
                async cancel() { self._done = true; },
            };
        }
        async cancel() { this._done = true; }
    }

    class ResponseShim {
        constructor(bytes, init = {}) {
            this._bytes = bytes instanceof Uint8Array ? bytes : new Uint8Array(bytes || 0);
            this.status = init.status ?? 200;
            this.statusText = init.statusText ?? (this.status >= 200 && this.status < 300 ? 'OK' : 'Error');
            this.ok = this.status >= 200 && this.status < 300;
            this.url = init.url || '';
            this.headers = new HeadersShim(init.headers);
            this.body = new ReadableStreamShim(this._bytes);
            this.bodyUsed = false;
        }
        async arrayBuffer() { this.bodyUsed = true; return this._bytes.slice().buffer; }
        async text() { this.bodyUsed = true; return __luciaUtf8Decode(this._bytes); }
        async json() { this.bodyUsed = true; return JSON.parse(__luciaUtf8Decode(this._bytes)); }
        async blob() { this.bodyUsed = true; return new BlobShim([this._bytes], { type: this.headers.get('content-type') || '' }); }
        clone() { return new ResponseShim(this._bytes.slice(), { status: this.status, statusText: this.statusText, url: this.url, headers: this.headers }); }
    }

    class AbortSignalShim extends EventTargetShim {
        constructor() { super(); this.aborted = false; this.reason = undefined; this.onabort = null; }
        throwIfAborted() { if (this.aborted) throw this.reason || new Error('Aborted'); }
    }

    class AbortControllerShim {
        constructor() { this.signal = new AbortSignalShim(); }
        abort(reason) {
            if (this.signal.aborted) return;
            this.signal.aborted = true;
            this.signal.reason = reason ?? new Error('AbortError');
            const ev = { type: 'abort', target: this.signal };
            if (typeof this.signal.onabort === 'function') this.signal.onabort(ev);
            this.signal.dispatchEvent(ev);
        }
    }

    async function fetchShim(input, init = {}) {
        if (init && init.signal && init.signal.aborted) {
            throw init.signal.reason || new Error('AbortError');
        }
        const url = typeof input === 'string' ? input : (input && input.url ? input.url : String(input));
        const res = __luciaFetchRaw(url);
        if (!res || !res.bytes) {
            return new ResponseShim(new Uint8Array(0), {
                status: (res && res.status) || 404,
                statusText: 'Not Found',
                url,
                headers: (res && res.headers) || {},
            });
        }
        return new ResponseShim(res.bytes, {
            status: res.status || 200,
            statusText: res.ok ? 'OK' : 'Error',
            url: res.url || url,
            headers: res.headers || {},
        });
    }

    async function createImageBitmapShim(source, options = {}) {
        let width = 0, height = 0, srcRgba = null;
        if ((source instanceof ImageShim || source instanceof HTMLCanvasElementShim || source instanceof OffscreenCanvasShim) && source.__luciaRgba) {
            width = source.width | 0;
            height = source.height | 0;
            srcRgba = source.__luciaRgba;
        } else if (source && source.data && source.width > 0 && source.height > 0) {
            width = source.width | 0;
            height = source.height | 0;
            srcRgba = source.data instanceof Uint8Array ? source.data : new Uint8Array(source.data.buffer, source.data.byteOffset, source.data.byteLength);
        } else if (source instanceof BlobShim) {
            const decoded = __luciaDecodeImage(source._bytes);
            if (decoded) {
                width = decoded.width;
                height = decoded.height;
                srcRgba = decoded.rgba;
            }
        }
        if (!srcRgba || width <= 0 || height <= 0) {
            throw new Error('createImageBitmap: unsupported or invalid image source');
        }
        let rgba = new Uint8Array(srcRgba);
        if (options && options.imageOrientation === 'flipY' && height > 1) {
            const rowBytes = width * 4;
            const flipped = new Uint8Array(rgba.length);
            for (let y = 0; y < height; ++y) {
                flipped.set(rgba.subarray((height - 1 - y) * rowBytes, (height - y) * rowBytes), y * rowBytes);
            }
            rgba = flipped;
        }
        return {
            width,
            height,
            __luciaRgba: rgba,
            close() {},
        };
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
            if (dest && typeof dest === 'object') {
                if (typeof dest._id === 'number') {
                    __luciaAudioConnect(this._id, dest._id);
                } else if (typeof dest._nodeId === 'number' && typeof dest._paramId === 'number') {
                    __luciaAudioConnectParam(this._id, dest._nodeId, dest._paramId);
                }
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

    const _activeWorklets = new Set();

    class AudioWorkletNodeShim extends AudioNodeShim {
        constructor(context, name, options = {}) {
            super(context, __luciaAudioCreateNode(7));
            this._name = String(name || '');
            this._options = options || {};
            this.parameters = new Map();
            const procCtor = context && context._workletProcessors ? context._workletProcessors.get(this._name) : null;
            const nodePort = {
                onmessage: null,
                _listeners: new Map(),
                addEventListener(t, fn) {
                    if (typeof fn !== 'function') return;
                    let l = this._listeners.get(t);
                    if (!l) { l = []; this._listeners.set(t, l); }
                    l.push(fn);
                },
                removeEventListener(t, fn) {
                    const l = this._listeners.get(t);
                    if (!l) return;
                    const idx = l.indexOf(fn);
                    if (idx >= 0) l.splice(idx, 1);
                },
                postMessage(msg) {
                    if (!procPort) return;
                    const ev = { data: msg, type: 'message' };
                    queueMicrotask(() => {
                        if (typeof procPort.onmessage === 'function') procPort.onmessage(ev);
                        const ls = procPort._listeners.get('message');
                        if (ls) for (const fn of [...ls]) fn(ev);
                    });
                },
                start() {},
                close() {},
            };
            const procPort = {
                onmessage: null,
                _listeners: new Map(),
                addEventListener(t, fn) {
                    if (typeof fn !== 'function') return;
                    let l = this._listeners.get(t);
                    if (!l) { l = []; this._listeners.set(t, l); }
                    l.push(fn);
                },
                removeEventListener(t, fn) {
                    const l = this._listeners.get(t);
                    if (!l) return;
                    const idx = l.indexOf(fn);
                    if (idx >= 0) l.splice(idx, 1);
                },
                postMessage(msg) {
                    const ev = { data: msg, type: 'message' };
                    queueMicrotask(() => {
                        if (typeof nodePort.onmessage === 'function') nodePort.onmessage(ev);
                        const ls = nodePort._listeners.get('message');
                        if (ls) for (const fn of [...ls]) fn(ev);
                    });
                },
                start() {},
                close() {},
            };
            this.port = nodePort;
            this._processor = null;
            if (typeof procCtor === 'function') {
                global.__luciaPendingWorkletPort = procPort;
                try {
                    this._processor = new procCtor(options);
                } finally {
                    global.__luciaPendingWorkletPort = null;
                }
                if (this._processor && !this._processor.port) this._processor.port = procPort;
                if (typeof procCtor.parameterDescriptors === 'object' && Array.isArray(procCtor.parameterDescriptors)) {
                    for (const desc of procCtor.parameterDescriptors) {
                        if (desc && desc.name) {
                            this.parameters.set(desc.name, new AudioParamShim(this._id, 0, desc.defaultValue ?? 0, desc.minValue ?? -3.4e38, desc.maxValue ?? 3.4e38));
                        }
                    }
                }
            }
            this._outL = new Float32Array(128);
            this._outR = new Float32Array(128);
            _activeWorklets.add(this);
        }
        _pump(blocks) {
            if (!this._processor || typeof this._processor.process !== 'function') return;
            const outputs = [[this._outL, this._outR]];
            const inputs = [[new Float32Array(128), new Float32Array(128)]];
            const params = {};
            for (const [k, p] of this.parameters.entries()) params[k] = new Float32Array([p.value]);
            for (let b = 0; b < blocks; ++b) {
                this._outL.fill(0);
                this._outR.fill(0);
                let keep = false;
                try {
                    keep = Boolean(this._processor.process(inputs, outputs, params));
                } catch (e) {
                    console.error('[AudioWorkletProcessor error]', e && e.message ? e.message : e);
                    _activeWorklets.delete(this);
                    return;
                }
                __luciaAudioPushWorkletSamples(this._id, this._outL, this._outR);
                if (!keep) {
                    // Continue only if process returns true
                }
            }
        }
    }

    global.__luciaPumpAudioWorklets = (framesNeeded) => {
        if (_activeWorklets.size === 0 || __luciaAudioState() !== 'running') return;
        const blocks = Math.max(1, Math.min(16, Math.round((Number(framesNeeded) || 768) / 128)));
        for (const w of [..._activeWorklets]) w._pump(blocks);
    };

    class AudioWorkletProcessorShim {
        constructor() {
            this.port = global.__luciaPendingWorkletPort || { postMessage() {}, onmessage: null, addEventListener() {} };
        }
    }

    class AudioContextShim extends EventTargetShim {
        constructor(options = {}) {
            super();
            this.sampleRate = 48000;
            this.destination = new AudioNodeShim(this, 1);
            this.destination.numberOfOutputs = 0;
            this._workletProcessors = new Map();
            const selfCtx = this;
            this.audioWorklet = {
                async addModule(url) {
                    const resolved = String(url || '');
                    const res = __luciaFetchRaw(resolved);
                    if (!res || !res.bytes) throw new Error('AudioWorklet addModule failed: ' + resolved);
                    const src = __luciaUtf8Decode(res.bytes);
                    const prevReg = global.registerProcessor;
                    const prevProc = global.AudioWorkletProcessor;
                    const prevSampleRate = global.sampleRate;
                    const prevCurrentTime = global.currentTime;
                    global.AudioWorkletProcessor = AudioWorkletProcessorShim;
                    global.sampleRate = selfCtx.sampleRate;
                    Object.defineProperty(global, 'currentTime', { get: () => selfCtx.currentTime, configurable: true });
                    global.registerProcessor = (name, ctor) => { selfCtx._workletProcessors.set(String(name), ctor); };
                    try {
                        (0, eval)(src);
                    } finally {
                        global.registerProcessor = prevReg;
                        global.AudioWorkletProcessor = prevProc;
                        if (prevSampleRate === undefined) delete global.sampleRate;
                        else global.sampleRate = prevSampleRate;
                        delete global.currentTime;
                        if (prevCurrentTime !== undefined) global.currentTime = prevCurrentTime;
                    }
                },
            };
            // Match desktop auto-unlocked native runtime or resume seamlessly
            __luciaAudioResume();
        }
        get state() { return __luciaAudioState(); }
        get currentTime() { return __luciaAudioCurrentTime(); }
        async resume() { __luciaAudioResume(); }
        async suspend() { __luciaAudioSuspend(); }
        async close() { _activeWorklets.clear(); __luciaAudioClose(); }
        createGain() { return new GainNodeShim(this); }
        createStereoPanner() { return new StereoPannerNodeShim(this); }
        createBiquadFilter() { return new BiquadFilterNodeShim(this); }
        createDynamicsCompressor() { return new DynamicsCompressorNodeShim(this); }
        createOscillator() { return new OscillatorNodeShim(this); }
        createBufferSource() { return new AudioBufferSourceNodeShim(this); }
        createAnalyser() {
            const n = new GainNodeShim(this);
            n.fftSize = 2048;
            n.frequencyBinCount = 1024;
            n.getByteFrequencyData = (a) => a && a.fill(0);
            n.getFloatFrequencyData = (a) => a && a.fill(-100);
            n.getByteTimeDomainData = (a) => a && a.fill(128);
            n.getFloatTimeDomainData = (a) => a && a.fill(0);
            return n;
        }
        createBuffer(channels, length, sampleRate) {
            return new AudioBufferShim(channels, length, sampleRate || this.sampleRate);
        }
        async decodeAudioData() {
            return new AudioBufferShim(2, 1024, this.sampleRate);
        }
    }

    const _workerInstances = new Map();
    class WorkerShim extends EventTargetShim {
        constructor(url, options = {}) {
            super();
            this.onmessage = null;
            this.onerror = null;
            this._id = __luciaWorkerCreate(String(url || ''), Boolean(options && options.type === 'module'));
            if (this._id > 0) _workerInstances.set(this._id, this);
        }
        postMessage(msg, _transfer) {
            if (this._id > 0) __luciaWorkerPostMessage(this._id, msg);
        }
        terminate() {
            if (this._id > 0) {
                __luciaWorkerTerminate(this._id);
                _workerInstances.delete(this._id);
                this._id = 0;
            }
        }
    }
    global.__luciaDispatchWorkerEvent = (workerId, isError, payload) => {
        const w = _workerInstances.get(workerId);
        if (!w) return;
        if (isError) {
            const ev = { type: 'error', message: String(payload || ''), target: w };
            if (typeof w.onerror === 'function') w.onerror(ev);
            w.dispatchEvent(ev);
        } else {
            const ev = { type: 'message', data: payload, target: w };
            if (typeof w.onmessage === 'function') w.onmessage(ev);
            w.dispatchEvent(ev);
        }
    };

    class ObserverNoopShim {
        observe() {}
        unobserve() {}
        disconnect() {}
        takeRecords() { return []; }
    }

    global.__luciaResizeObservers = global.__luciaResizeObservers || new Set();
    class ResizeObserverShim {
        constructor(callback) {
            this._cb = typeof callback === 'function' ? callback : null;
            this._targets = new Set();
        }
        _makeEntry(target) {
            const vp = global.__luciaViewport || { width: 1280, height: 720 };
            const w = Math.max(0, Number(target && (target.clientWidth || target.width || vp.width)) || 0);
            const h = Math.max(0, Number(target && (target.clientHeight || target.height || vp.height)) || 0);
            return {
                target,
                contentRect: { x: 0, y: 0, width: w, height: h, top: 0, left: 0, right: w, bottom: h },
                borderBoxSize: [{ inlineSize: w, blockSize: h }],
                contentBoxSize: [{ inlineSize: w, blockSize: h }],
            };
        }
        _notifyTargets(targets) {
            if (!this._cb || !targets || targets.length === 0) return;
            const entries = [];
            for (const t of targets) entries.push(this._makeEntry(t));
            this._cb(entries, this);
        }
        observe(target) {
            if (!target) return;
            this._targets.add(target);
            global.__luciaResizeObservers.add(this);
            Promise.resolve().then(() => {
                if (this._targets.has(target)) this._notifyTargets([target]);
            });
        }
        unobserve(target) {
            this._targets.delete(target);
            if (this._targets.size === 0) global.__luciaResizeObservers.delete(this);
        }
        disconnect() {
            this._targets.clear();
            global.__luciaResizeObservers.delete(this);
        }
        takeRecords() { return []; }
    }
    global.__luciaNotifyResizeObservers = function() {
        for (const obs of [...global.__luciaResizeObservers]) {
            if (obs && obs._targets && obs._targets.size > 0) {
                obs._notifyTargets([...obs._targets]);
            }
        }
    };

    class OffscreenCanvasShim extends HTMLCanvasElementShim {
        constructor(width = 300, height = 150) {
            super();
            this.width = Number(width) || 300;
            this.height = Number(height) || 150;
        }
        transferToImageBitmap() {
            return { width: this.width, height: this.height, __luciaRgba: this.__luciaRgba, close() {} };
        }
    }

    function structuredCloneShim(value, seen = new Map()) {
        if (value === null || typeof value !== 'object') return value;
        if (seen.has(value)) return seen.get(value);
        if (value instanceof ArrayBuffer) return value.slice(0);
        if (ArrayBuffer.isView(value)) return new value.constructor(value);
        if (value instanceof Date) return new Date(value.getTime());
        if (value instanceof Map) {
            const out = new Map();
            seen.set(value, out);
            for (const [k, v] of value.entries()) out.set(structuredCloneShim(k, seen), structuredCloneShim(v, seen));
            return out;
        }
        if (value instanceof Set) {
            const out = new Set();
            seen.set(value, out);
            for (const v of value.values()) out.add(structuredCloneShim(v, seen));
            return out;
        }
        const out = Array.isArray(value) ? [] : {};
        seen.set(value, out);
        for (const k of Object.keys(value)) out[k] = structuredCloneShim(value[k], seen);
        return out;
    }

    const windowEvents = new EventTargetShim();
    global.EventTarget = EventTargetShim;
    global.TextEncoder = TextEncoderShim;
    global.TextDecoder = TextDecoderShim;
    global.Blob = BlobShim;
    global.URL = URLShim;
    global.URLSearchParams = URLSearchParamsShim;
    class ImageDataShim {
        constructor(dataOrW, wOrH, hOpt) {
            if (typeof dataOrW === 'number') {
                this.width = Math.max(1, dataOrW | 0);
                this.height = Math.max(1, wOrH | 0);
                this.data = new Uint8ClampedArray(this.width * this.height * 4);
            } else {
                this.data = dataOrW;
                this.width = wOrH | 0;
                this.height = hOpt !== undefined ? (hOpt | 0) : Math.floor((dataOrW.length / 4) / Math.max(1, this.width));
            }
        }
    }
    const _b64Chars = 'ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/';
    global.atob = global.atob || function(str) {
        const clean = String(str).replace(/[\s=]/g, '');
        let out = '';
        for (let i = 0; i < clean.length; ) {
            const c1 = _b64Chars.indexOf(clean[i++]);
            const c2 = i < clean.length ? _b64Chars.indexOf(clean[i++]) : -1;
            const c3 = i < clean.length ? _b64Chars.indexOf(clean[i++]) : -1;
            const c4 = i < clean.length ? _b64Chars.indexOf(clean[i++]) : -1;
            const n = (c1 << 18) | (Math.max(0, c2) << 12) | (Math.max(0, c3) << 6) | Math.max(0, c4);
            out += String.fromCharCode((n >> 16) & 255);
            if (c3 >= 0) out += String.fromCharCode((n >> 8) & 255);
            if (c4 >= 0) out += String.fromCharCode(n & 255);
        }
        return out;
    };
    global.btoa = global.btoa || function(str) {
        const s = String(str);
        let out = '';
        for (let i = 0; i < s.length; i += 3) {
            const a = s.charCodeAt(i) & 255;
            const b = i + 1 < s.length ? s.charCodeAt(i + 1) & 255 : 0;
            const c = i + 2 < s.length ? s.charCodeAt(i + 2) & 255 : 0;
            const n = (a << 16) | (b << 8) | c;
            out += _b64Chars[(n >> 18) & 63] + _b64Chars[(n >> 12) & 63] +
                   (i + 1 < s.length ? _b64Chars[(n >> 6) & 63] : '=') +
                   (i + 2 < s.length ? _b64Chars[n & 63] : '=');
        }
        return out;
    };
    global.ImageData = ImageDataShim;
    global.Image = ImageShim;
    global.HTMLCanvasElement = HTMLCanvasElementShim;
    global.HTMLElement = HTMLElementShim;
    global.AudioContext = AudioContextShim;
    global.webkitAudioContext = AudioContextShim;
    global.AudioWorkletNode = AudioWorkletNodeShim;
    global.AudioWorkletProcessor = AudioWorkletProcessorShim;
    global.Worker = WorkerShim;
    global.MutationObserver = ObserverNoopShim;
    global.ResizeObserver = ResizeObserverShim;
    global.IntersectionObserver = ObserverNoopShim;
    global.PerformanceObserver = ObserverNoopShim;
    global.OffscreenCanvas = OffscreenCanvasShim;
    global.Headers = HeadersShim;
    global.Response = ResponseShim;
    global.ReadableStream = ReadableStreamShim;
    global.AbortController = AbortControllerShim;
    global.AbortSignal = AbortSignalShim;
    global.structuredClone = global.structuredClone || structuredCloneShim;
    global.requestIdleCallback = global.requestIdleCallback || ((cb) => setTimeout(() => cb({ didTimeout: false, timeRemaining: () => 16 }), 0));
    global.cancelIdleCallback = global.cancelIdleCallback || ((id) => clearTimeout(id));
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
    class GamepadShim {
        constructor(index, id) {
            this.index = index | 0;
            this.id = id || 'Lucia Standard Gamepad (STANDARD GAMEPAD)';
            this.connected = true;
            this.mapping = 'standard';
            this.timestamp = global.performance ? global.performance.now() : 0;
            this.axes = [0, 0, 0, 0];
            this.buttons = [];
            for (let i = 0; i < 17; ++i) {
                this.buttons.push({ pressed: false, touched: false, value: 0 });
            }
            this.vibrationActuator = null;
        }
    }

    class GamepadEventShim {
        constructor(type, init = {}) {
            this.type = String(type || 'gamepadconnected');
            this.gamepad = init.gamepad ?? null;
            this.bubbles = false;
            this.cancelable = false;
            this.target = global;
            this.currentTarget = global;
            this.timeStamp = global.performance ? global.performance.now() : 0;
        }
    }

    class TouchShim {
        constructor(init = {}) {
            this.identifier = init.identifier | 0;
            this.target = init.target ?? null;
            this.clientX = Number(init.clientX ?? 0);
            this.clientY = Number(init.clientY ?? 0);
            this.pageX = Number(init.pageX ?? this.clientX);
            this.pageY = Number(init.pageY ?? this.clientY);
            this.screenX = Number(init.screenX ?? this.clientX);
            this.screenY = Number(init.screenY ?? this.clientY);
            this.radiusX = Number(init.radiusX ?? 1);
            this.radiusY = Number(init.radiusY ?? 1);
            this.rotationAngle = Number(init.rotationAngle ?? 0);
            this.force = Number(init.force ?? 1);
        }
    }

    class TouchListShim {
        constructor(items = []) {
            const list = Array.isArray(items) ? items : Array.from(items || []);
            this._items = list;
            this.length = list.length;
            for (let i = 0; i < list.length; ++i) {
                this[i] = list[i];
            }
        }
        item(index) {
            const idx = index | 0;
            return idx >= 0 && idx < this._items.length ? this._items[idx] : null;
        }
        [Symbol.iterator]() { return this._items.values(); }
    }

    class TouchEventShim {
        constructor(type, init = {}) {
            this.type = String(type || 'touchstart');
            this.touches = init.touches instanceof TouchListShim ? init.touches : new TouchListShim(init.touches || []);
            this.targetTouches = init.targetTouches instanceof TouchListShim ? init.targetTouches : new TouchListShim(init.targetTouches || []);
            this.changedTouches = init.changedTouches instanceof TouchListShim ? init.changedTouches : new TouchListShim(init.changedTouches || []);
            this.shiftKey = Boolean(init.shiftKey);
            this.ctrlKey = Boolean(init.ctrlKey);
            this.altKey = Boolean(init.altKey);
            this.metaKey = Boolean(init.metaKey);
            this.bubbles = true;
            this.cancelable = true;
            this.defaultPrevented = false;
            this._stopPropagation = false;
            this.target = init.target ?? null;
            this.currentTarget = this.target;
            this.timeStamp = global.performance ? global.performance.now() : 0;
        }
        preventDefault() { this.defaultPrevented = true; }
        stopPropagation() { this._stopPropagation = true; }
        stopImmediatePropagation() { this._stopPropagation = true; }
    }

    global.Gamepad = GamepadShim;
    global.GamepadEvent = GamepadEventShim;
    global.Touch = TouchShim;
    global.TouchList = TouchListShim;
    global.TouchEvent = TouchEventShim;

    const _gamepads = [null, null, null, null];
    const _activeTouches = new Map();

    global.navigator = {
        userAgent: 'LuciaEngine/Native',
        platform: 'MacIntel',
        language: 'en-US',
        languages: ['en-US'],
        hardwareConcurrency: 8,
        deviceMemory: 8,
        maxTouchPoints: 0,
        getGamepads() { return _gamepads.slice(); },
        connection: { effectiveType: '4g', downlink: 10, rtt: 50 },
    };
    global.ongamepadconnected = null;
    global.ongamepaddisconnected = null;

    global.__luciaSyncPointerLock = (active, isError = false) => {
        const doc = global.document;
        if (!doc) return;
        const resolvers = doc._pointerLockResolvers ? doc._pointerLockResolvers.splice(0) : [];
        if (isError) {
            doc._pendingPointerLockElement = null;
            const err = new Error('Pointer lock request failed');
            for (const entry of resolvers) entry.reject(err);
            const ev = { type: 'pointerlockerror', target: doc };
            if (typeof doc.onpointerlockerror === 'function') doc.onpointerlockerror(ev);
            doc.dispatchEvent(ev);
            return;
        }
        if (active) {
            const targetEl = doc._pendingPointerLockElement || doc.querySelector('canvas') || doc.body;
            doc._pendingPointerLockElement = null;
            const changed = doc.pointerLockElement !== targetEl;
            doc.pointerLockElement = targetEl;
            for (const entry of resolvers) entry.resolve();
            if (changed) {
                const ev = { type: 'pointerlockchange', target: doc };
                if (typeof doc.onpointerlockchange === 'function') doc.onpointerlockchange(ev);
                doc.dispatchEvent(ev);
            }
        } else {
            doc._pendingPointerLockElement = null;
            for (const entry of resolvers) entry.reject(new Error('Pointer lock released'));
            if (doc.pointerLockElement !== null) {
                doc.pointerLockElement = null;
                const ev = { type: 'pointerlockchange', target: doc };
                if (typeof doc.onpointerlockchange === 'function') doc.onpointerlockchange(ev);
                doc.dispatchEvent(ev);
            }
        }
    };

    global.__luciaUpdateGamepad = (index, connected, axes, buttonValues) => {
        const idx = index | 0;
        if (idx < 0 || idx >= _gamepads.length) return;
        const now = global.performance ? global.performance.now() : 0;
        if (connected) {
            const wasConnected = Boolean(_gamepads[idx] && _gamepads[idx].connected);
            const gp = _gamepads[idx] || new GamepadShim(idx);
            gp.connected = true;
            gp.timestamp = now;
            if (Array.isArray(axes)) {
                gp.axes = [
                    Number(axes[0] ?? 0),
                    Number(axes[1] ?? 0),
                    Number(axes[2] ?? 0),
                    Number(axes[3] ?? 0),
                ];
            }
            if (Array.isArray(buttonValues)) {
                for (let b = 0; b < 17; ++b) {
                    const v = Number(buttonValues[b] ?? 0);
                    gp.buttons[b] = { pressed: v > 0.1, touched: v > 0.01, value: v };
                }
            }
            _gamepads[idx] = gp;
            if (!wasConnected) {
                const ev = new GamepadEventShim('gamepadconnected', { gamepad: gp });
                if (typeof global.ongamepadconnected === 'function') global.ongamepadconnected(ev);
                windowEvents.dispatchEvent(ev);
            }
        } else if (_gamepads[idx]) {
            const prev = _gamepads[idx];
            prev.connected = false;
            prev.timestamp = now;
            _gamepads[idx] = null;
            const ev = new GamepadEventShim('gamepaddisconnected', { gamepad: prev });
            if (typeof global.ongamepaddisconnected === 'function') global.ongamepaddisconnected(ev);
            windowEvents.dispatchEvent(ev);
        }
    };

    global.__luciaSetMaxTouchPoints = (n) => {
        global.navigator.maxTouchPoints = Math.max(0, n | 0);
    };

    global.__luciaDispatchTouchEvent = (type, changedRaw, mods = {}) => {
        const doc = global.document;
        const target = (doc && doc.querySelector && doc.querySelector('canvas')) || (doc ? doc.body : null);
        if (!target) return false;
        const listRaw = Array.isArray(changedRaw) ? changedRaw : [];
        if (listRaw.length > 0 && global.navigator.maxTouchPoints < 10) {
            global.navigator.maxTouchPoints = 10;
        }
        const changedList = [];
        for (const pt of listRaw) {
            const id = pt.identifier | 0;
            const t = new TouchShim({
                identifier: id,
                target,
                clientX: pt.clientX,
                clientY: pt.clientY,
                radiusX: pt.radiusX,
                radiusY: pt.radiusY,
                force: pt.force,
            });
            changedList.push(t);
            if (type === 'touchstart' || type === 'touchmove') {
                _activeTouches.set(id, t);
            } else if (type === 'touchend' || type === 'touchcancel') {
                _activeTouches.delete(id);
            }
        }
        const activeList = Array.from(_activeTouches.values());
        const ev = new TouchEventShim(type, {
            target,
            touches: new TouchListShim(activeList),
            targetTouches: new TouchListShim(activeList.filter((t) => t.target === target)),
            changedTouches: new TouchListShim(changedList),
            shiftKey: Boolean(mods.shiftKey),
            ctrlKey: Boolean(mods.ctrlKey),
            altKey: Boolean(mods.altKey),
            metaKey: Boolean(mods.metaKey),
        });
        target.dispatchEvent(ev);
        if (!ev._stopPropagation && doc && doc !== target) {
            ev.currentTarget = doc;
            doc.dispatchEvent(ev);
        }
        if (!ev._stopPropagation) {
            ev.currentTarget = global;
            windowEvents.dispatchEvent(ev);
        }
        return !ev.defaultPrevented;
    };
    global.location = { href: __luciaBaseUri, search: '', hash: '', pathname: '/', origin: 'null', protocol: 'file:' };
    global.window = global;
    global.self = global;
    if (global.performance) {
        if (global.performance.timeOrigin === undefined) global.performance.timeOrigin = Date.now();
        if (typeof global.performance.getEntriesByType !== 'function') global.performance.getEntriesByType = () => [];
        if (typeof global.performance.getEntries !== 'function') global.performance.getEntries = () => [];
    }
    if (typeof WebAssembly !== 'undefined') {
        if (typeof WebAssembly.compileStreaming !== 'function') {
            WebAssembly.compileStreaming = async (source) => {
                const resp = await source;
                const buf = await resp.arrayBuffer();
                return WebAssembly.compile(buf);
            };
        }
        if (typeof WebAssembly.instantiateStreaming !== 'function') {
            WebAssembly.instantiateStreaming = async (source, importObject) => {
                const resp = await source;
                const buf = await resp.arrayBuffer();
                return WebAssembly.instantiate(buf, importObject);
            };
        }
    }
    global.screen = {
        get width() { return __luciaViewport.width; },
        get height() { return __luciaViewport.height; },
        get availWidth() { return __luciaViewport.width; },
        get availHeight() { return __luciaViewport.height; },
    };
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

namespace
{

int Base64Value(unsigned char c)
{
    if (c >= 'A' && c <= 'Z') return c - 'A';
    if (c >= 'a' && c <= 'z') return c - 'a' + 26;
    if (c >= '0' && c <= '9') return c - '0' + 52;
    if (c == '+' || c == '-') return 62;
    if (c == '/' || c == '_') return 63;
    return -1;
}

bool DecodeBase64(std::string_view input, std::vector<uint8_t>& outBytes)
{
    outBytes.clear();
    outBytes.reserve((input.size() * 3u) / 4u);
    uint32_t val = 0;
    int valb = -8;
    for (unsigned char c : input)
    {
        if (c == '=' || std::isspace(c))
            continue;
        const int d = Base64Value(c);
        if (d < 0)
            continue;
        val = (val << 6) + static_cast<uint32_t>(d);
        valb += 6;
        if (valb >= 0)
        {
            outBytes.push_back(static_cast<uint8_t>((val >> valb) & 0xFFu));
            valb -= 8;
        }
    }
    return true;
}

std::string GuessContentType(std::string_view url)
{
    std::string clean(url);
    const size_t q = clean.find_first_of("?#");
    if (q != std::string::npos)
        clean.resize(q);
    const size_t dot = clean.find_last_of('.');
    if (dot == std::string::npos)
        return "application/octet-stream";
    std::string ext = clean.substr(dot);
    for (char& c : ext)
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    if (ext == ".wasm") return "application/wasm";
    if (ext == ".json") return "application/json";
    if (ext == ".js" || ext == ".mjs") return "application/javascript";
    if (ext == ".webp") return "image/webp";
    if (ext == ".png") return "image/png";
    if (ext == ".jpg" || ext == ".jpeg") return "image/jpeg";
    if (ext == ".glb") return "model/gltf-binary";
    if (ext == ".gltf") return "model/gltf+json";
    if (ext == ".ktx2") return "image/ktx2";
    if (ext == ".html" || ext == ".htm") return "text/html";
    if (ext == ".css") return "text/css";
    return "application/octet-stream";
}

std::string Fnv1a64Hex(std::string_view text)
{
    uint64_t h = 14695981039346656037ull;
    for (unsigned char c : text)
    {
        h ^= c;
        h *= 1099511628211ull;
    }
    char buf[17];
    std::snprintf(buf, sizeof(buf), "%016llx", static_cast<unsigned long long>(h));
    return std::string(buf, 16);
}

} // namespace

bool BrowserShims::ReadOrFetchBytes(std::string_view url, std::vector<uint8_t>& outBytes, int& outStatus,
                                    std::unordered_map<std::string, std::string>& outHeaders,
                                    std::string& outError) const
{
    outBytes.clear();
    outHeaders.clear();
    outStatus = 404;

    const std::string urlStr(url);
    {
        std::lock_guard<std::mutex> lock(m_BlobMutex);
        if (const auto it = m_BlobUrls.find(urlStr); it != m_BlobUrls.end())
        {
            outBytes = it->second;
            outStatus = 200;
            outHeaders["content-type"] = "application/octet-stream";
            return true;
        }
    }

    if (urlStr.rfind("data:", 0) == 0)
    {
        const size_t comma = urlStr.find(',');
        if (comma == std::string::npos)
        {
            outError = "Malformed data URL";
            return false;
        }
        const std::string meta = urlStr.substr(5, comma - 5);
        const std::string_view payload = std::string_view(urlStr).substr(comma + 1);
        const bool isBase64 = (meta.find(";base64") != std::string::npos);
        const size_t semi = meta.find(';');
        const std::string mime = meta.substr(0, semi);
        outHeaders["content-type"] = mime.empty() ? "text/plain" : mime;
        if (isBase64)
        {
            DecodeBase64(payload, outBytes);
        }
        else
        {
            outBytes.reserve(payload.size());
            for (size_t i = 0; i < payload.size(); ++i)
            {
                if (payload[i] == '%' && i + 2 < payload.size())
                {
                    char hex[3] = {payload[i + 1], payload[i + 2], 0};
                    outBytes.push_back(static_cast<uint8_t>(std::strtoul(hex, nullptr, 16)));
                    i += 2;
                }
                else
                {
                    outBytes.push_back(static_cast<uint8_t>(payload[i]));
                }
            }
        }
        outStatus = 200;
        return true;
    }

    if (urlStr.rfind("http://", 0) == 0 || urlStr.rfind("https://", 0) == 0)
    {
        const std::filesystem::path cacheDir = std::filesystem::temp_directory_path() / "lucia_threejs_http_cache";
        const std::filesystem::path cachePath = cacheDir / (Fnv1a64Hex(urlStr) + ".bin");
        const bool isLoopback = (urlStr.rfind("http://127.0.0.1", 0) == 0 || urlStr.rfind("http://localhost", 0) == 0);
        if (!isLoopback && std::filesystem::exists(cachePath))
        {
            std::ifstream cached(cachePath, std::ios::binary | std::ios::ate);
            if (cached.is_open())
            {
                const std::streamsize sz = cached.tellg();
                cached.seekg(0, std::ios::beg);
                outBytes.resize(static_cast<size_t>(std::max<std::streamsize>(0, sz)));
                if (sz == 0 || cached.read(reinterpret_cast<char*>(outBytes.data()), sz))
                {
                    outStatus = 200;
                    outHeaders["content-type"] = GuessContentType(urlStr);
                    return true;
                }
            }
        }

        HttpClient::GetOptions opts;
        opts.MaxResponseBytes = size_t{128} * 1024 * 1024;
        opts.Timeout = std::chrono::seconds(60);
        const HttpClient::HttpResponse resp = HttpClient::Get(urlStr, {}, opts);
        outStatus = resp.statusCode;
        outHeaders = resp.headers;
        if (!resp.success)
        {
            outError = resp.error.empty() ? ("HTTP " + std::to_string(resp.statusCode)) : resp.error;
            return false;
        }
        outBytes.assign(resp.body.begin(), resp.body.end());
        if (outHeaders.find("content-type") == outHeaders.end())
            outHeaders["content-type"] = GuessContentType(urlStr);

        if (!isLoopback)
        {
            std::error_code ec;
            std::filesystem::create_directories(cacheDir, ec);
            std::ofstream outCache(cachePath, std::ios::binary | std::ios::trunc);
            if (outCache.is_open() && !outBytes.empty())
                outCache.write(reinterpret_cast<const char*>(outBytes.data()), static_cast<std::streamsize>(outBytes.size()));
        }
        return true;
    }

    const std::filesystem::path path = ResolveLocalPath(urlStr);
    std::ifstream file(path, std::ios::binary | std::ios::ate);
    if (!file.is_open())
    {
        outError = "File not found: " + path.string();
        return false;
    }
    const std::streamsize size = file.tellg();
    file.seekg(0, std::ios::beg);
    outBytes.resize(static_cast<size_t>(size > 0 ? size : 0));
    if (size > 0 && !file.read(reinterpret_cast<char*>(outBytes.data()), size))
    {
        outBytes.clear();
        outError = "Failed to read file: " + path.string();
        return false;
    }
    outStatus = 200;
    outHeaders["content-type"] = GuessContentType(urlStr);
    return true;
}

bool BrowserShims::DecodeImageBytes(const uint8_t* bytes, size_t byteCount, DecodedImage& outImage) const
{
    if (!bytes || byteCount == 0)
        return false;

#if defined(__APPLE__)
    {
        CFDataRef data = CFDataCreate(kCFAllocatorDefault, bytes, static_cast<CFIndex>(byteCount));
        if (data)
        {
            CGImageSourceRef src = CGImageSourceCreateWithData(data, nullptr);
            CFRelease(data);
            if (src)
            {
                CGImageRef cgImg = CGImageSourceCreateImageAtIndex(src, 0, nullptr);
                CFRelease(src);
                if (cgImg)
                {
                    const size_t w = CGImageGetWidth(cgImg);
                    const size_t h = CGImageGetHeight(cgImg);
                    if (w > 0 && h > 0)
                    {
                        CGColorSpaceRef cs = CGColorSpaceCreateDeviceRGB();
                        std::vector<uint8_t> rgba(w * h * 4u, 0u);
                        CGContextRef ctx = CGBitmapContextCreate(
                            rgba.data(), w, h, 8, w * 4u, cs,
                            static_cast<uint32_t>(kCGImageAlphaPremultipliedLast) |
                                static_cast<uint32_t>(kCGBitmapByteOrder32Big));
                        CGColorSpaceRelease(cs);
                        if (ctx)
                        {
                            CGContextSetBlendMode(ctx, kCGBlendModeCopy);
                            CGContextDrawImage(ctx, CGRectMake(0.0, 0.0, static_cast<double>(w), static_cast<double>(h)), cgImg);
                            CGContextRelease(ctx);

                            const CGImageAlphaInfo alphaInfo = CGImageGetAlphaInfo(cgImg);
                            const bool hasRealAlpha =
                                (alphaInfo != kCGImageAlphaNone && alphaInfo != kCGImageAlphaNoneSkipLast &&
                                 alphaInfo != kCGImageAlphaNoneSkipFirst);
                            if (hasRealAlpha)
                            {
                                for (size_t i = 0; i < rgba.size(); i += 4u)
                                {
                                    const uint32_t a = rgba[i + 3u];
                                    if (a > 0u && a < 255u)
                                    {
                                        rgba[i + 0u] = static_cast<uint8_t>(std::min<uint32_t>(255u, (rgba[i + 0u] * 255u + a / 2u) / a));
                                        rgba[i + 1u] = static_cast<uint8_t>(std::min<uint32_t>(255u, (rgba[i + 1u] * 255u + a / 2u) / a));
                                        rgba[i + 2u] = static_cast<uint8_t>(std::min<uint32_t>(255u, (rgba[i + 2u] * 255u + a / 2u) / a));
                                    }
                                }
                            }
                            CGImageRelease(cgImg);
                            outImage.Width = static_cast<int>(w);
                            outImage.Height = static_cast<int>(h);
                            outImage.Rgba = std::move(rgba);
                            return true;
                        }
                    }
                    CGImageRelease(cgImg);
                }
            }
        }
    }
#endif

    if (byteCount >= 12u && std::memcmp(bytes, "RIFF", 4u) == 0 && std::memcmp(bytes + 8u, "WEBP", 4u) == 0)
    {
        const DecodedLdrImage webp = DecodeWebpImage(std::span<const uint8>(bytes, byteCount));
        if (!webp.Valid || webp.Width == 0u || webp.Height == 0u || webp.Pixels.empty())
            return false;
        outImage.Width = static_cast<int>(webp.Width);
        outImage.Height = static_cast<int>(webp.Height);
        outImage.Rgba.assign(webp.Pixels.begin(), webp.Pixels.end());
        return true;
    }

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

    std::vector<uint8_t> bytes;
    int status = 404;
    std::unordered_map<std::string, std::string> headers;
    std::string err;
    if (!self->ReadOrFetchBytes(urlStr, bytes, status, headers, err))
        return JS_NULL;
    return JS_NewUint8ArrayCopy(ctx, bytes.data(), bytes.size());
}

JSValue BrowserShims::JsFetchRaw(JSContext* ctx, JSValueConst /*thisVal*/, int argc, JSValueConst* argv)
{
    BrowserShims* self = FromContext(ctx);
    if (!self || argc < 1)
        return JS_NULL;
    const char* url = JS_ToCString(ctx, argv[0]);
    if (!url)
        return JS_EXCEPTION;
    const std::string urlStr(url);
    JS_FreeCString(ctx, url);

    std::vector<uint8_t> bytes;
    int status = 404;
    std::unordered_map<std::string, std::string> headers;
    std::string err;
    const bool ok = self->ReadOrFetchBytes(urlStr, bytes, status, headers, err);

    JSValue obj = JS_NewObject(ctx);
    JS_SetPropertyStr(ctx, obj, "ok", JS_NewBool(ctx, ok && status >= 200 && status < 300 ? 1 : 0));
    JS_SetPropertyStr(ctx, obj, "status", JS_NewInt32(ctx, status));
    JS_SetPropertyStr(ctx, obj, "url", JS_NewString(ctx, urlStr.c_str()));
    JSValue hdrObj = JS_NewObject(ctx);
    for (const auto& [k, v] : headers)
        JS_SetPropertyStr(ctx, hdrObj, k.c_str(), JS_NewString(ctx, v.c_str()));
    JS_SetPropertyStr(ctx, obj, "headers", hdrObj);
    if (ok)
        JS_SetPropertyStr(ctx, obj, "bytes", JS_NewUint8ArrayCopy(ctx, bytes.data(), bytes.size()));
    else
        JS_SetPropertyStr(ctx, obj, "bytes", JS_NULL);
    return obj;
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

        std::vector<uint8_t> bytes;
        int status = 404;
        std::unordered_map<std::string, std::string> headers;
        std::string err;
        if (!self->ReadOrFetchBytes(srcStr, bytes, status, headers, err) ||
            !self->DecodeImageBytes(bytes.data(), bytes.size(), decoded))
            return JS_NULL;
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
    {
        std::lock_guard<std::mutex> lock(self->m_BlobMutex);
        if (ptr && len > 0)
            self->m_BlobUrls.emplace(url, std::vector<uint8_t>(ptr, ptr + len));
        else
            self->m_BlobUrls.emplace(url, std::vector<uint8_t>{});
    }
    return JS_NewString(ctx, url.c_str());
}

JSValue BrowserShims::JsRevokeObjectUrl(JSContext* ctx, JSValueConst /*thisVal*/, int argc, JSValueConst* argv)
{
    BrowserShims* self = FromContext(ctx);
    if (!self || argc < 1)
        return JS_UNDEFINED;
    if (const char* url = JS_ToCString(ctx, argv[0]))
    {
        std::lock_guard<std::mutex> lock(self->m_BlobMutex);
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

JSValue BrowserShims::JsAudioConnectParam(JSContext* ctx, JSValueConst /*thisVal*/, int argc, JSValueConst* argv)
{
    BrowserShims* self = FromContext(ctx);
    if (self && argc >= 3)
    {
        uint32_t src = 0, dstNode = 0, paramId = 0;
        JS_ToUint32(ctx, &src, argv[0]);
        JS_ToUint32(ctx, &dstNode, argv[1]);
        JS_ToUint32(ctx, &paramId, argv[2]);
        self->m_AudioEngine.ConnectToParam(src, dstNode, static_cast<AudioParamId>(paramId));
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

JSValue BrowserShims::JsAudioPushWorkletSamples(JSContext* ctx, JSValueConst /*thisVal*/, int argc, JSValueConst* argv)
{
    BrowserShims* self = FromContext(ctx);
    if (!self || argc < 2)
        return JS_UNDEFINED;
    uint32_t nodeId = 0;
    JS_ToUint32(ctx, &nodeId, argv[0]);

    auto extractF32 = [ctx](JSValueConst val, std::vector<float>& out) -> bool {
        size_t bo = 0, bl = 0, bpe = 0;
        JSValue ab = JS_GetTypedArrayBuffer(ctx, val, &bo, &bl, &bpe);
        if (JS_IsException(ab))
        {
            JSValue exc = JS_GetException(ctx);
            JS_FreeValue(ctx, exc);
            return false;
        }
        size_t sz = 0;
        uint8_t* ptr = JS_GetArrayBuffer(ctx, &sz, ab);
        bool ok = false;
        if (ptr && bpe == sizeof(float) && bo + bl <= sz)
        {
            const size_t n = bl / sizeof(float);
            out.resize(n);
            std::memcpy(out.data(), ptr + bo, bl);
            ok = true;
        }
        JS_FreeValue(ctx, ab);
        return ok;
    };

    std::vector<float> left, right;
    if (!extractF32(argv[1], left) || left.empty())
        return JS_UNDEFINED;
    if (argc >= 3 && !JS_IsUndefined(argv[2]) && !JS_IsNull(argv[2]))
        extractF32(argv[2], right);
    self->m_AudioEngine.PushWorkletSamples(nodeId, left.data(), right.empty() ? left.data() : right.data(),
                                             static_cast<uint32_t>(left.size()));
    return JS_UNDEFINED;
}

JSValue BrowserShims::JsSetPointerLockRequested(JSContext* ctx, JSValueConst /*thisVal*/, int argc, JSValueConst* argv)
{
    BrowserShims* self = FromContext(ctx);
    if (!self || argc < 1)
        return JS_UNDEFINED;
    self->m_PointerLockRequested = (JS_ToBool(ctx, argv[0]) > 0);
    return JS_UNDEFINED;
}

JSValue BrowserShims::JsWorkerCreate(JSContext* ctx, JSValueConst /*thisVal*/, int argc, JSValueConst* argv)
{
    BrowserShims* self = FromContext(ctx);
    if (!self || argc < 1)
        return JS_NewUint32(ctx, 0);
    const char* url = JS_ToCString(ctx, argv[0]);
    if (!url)
        return JS_NewUint32(ctx, 0);
    const std::string urlStr(url);
    JS_FreeCString(ctx, url);
    bool isModule = (argc >= 2) && (JS_ToBool(ctx, argv[1]) > 0);
    std::string err;
    const uint32_t id = self->m_WorkerManager.CreateWorker(urlStr, isModule, err);
    if (id == 0 && !err.empty())
        return JS_ThrowTypeError(ctx, "%s", err.c_str());
    return JS_NewUint32(ctx, id);
}

JSValue BrowserShims::JsWorkerPostMessage(JSContext* ctx, JSValueConst /*thisVal*/, int argc, JSValueConst* argv)
{
    BrowserShims* self = FromContext(ctx);
    if (!self || argc < 2)
        return JS_UNDEFINED;
    uint32_t workerId = 0;
    JS_ToUint32(ctx, &workerId, argv[0]);
    SerializedJsValue payload = SerializeJsValue(ctx, argv[1]);
    self->m_WorkerManager.PostToWorker(workerId, std::move(payload));
    return JS_UNDEFINED;
}

JSValue BrowserShims::JsWorkerTerminate(JSContext* ctx, JSValueConst /*thisVal*/, int argc, JSValueConst* argv)
{
    BrowserShims* self = FromContext(ctx);
    if (!self || argc < 1)
        return JS_UNDEFINED;
    uint32_t workerId = 0;
    JS_ToUint32(ctx, &workerId, argv[0]);
    self->m_WorkerManager.TerminateWorker(workerId);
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
    m_WorkerManager.Initialize(
        m_BaseDir, runtime.Config().ThreeRoot, runtime.Config().WebLibraryRoot, runtime.Config().ProjectRoot,
        [this](std::string_view url, std::vector<uint8_t>& outBytes, std::string& err) {
            int status = 404;
            std::unordered_map<std::string, std::string> headers;
            return ReadOrFetchBytes(url, outBytes, status, headers, err);
        });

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
    JS_SetPropertyStr(m_Context, global, "__luciaFetchRaw",
                      JS_NewCFunction(m_Context, JsFetchRaw, "__luciaFetchRaw", 1));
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
    JS_SetPropertyStr(m_Context, global, "__luciaAudioConnectParam",
                      JS_NewCFunction(m_Context, JsAudioConnectParam, "__luciaAudioConnectParam", 3));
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
    JS_SetPropertyStr(m_Context, global, "__luciaAudioPushWorkletSamples",
                      JS_NewCFunction(m_Context, JsAudioPushWorkletSamples, "__luciaAudioPushWorkletSamples", 3));
    JS_SetPropertyStr(m_Context, global, "__luciaWorkerCreate",
                      JS_NewCFunction(m_Context, JsWorkerCreate, "__luciaWorkerCreate", 2));
    JS_SetPropertyStr(m_Context, global, "__luciaWorkerPostMessage",
                      JS_NewCFunction(m_Context, JsWorkerPostMessage, "__luciaWorkerPostMessage", 2));
    JS_SetPropertyStr(m_Context, global, "__luciaWorkerTerminate",
                      JS_NewCFunction(m_Context, JsWorkerTerminate, "__luciaWorkerTerminate", 1));
    JS_SetPropertyStr(m_Context, global, "__luciaSetPointerLockRequested",
                      JS_NewCFunction(m_Context, JsSetPointerLockRequested, "__luciaSetPointerLockRequested", 1));

    JSValue vp = JS_NewObject(m_Context);
    JS_SetPropertyStr(m_Context, vp, "width", JS_NewInt32(m_Context, viewport.Width));
    JS_SetPropertyStr(m_Context, vp, "height", JS_NewInt32(m_Context, viewport.Height));
    JS_SetPropertyStr(m_Context, vp, "dpr", JS_NewFloat64(m_Context, viewport.DevicePixelRatio));
    JS_SetPropertyStr(m_Context, global, "__luciaViewport", vp);

    const std::string baseUri = "file://" + m_BaseDir.string() + "/";
    JS_SetPropertyStr(m_Context, global, "__luciaBaseUri", JS_NewString(m_Context, baseUri.c_str()));

    JS_FreeValue(m_Context, global);

    const std::string domShimScript = std::string(kDomShimScriptPart1) + kDomShimScriptPart2;
    return runtime.EvaluateScript(domShimScript, "<browser-shims>", outError);
}

void BrowserShims::Shutdown()
{
    m_WorkerManager.Shutdown();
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
    {
        std::lock_guard<std::mutex> lock(m_BlobMutex);
        m_BlobUrls.clear();
    }
    m_VirtualNowMs = 16.0;
    m_ClockPaused = false;
    m_PointerLockRequested = false;
    m_PointerLockActive = false;
    m_MaxTouchPoints = 0;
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
    JSValue notifyFn = JS_GetPropertyStr(m_Context, global, "__luciaNotifyResizeObservers");
    if (JS_IsFunction(m_Context, notifyFn))
    {
        JSValue res = JS_Call(m_Context, notifyFn, global, 0, nullptr);
        if (JS_IsException(res))
        {
            JSValue ex = JS_GetException(m_Context);
            JS_FreeValue(m_Context, ex);
        }
        JS_FreeValue(m_Context, res);
    }
    JS_FreeValue(m_Context, notifyFn);
    JS_FreeValue(m_Context, global);
}

void BrowserShims::SetPointerLockActive(bool active, bool error)
{
    m_PointerLockActive = active && !error;
    if (error || !active)
        m_PointerLockRequested = false;
    if (!m_Context || !m_Runtime)
        return;
    JSValue global = JS_GetGlobalObject(m_Context);
    JSValue syncFn = JS_GetPropertyStr(m_Context, global, "__luciaSyncPointerLock");
    if (JS_IsFunction(m_Context, syncFn))
    {
        JSValue args[2] = {JS_NewBool(m_Context, active ? 1 : 0), JS_NewBool(m_Context, error ? 1 : 0)};
        JSValue res = JS_Call(m_Context, syncFn, global, 2, args);
        if (JS_IsException(res))
        {
            JSValue ex = JS_GetException(m_Context);
            JS_FreeValue(m_Context, ex);
        }
        JS_FreeValue(m_Context, res);
    }
    JS_FreeValue(m_Context, syncFn);
    JS_FreeValue(m_Context, global);
    std::string microErr;
    m_Runtime->DrainMicrotasks(microErr);
}

void BrowserShims::UpdateGamepad(int index, bool connected, const std::array<float, 4>& axes,
                                 const std::array<float, 17>& buttonValues)
{
    if (!m_Context || !m_Runtime || index < 0 || index >= 4)
        return;
    JSValue global = JS_GetGlobalObject(m_Context);
    JSValue fn = JS_GetPropertyStr(m_Context, global, "__luciaUpdateGamepad");
    if (JS_IsFunction(m_Context, fn))
    {
        JSValue jsAxes = JS_NewArray(m_Context);
        for (uint32_t i = 0; i < 4; ++i)
            JS_SetPropertyUint32(m_Context, jsAxes, i, JS_NewFloat64(m_Context, static_cast<double>(axes[i])));
        JSValue jsButtons = JS_NewArray(m_Context);
        for (uint32_t i = 0; i < 17; ++i)
            JS_SetPropertyUint32(m_Context, jsButtons, i, JS_NewFloat64(m_Context, static_cast<double>(buttonValues[i])));
        JSValue args[4] = {
            JS_NewInt32(m_Context, index),
            JS_NewBool(m_Context, connected ? 1 : 0),
            jsAxes,
            jsButtons,
        };
        JSValue res = JS_Call(m_Context, fn, global, 4, args);
        if (JS_IsException(res))
        {
            JSValue ex = JS_GetException(m_Context);
            JS_FreeValue(m_Context, ex);
        }
        JS_FreeValue(m_Context, res);
        JS_FreeValue(m_Context, jsAxes);
        JS_FreeValue(m_Context, jsButtons);
    }
    JS_FreeValue(m_Context, fn);
    JS_FreeValue(m_Context, global);
    std::string microErr;
    m_Runtime->DrainMicrotasks(microErr);
}

void BrowserShims::SetMaxTouchPoints(int maxTouchPoints)
{
    m_MaxTouchPoints = std::max(0, maxTouchPoints);
    if (!m_Context)
        return;
    JSValue global = JS_GetGlobalObject(m_Context);
    JSValue fn = JS_GetPropertyStr(m_Context, global, "__luciaSetMaxTouchPoints");
    if (JS_IsFunction(m_Context, fn))
    {
        JSValue arg = JS_NewInt32(m_Context, m_MaxTouchPoints);
        JSValue res = JS_Call(m_Context, fn, global, 1, &arg);
        if (JS_IsException(res))
        {
            JSValue ex = JS_GetException(m_Context);
            JS_FreeValue(m_Context, ex);
        }
        JS_FreeValue(m_Context, res);
    }
    JS_FreeValue(m_Context, fn);
    JS_FreeValue(m_Context, global);
}

bool BrowserShims::DispatchTouchEvent(std::string_view type, const std::vector<TouchPoint>& changedTouches, bool shiftKey,
                                      bool ctrlKey, bool altKey, bool metaKey)
{
    if (!m_Context || !m_Runtime)
        return false;
    bool result = false;
    JSValue global = JS_GetGlobalObject(m_Context);
    JSValue fn = JS_GetPropertyStr(m_Context, global, "__luciaDispatchTouchEvent");
    if (JS_IsFunction(m_Context, fn))
    {
        JSValue jsTouches = JS_NewArray(m_Context);
        for (uint32_t i = 0; i < changedTouches.size(); ++i)
        {
            const TouchPoint& pt = changedTouches[i];
            JSValue obj = JS_NewObject(m_Context);
            JS_SetPropertyStr(m_Context, obj, "identifier", JS_NewInt32(m_Context, pt.Identifier));
            JS_SetPropertyStr(m_Context, obj, "clientX", JS_NewFloat64(m_Context, static_cast<double>(pt.ClientX)));
            JS_SetPropertyStr(m_Context, obj, "clientY", JS_NewFloat64(m_Context, static_cast<double>(pt.ClientY)));
            JS_SetPropertyStr(m_Context, obj, "radiusX", JS_NewFloat64(m_Context, static_cast<double>(pt.RadiusX)));
            JS_SetPropertyStr(m_Context, obj, "radiusY", JS_NewFloat64(m_Context, static_cast<double>(pt.RadiusY)));
            JS_SetPropertyStr(m_Context, obj, "force", JS_NewFloat64(m_Context, static_cast<double>(pt.Force)));
            JS_SetPropertyUint32(m_Context, jsTouches, i, obj);
        }
        JSValue mods = JS_NewObject(m_Context);
        JS_SetPropertyStr(m_Context, mods, "shiftKey", JS_NewBool(m_Context, shiftKey ? 1 : 0));
        JS_SetPropertyStr(m_Context, mods, "ctrlKey", JS_NewBool(m_Context, ctrlKey ? 1 : 0));
        JS_SetPropertyStr(m_Context, mods, "altKey", JS_NewBool(m_Context, altKey ? 1 : 0));
        JS_SetPropertyStr(m_Context, mods, "metaKey", JS_NewBool(m_Context, metaKey ? 1 : 0));
        JSValue args[3] = {
            JS_NewStringLen(m_Context, type.data(), type.size()),
            jsTouches,
            mods,
        };
        JSValue res = JS_Call(m_Context, fn, global, 3, args);
        if (JS_IsException(res))
        {
            JSValue ex = JS_GetException(m_Context);
            JS_FreeValue(m_Context, ex);
        }
        else
        {
            result = (JS_ToBool(m_Context, res) > 0);
        }
        JS_FreeValue(m_Context, res);
        JS_FreeValue(m_Context, args[0]);
        JS_FreeValue(m_Context, jsTouches);
        JS_FreeValue(m_Context, mods);
    }
    JS_FreeValue(m_Context, fn);
    JS_FreeValue(m_Context, global);
    std::string microErr;
    m_Runtime->DrainMicrotasks(microErr);
    if (!changedTouches.empty() && m_MaxTouchPoints < 10)
        m_MaxTouchPoints = 10;
    return result;
}

bool BrowserShims::StepFrame(QuickJsRuntime& runtime, std::string& outError)
{
    if (!m_Context)
        return true;

    const double now = NowMs();
    static uint64_t s_StepFrame = 0;
    static double s_EmaWorkletMs = 0.0;
    static double s_EmaTimersMs = 0.0;
    static double s_EmaRafMs = 0.0;
    const auto tStep0 = std::chrono::steady_clock::now();

    if (!m_WorkerManager.DrainOutboundMessages(m_Context, outError))
        return false;

    const auto tWorklet0 = std::chrono::steady_clock::now();
    if (!m_ClockPaused)
    {
        JSValue g = JS_GetGlobalObject(m_Context);
        JSValue pumpFn = JS_GetPropertyStr(m_Context, g, "__luciaPumpAudioWorklets");
        if (JS_IsFunction(m_Context, pumpFn))
        {
            JSValue arg = JS_NewInt32(m_Context, 768);
            JSValue res = JS_Call(m_Context, pumpFn, g, 1, &arg);
            JS_FreeValue(m_Context, arg);
            if (JS_IsException(res))
            {
                JS_FreeValue(m_Context, res);
                JS_FreeValue(m_Context, pumpFn);
                JS_FreeValue(m_Context, g);
                outError = runtime.ConsumeException();
                return false;
            }
            JS_FreeValue(m_Context, res);
        }
        JS_FreeValue(m_Context, pumpFn);
        JS_FreeValue(m_Context, g);
    }
    const auto tTimers0 = std::chrono::steady_clock::now();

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
    for (size_t i = 0; i < dueTimers.size(); ++i)
    {
        TimerEntry& entry = dueTimers[i];
        JSValue res = JS_Call(m_Context, entry.Callback, JS_UNDEFINED, 0, nullptr);
        if (JS_IsException(res))
        {
            outError = runtime.ConsumeException();
            for (size_t j = i; j < dueTimers.size(); ++j)
                JS_FreeValue(m_Context, dueTimers[j].Callback);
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
    const auto tRaf0 = std::chrono::steady_clock::now();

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

    const bool microOk = runtime.DrainMicrotasks(outError);
    const auto tEnd = std::chrono::steady_clock::now();
    const double workletMs = std::chrono::duration<double, std::milli>(tTimers0 - tWorklet0).count();
    const double timersMs = std::chrono::duration<double, std::milli>(tRaf0 - tTimers0).count();
    const double rafMs = std::chrono::duration<double, std::milli>(tEnd - tRaf0).count();
    s_EmaWorkletMs = (s_StepFrame == 0) ? workletMs : (s_EmaWorkletMs * 0.85 + workletMs * 0.15);
    s_EmaTimersMs = (s_StepFrame == 0) ? timersMs : (s_EmaTimersMs * 0.85 + timersMs * 0.15);
    s_EmaRafMs = (s_StepFrame == 0) ? rafMs : (s_EmaRafMs * 0.85 + rafMs * 0.15);
    ++s_StepFrame;
    if (s_StepFrame == 30 || (s_StepFrame % 120u) == 0u)
    {
        Logger::Log::Info("[ThreeJsStepPerf] frame={} workletMs={:.2f} timersMs={:.2f} rafMs={:.2f}",
                          s_StepFrame, s_EmaWorkletMs, s_EmaTimersMs, s_EmaRafMs);
    }
    (void)tStep0;
    return microOk;
}

} // namespace GameEngine::ThreeJsRuntime
