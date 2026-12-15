#include "BrowserShims.h"

#include "QuickJsRuntime.h"

#include "Logger/Logger.h"

#include <stb_image.h>

#include <algorithm>
#include <cstring>
#include <fstream>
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
    }

    class HTMLCanvasElementShim extends HTMLElementShim {
        constructor() {
            super('canvas');
            this._width = __luciaViewport.width;
            this._height = __luciaViewport.height;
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
        set width(v) { this._width = Number(v) || 0; }
        get height() { return this._height; }
        set height(v) { this._height = Number(v) || 0; }
        getBoundingClientRect() {
            return { left: 0, top: 0, width: this.clientWidth, height: this.clientHeight, right: this.clientWidth, bottom: this.clientHeight };
        }
        getContext() { return null; }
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
        querySelector() { return null; }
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
    global.fetch = fetchShim;
    global.createImageBitmap = createImageBitmapShim;
    global.document = new DocumentShim();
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

double BrowserShims::NowMs() const
{
    const auto elapsed = std::chrono::steady_clock::now() - m_StartTime;
    return std::chrono::duration<double, std::milli>(elapsed).count();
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

bool BrowserShims::Install(QuickJsRuntime& runtime, const VirtualViewportConfig& viewport,
                           const std::filesystem::path& baseDir, std::string& outError)
{
    Shutdown();
    m_Runtime = &runtime;
    m_Context = runtime.Context();
    m_Viewport = viewport;
    m_BaseDir = baseDir;
    m_StartTime = std::chrono::steady_clock::now();
    m_Logs.clear();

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
