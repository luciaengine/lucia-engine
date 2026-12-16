#if defined(__EMSCRIPTEN__)

#include "Core/Engine.h"
#include "Core/ThreeJsSceneComponent.h"
#include "Core/ThreeJsSceneSchema.h"
#include "ECS/ECSTemplates.h"
#include "ECS/Entity.h"
#include "ECS/World.h"
#include "ECS/WorldTemplateImplementations.inl"
#include "EditorChangeNotifications.h"
#include "Editor/Entities/EditorComponentTraits.h"
#include "Editor/Registries/AssetOpenerRegistry.h"
#include "Editor/Registries/EditorMenuRegistry.h"
#include "Editor/Registries/EditorPluginRegistry.h"
#include "Engine/Rendering/RenderServices.h"
#include "Input/InputSystem.h"
#include "Input/KeyCodes.h"
#include "InspectorRegistry.h"
#include "Inspectors/InspectorDragHelpers.h"
#include "Logger/Logger.h"
#include "PluginAPI/EnginePlugin.h"
#include "Rendering/Core/Device.h"
#include "Rendering/Core/RenderGraph/RGFrame.h"
#include "UI/Controls/Button.h"
#include "UI/Controls/Foldout.h"
#include "UI/Controls/Label.h"
#include "UI/Controls/Slider.h"
#include "UI/Controls/TextField.h"
#include "UI/Controls/Toggle.h"
#include "UI/UIManager.h"
#include "UI/UITextureSpace.h"

#include <emscripten/emscripten.h>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <array>
#include <cctype>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace GameEngine::ThreeJsRuntime
{
namespace
{

constexpr std::size_t kMaxCollectedVfsFiles = 256u;
constexpr std::size_t kMaxCollectedVfsBytes = 16u * 1024u * 1024u;
constexpr const char* kPluginsMenuStop = "Tools/Three.js/Stop Session";

std::string ToLowerAscii(std::string_view text)
{
    std::string out(text);
    for (char& ch : out)
        ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
    return out;
}

bool IsSupportedHtmlExtension(std::string_view ext)
{
    const std::string lower = ToLowerAscii(ext);
    return lower == ".html" || lower == ".htm";
}

bool IsSupportedScriptExtension(std::string_view ext)
{
    const std::string lower = ToLowerAscii(ext);
    return lower == ".js" || lower == ".mjs";
}

std::filesystem::path StripFileSchemePath(std::string_view raw)
{
    constexpr std::string_view kPrefix = "file://";
    if (raw.size() >= kPrefix.size() && raw.substr(0, kPrefix.size()) == kPrefix)
    {
        raw.remove_prefix(kPrefix.size());
        if (raw.size() >= 3 && raw[0] == '/' &&
            std::isalpha(static_cast<unsigned char>(raw[1])) && raw[2] == ':')
        {
            raw.remove_prefix(1);
        }
    }
    return std::filesystem::path(raw);
}

std::filesystem::path ResolveStoredPath(std::string_view stored, const std::filesystem::path& projectRoot)
{
    if (stored.empty())
        return {};
    std::filesystem::path p = StripFileSchemePath(stored);
    if (p.is_relative() && !projectRoot.empty())
        p = projectRoot / p;
    return p.lexically_normal();
}

std::string MakeStoredPath(const std::filesystem::path& absPath, const std::filesystem::path& projectRoot)
{
    if (absPath.empty())
        return {};
    std::error_code ec;
    if (!projectRoot.empty())
    {
        std::filesystem::path rel = std::filesystem::relative(absPath, projectRoot, ec);
        if (!ec && !rel.empty() && rel.native().rfind("..", 0) != 0)
            return rel.generic_string();
    }
    return absPath.generic_string();
}

ECS::EntityHandle FindThreeJsSceneEntity(ECS::World& world)
{
    ECS::EntityHandle found{};
    world.Query<ECS::Read<Components::ThreeJsScene>>().Each(
        [&found](ECS::EntityHandle e, const Components::ThreeJsScene&) {
            if (!found.IsValid())
                found = e;
        });
    return found;
}

std::string AutoStartKey(ECS::EntityHandle entity, const std::filesystem::path& entry)
{
    return std::to_string(entity.Bits()) + "|" + entry.generic_string();
}

std::string ReadFileBytes(const std::filesystem::path& path, bool& outOk)
{
    outOk = false;
    std::ifstream in(path, std::ios::binary | std::ios::ate);
    if (!in.is_open())
        return {};
    const std::ifstream::pos_type sizePos = in.tellg();
    if (sizePos < 0)
        return {};
    const std::size_t size = static_cast<std::size_t>(sizePos);
    in.seekg(0, std::ios::beg);
    std::string data(size, '\0');
    if (size > 0 && !in.read(data.data(), static_cast<std::streamsize>(size)))
        return {};
    outOk = true;
    return data;
}

std::string Base64Encode(std::string_view bytes)
{
    static constexpr char kAlphabet[] =
        "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string out;
    out.reserve(((bytes.size() + 2u) / 3u) * 4u);
    std::size_t i = 0;
    while (i + 3u <= bytes.size())
    {
        const uint32_t v = (static_cast<uint8_t>(bytes[i]) << 16u) |
                           (static_cast<uint8_t>(bytes[i + 1u]) << 8u) |
                           static_cast<uint8_t>(bytes[i + 2u]);
        out.push_back(kAlphabet[(v >> 18u) & 0x3Fu]);
        out.push_back(kAlphabet[(v >> 12u) & 0x3Fu]);
        out.push_back(kAlphabet[(v >> 6u) & 0x3Fu]);
        out.push_back(kAlphabet[v & 0x3Fu]);
        i += 3u;
    }
    const std::size_t rem = bytes.size() - i;
    if (rem == 1u)
    {
        const uint32_t v = static_cast<uint8_t>(bytes[i]) << 16u;
        out.push_back(kAlphabet[(v >> 18u) & 0x3Fu]);
        out.push_back(kAlphabet[(v >> 12u) & 0x3Fu]);
        out.push_back('=');
        out.push_back('=');
    }
    else if (rem == 2u)
    {
        const uint32_t v = (static_cast<uint8_t>(bytes[i]) << 16u) |
                           (static_cast<uint8_t>(bytes[i + 1u]) << 8u);
        out.push_back(kAlphabet[(v >> 18u) & 0x3Fu]);
        out.push_back(kAlphabet[(v >> 12u) & 0x3Fu]);
        out.push_back(kAlphabet[(v >> 6u) & 0x3Fu]);
        out.push_back('=');
    }
    return out;
}

std::string GuessMimeType(const std::filesystem::path& p)
{
    const std::string ext = ToLowerAscii(p.extension().string());
    if (ext == ".js" || ext == ".mjs") return "text/javascript";
    if (ext == ".html" || ext == ".htm") return "text/html";
    if (ext == ".css") return "text/css";
    if (ext == ".json" || ext == ".gltf") return "application/json";
    if (ext == ".wasm") return "application/wasm";
    if (ext == ".png") return "image/png";
    if (ext == ".jpg" || ext == ".jpeg") return "image/jpeg";
    if (ext == ".webp") return "image/webp";
    if (ext == ".svg") return "image/svg+xml";
    if (ext == ".glb") return "model/gltf-binary";
    return "application/octet-stream";
}

bool ShouldSkipVfsEntry(const std::filesystem::path& path)
{
    const std::string name = path.filename().string();
    if (name.empty())
        return false;
    if (name[0] == '.' || name == "AssetDatabase.assetdb")
        return true;
    const std::string ext = ToLowerAscii(path.extension().string());
    return ext == ".scene" || ext == ".assetdb" || ext == ".meta";
}

void CollectDirectoryVfsEntries(const std::filesystem::path& rootDir, std::string_view keyPrefix,
                                nlohmann::json& outEntries, std::size_t& totalBytes, std::size_t& totalFiles)
{
    std::error_code ec;
    if (rootDir.empty() || !std::filesystem::is_directory(rootDir, ec))
        return;

    std::filesystem::recursive_directory_iterator it(
        rootDir, std::filesystem::directory_options::skip_permission_denied, ec);
    if (ec)
        return;

    for (const auto& entry : it)
    {
        if (totalFiles >= kMaxCollectedVfsFiles || totalBytes >= kMaxCollectedVfsBytes)
            break;
        const std::filesystem::path p = entry.path();
        if (ShouldSkipVfsEntry(p))
        {
            if (entry.is_directory(ec))
                it.disable_recursion_pending();
            continue;
        }
        if (!entry.is_regular_file(ec))
            continue;
        const std::uintmax_t fileSize = entry.file_size(ec);
        if (ec || fileSize == 0 || fileSize > (8u * 1024u * 1024u) ||
            totalBytes + static_cast<std::size_t>(fileSize) > kMaxCollectedVfsBytes)
            continue;

        std::filesystem::path rel = std::filesystem::relative(p, rootDir, ec);
        if (ec || rel.empty())
            continue;
        bool ok = false;
        const std::string bytes = ReadFileBytes(p, ok);
        if (!ok)
            continue;

        std::string key = std::string(keyPrefix);
        if (!key.empty() && key.back() != '/')
            key.push_back('/');
        key += rel.generic_string();

        outEntries[key] = nlohmann::json{
            {"mime", GuessMimeType(p)},
            {"base64", Base64Encode(bytes)},
        };
        totalBytes += bytes.size();
        ++totalFiles;
    }
}

struct WebSessionSnapshot
{
    bool Active = false;
    bool Paused = false;
    bool WebGLActive = false;
    bool WebGpuActive = false;
    uint64_t FrameCount = 0;
    uint64_t CopyCount = 0;
    uint32_t CanvasWidth = 0;
    uint32_t CanvasHeight = 0;
    std::string EntryScript;
    std::string LastError;
};

static constexpr const char* kThreeJsWebRuntimeJs = R"JS(
(() => {
    if (globalThis.__luciaThreeJsWeb) return;

    const decodeBase64 = (b64) => {
        const bin = atob(b64);
        const arr = new Uint8Array(bin.length);
        for (let i = 0; i < bin.length; ++i) arr[i] = bin.charCodeAt(i);
        return arr;
    };

    const normKey = (k) => {
        const parts = String(k || '').replaceAll('\\', '/').split('/');
        const out = [];
        for (const p of parts) {
            if (!p || p === '.') continue;
            if (p === '..') { if (out.length) out.pop(); continue; }
            out.push(p);
        }
        return out.join('/');
    };

    const mgr = {
        nextId: 1,
        sessions: new Map(),
        activeId: 0,

        createSession(payloadJson) {
            const payload = JSON.parse(payloadJson);
            const id = mgr.nextId++;

            const normalizedRaw = new Map();
            for (const [k, info] of Object.entries(payload.vfs || {})) {
                normalizedRaw.set(normKey(k), info);
            }

            const blobUrls = new Map();
            const createdUrls = [];
            const makeBlobUrl = (bytes, mime) => {
                const url = URL.createObjectURL(new Blob([bytes], { type: mime }));
                createdUrls.push(url);
                return url;
            };

            for (const [k, info] of normalizedRaw.entries()) {
                if (info.mime !== 'text/javascript') {
                    blobUrls.set(k, makeBlobUrl(decodeBase64(info.base64), info.mime));
                }
            }

            const resolveRelKey = (baseKey, spec) => {
                if (!spec || spec.startsWith('http://') || spec.startsWith('https://') ||
                    spec.startsWith('blob:') || spec.startsWith('data:')) {
                    return null;
                }
                if (spec.startsWith('/')) {
                    const stripped = normKey(spec);
                    return normalizedRaw.has(stripped) ? stripped : null;
                }
                const slash = baseKey.lastIndexOf('/');
                const dir = slash >= 0 ? baseKey.slice(0, slash + 1) : '';
                const cand = normKey(dir + spec);
                return normalizedRaw.has(cand) ? cand : null;
            };

            const jsKeys = [...normalizedRaw.entries()]
                .filter(([, v]) => v.mime === 'text/javascript')
                .map(([k]) => k);
            const jsTexts = new Map();
            const decoder = new TextDecoder();
            for (const k of jsKeys) {
                jsTexts.set(k, decoder.decode(decodeBase64(normalizedRaw.get(k).base64)));
            }

            const createJsBlob = (k, visiting) => {
                if (blobUrls.has(k)) return blobUrls.get(k);
                if (visiting.has(k)) {
                    const u = makeBlobUrl(new TextEncoder().encode(jsTexts.get(k) || ''), 'text/javascript');
                    blobUrls.set(k, u);
                    return u;
                }
                visiting.add(k);
                let src = jsTexts.get(k) || '';
                src = src.replace(
                    /(\b(?:import|export)\s+[^'"\n]*?\bfrom\s*|\bimport\s*\(\s*|\bimport\s+)(['"])(\.[^'"]+|\/[^'"]+)\2/g,
                    (m, head, q, spec) => {
                        const targetKey = resolveRelKey(k, spec);
                        if (!targetKey) return m;
                        let targetUrl = blobUrls.get(targetKey);
                        if (!targetUrl && jsTexts.has(targetKey)) {
                            targetUrl = createJsBlob(targetKey, visiting);
                        }
                        return targetUrl ? (head + q + targetUrl + q) : m;
                    }
                );
                visiting.delete(k);
                const u = makeBlobUrl(new TextEncoder().encode(src), 'text/javascript');
                blobUrls.set(k, u);
                return u;
            };
            for (const k of jsKeys) createJsBlob(k, new Set());

            const session = {
                id,
                active: true,
                paused: !!payload.paused,
                entry: String(payload.entry || ''),
                frameCount: 0,
                copyCount: 0,
                canvasWidth: 0,
                canvasHeight: 0,
                webglActive: false,
                webgpuActive: false,
                readyToCopy: false,
                lastError: '',
                width: Math.max(64, payload.width | 0),
                height: Math.max(64, payload.height | 0),
                blobUrls,
                createdUrls,
                iframe: null,
                copyCanvas: null,
                copyCtx: null,
                resumeRaf: null,
            };
            mgr.sessions.set(id, session);
            mgr.activeId = id;

            let htmlDoc = '';
            if (payload.entryIsHtml) {
                htmlDoc = String(payload.entryText || '');
                htmlDoc = htmlDoc.replace(/(<(?:script|link)\b[^>]*?\b(?:src|href)\s*=\s*)(['"])([^'"]+)\2/gi,
                    (m, prefix, q, spec) => {
                        const k = resolveRelKey(payload.entryKey || '', spec);
                        const u = k ? blobUrls.get(k) : null;
                        return u ? (prefix + q + u + q) : m;
                    });
                htmlDoc = htmlDoc.replace(/(<script\b[^>]*type\s*=\s*['"]importmap['"][^>]*>)([\s\S]*?)(<\/script>)/gi,
                    (m, open, body, close) => {
                        try {
                            const obj = JSON.parse(body);
                            if (obj && obj.imports && typeof obj.imports === 'object') {
                                for (const [impName, impSpec] of Object.entries(obj.imports)) {
                                    if (typeof impSpec === 'string') {
                                        const k = resolveRelKey(payload.entryKey || '', impSpec);
                                        if (k && blobUrls.has(k)) obj.imports[impName] = blobUrls.get(k);
                                    }
                                }
                            }
                            if (!obj.imports) obj.imports = {};
                            if (!obj.imports.three) {
                                const localThree = blobUrls.get('three.module.js') ||
                                    blobUrls.get('three/build/three.module.js');
                                if (localThree) obj.imports.three = localThree;
                            }
                            return open + JSON.stringify(obj) + close;
                        } catch (_) {
                            return m;
                        }
                    });
            } else {
                const entryJsUrl = blobUrls.get(normKey(payload.entryKey || '')) ||
                    makeBlobUrl(new TextEncoder().encode(payload.entryText || ''), 'text/javascript');
                const threeUrl = blobUrls.get('three.module.js') ||
                    blobUrls.get('three/build/three.module.js') || '';
                const importMapTag = threeUrl
                    ? '<script type="importmap">' + JSON.stringify({ imports: { three: threeUrl } }) + '</scr' + 'ipt>'
                    : '';
                htmlDoc = '<!DOCTYPE html><html><head><meta charset="utf-8">' + importMapTag +
                    '<style>html,body,canvas{margin:0;padding:0;width:100%;height:100%;overflow:hidden;background:#000;}</style>' +
                    '</head><body><script type="module" src="' + entryJsUrl + '"></scr' + 'ipt></body></html>';
            }

            const prelude = '<scr' + 'ipt>\n(() => {\n' +
                '    const mgr = window.parent && window.parent.__luciaThreeJsWeb;\n' +
                '    const session = mgr ? mgr.sessions.get(' + id + ') : null;\n' +
                '    if (!session) return;\n' +
                '    const origGetContext = HTMLCanvasElement.prototype.getContext;\n' +
                '    HTMLCanvasElement.prototype.getContext = function(type, attrs) {\n' +
                '        if (type === "webgl" || type === "webgl2" || type === "experimental-webgl") {\n' +
                '            const merged = Object.assign({}, attrs || {}, { preserveDrawingBuffer: true });\n' +
                '            const ctx = origGetContext.call(this, type, merged);\n' +
                '            if (ctx) session.webglActive = true;\n' +
                '            return ctx;\n' +
                '        }\n' +
                '        const ctx = origGetContext.call(this, type, attrs);\n' +
                '        if (type === "webgpu" && ctx && typeof ctx.configure === "function" && !ctx.__luciaWrapped) {\n' +
                '            ctx.__luciaWrapped = true;\n' +
                '            const origCfg = ctx.configure.bind(ctx);\n' +
                '            ctx.configure = function(desc) {\n' +
                '                const copySrc = (typeof GPUTextureUsage !== "undefined" ? GPUTextureUsage.COPY_SRC : 1);\n' +
                '                const patched = Object.assign({}, desc || {}, {\n' +
                '                    usage: ((desc && desc.usage) || GPUTextureUsage.RENDER_ATTACHMENT) | copySrc\n' +
                '                });\n' +
                '                session.webgpuActive = true;\n' +
                '                session.readyToCopy = false;\n' +
                '                return origCfg(patched);\n' +
                '            };\n' +
                '            if (typeof ctx.getCurrentTexture === "function") {\n' +
                '                const origCurTex = ctx.getCurrentTexture.bind(ctx);\n' +
                '                ctx.getCurrentTexture = function() {\n' +
                '                    const tex = origCurTex();\n' +
                '                    queueMicrotask(() => { if (session.active) session.readyToCopy = true; });\n' +
                '                    return tex;\n' +
                '                };\n' +
                '            }\n' +
                '        }\n' +
                '        return ctx;\n' +
                '    };\n' +
                '    const resolveVfsUrl = (rawUrl) => {\n' +
                '        if (typeof rawUrl !== "string") return null;\n' +
                '        let path = rawUrl;\n' +
                '        if (path.startsWith(location.origin + "/")) path = path.slice(location.origin.length + 1);\n' +
                '        const q = path.indexOf("?"); if (q >= 0) path = path.slice(0, q);\n' +
                '        const h = path.indexOf("#"); if (h >= 0) path = path.slice(0, h);\n' +
                '        const parts = path.replaceAll("\\\\", "/").split("/").filter(Boolean);\n' +
                '        const clean = [];\n' +
                '        for (const p of parts) {\n' +
                '            if (p === ".") continue;\n' +
                '            if (p === "..") { if (clean.length) clean.pop(); continue; }\n' +
                '            clean.push(p);\n' +
                '        }\n' +
                '        const k = clean.join("/");\n' +
                '        return session.blobUrls.get(k) || session.blobUrls.get(clean[clean.length - 1] || "") || null;\n' +
                '    };\n' +
                '    const origFetch = window.fetch.bind(window);\n' +
                '    window.fetch = function(input, init) {\n' +
                '        if (typeof input === "string") {\n' +
                '            const u = resolveVfsUrl(input);\n' +
                '            if (u) return origFetch(u, init);\n' +
                '        }\n' +
                '        return origFetch(input, init);\n' +
                '    };\n' +
                '    const imgDesc = Object.getOwnPropertyDescriptor(HTMLImageElement.prototype, "src");\n' +
                '    if (imgDesc && imgDesc.set) {\n' +
                '        Object.defineProperty(HTMLImageElement.prototype, "src", {\n' +
                '            configurable: true, enumerable: true, get: imgDesc.get,\n' +
                '            set(v) { imgDesc.set.call(this, resolveVfsUrl(String(v)) || v); }\n' +
                '        });\n' +
                '    }\n' +
                '    const reportErr = (msg) => { if (!session.lastError && msg) session.lastError = String(msg); };\n' +
                '    window.addEventListener("error", (ev) => reportErr(ev.message || (ev.error && ev.error.stack) || "Script error"));\n' +
                '    window.addEventListener("unhandledrejection", (ev) => reportErr(ev.reason ? String(ev.reason) : "Unhandled promise rejection"));\n' +
                '    const origRaf = window.requestAnimationFrame.bind(window);\n' +
                '    let pausedQueue = [];\n' +
                '    const flushPaused = (ts) => {\n' +
                '        if (session.paused || !pausedQueue.length) return;\n' +
                '        const q = pausedQueue.splice(0, pausedQueue.length);\n' +
                '        for (const fn of q) {\n' +
                '            try { fn(ts); } catch (e) { reportErr(e && e.message ? e.message : e); }\n' +
                '        }\n' +
                '    };\n' +
                '    session.resumeRaf = () => { if (!session.paused && pausedQueue.length) origRaf(flushPaused); };\n' +
                '    window.requestAnimationFrame = function(cb) {\n' +
                '        return origRaf((ts) => {\n' +
                '            if (session.paused) { pausedQueue.push(cb); return; }\n' +
                '            flushPaused(ts);\n' +
                '            session.frameCount = (session.frameCount || 0) + 1;\n' +
                '            try { cb(ts); if (session.webglActive) session.readyToCopy = true; } catch (e) { reportErr(e && e.message ? e.message : e); }\n' +
                '        });\n' +
                '    };\n' +
                '})();\n</scr' + 'ipt>';

            if (/<head\b[^>]*>/i.test(htmlDoc)) {
                htmlDoc = htmlDoc.replace(/<head\b[^>]*>/i, (m) => m + prelude);
            } else {
                htmlDoc = prelude + htmlDoc;
            }

            const iframe = document.createElement('iframe');
            iframe.setAttribute('sandbox', 'allow-scripts allow-same-origin');
            iframe.style.position = 'fixed';
            iframe.style.left = '-10000px';
            iframe.style.top = '0px';
            iframe.style.width = session.width + 'px';
            iframe.style.height = session.height + 'px';
            iframe.style.border = '0';
            iframe.style.opacity = '0';
            iframe.style.pointerEvents = 'none';
            iframe.srcdoc = htmlDoc;
            document.body.appendChild(iframe);
            session.iframe = iframe;
            return id;
        },

        destroySession(id) {
            const s = mgr.sessions.get(id);
            if (!s) return;
            s.active = false;
            if (s.iframe && s.iframe.parentNode) s.iframe.parentNode.removeChild(s.iframe);
            s.iframe = null;
            s.resumeRaf = null;
            for (const u of s.createdUrls || []) {
                try { URL.revokeObjectURL(u); } catch (_) {}
            }
            mgr.sessions.delete(id);
            if (mgr.activeId === id) mgr.activeId = 0;
        },

        updateSessionState(id, paused, vpW, vpH) {
            const s = mgr.sessions.get(id);
            if (!s) return;
            const wasPaused = !!s.paused;
            s.paused = !!paused;
            if (wasPaused && !s.paused && typeof s.resumeRaf === 'function') {
                s.resumeRaf();
            }
            if (vpW >= 64 && vpH >= 64 && (vpW !== s.width || vpH !== s.height)) {
                s.width = vpW;
                s.height = vpH;
                if (s.iframe) {
                    s.iframe.style.width = vpW + 'px';
                    s.iframe.style.height = vpH + 'px';
                    if (s.iframe.contentWindow) {
                        try { s.iframe.contentWindow.dispatchEvent(new Event('resize')); } catch (_) {}
                    }
                }
            }
        },

        copyToWgpuTexture(id, gpuDev, gpuTex, targetW, targetH) {
            const s = mgr.sessions.get(id);
            if (!s || !s.active || !s.iframe || !s.iframe.contentDocument) return 0;
            if (!gpuDev || !gpuDev.queue || !gpuTex) return 0;
            const canvases = s.iframe.contentDocument.querySelectorAll('canvas');
            let bestCanvas = null;
            let bestArea = 0;
            for (const c of canvases) {
                const area = (c.width || 0) * (c.height || 0);
                if (area > bestArea) {
                    bestArea = area;
                    bestCanvas = c;
                }
            }
            if (!bestCanvas || bestArea <= 0 || !s.readyToCopy) return 0;
            s.canvasWidth = bestCanvas.width >>> 0;
            s.canvasHeight = bestCanvas.height >>> 0;

            let src = bestCanvas;
            if (bestCanvas.width !== targetW || bestCanvas.height !== targetH) {
                if (!s.copyCanvas) {
                    s.copyCanvas = document.createElement('canvas');
                    s.copyCtx = s.copyCanvas.getContext('2d');
                }
                if (s.copyCanvas.width !== targetW || s.copyCanvas.height !== targetH) {
                    s.copyCanvas.width = targetW;
                    s.copyCanvas.height = targetH;
                }
                if (!s.copyCtx) return 0;
                s.copyCtx.clearRect(0, 0, targetW, targetH);
                s.copyCtx.drawImage(bestCanvas, 0, 0, targetW, targetH);
                src = s.copyCanvas;
            }
            try {
                gpuDev.queue.copyExternalImageToTexture(
                    { source: src, flipY: false },
                    { texture: gpuTex },
                    { width: targetW, height: targetH, depthOrArrayLayers: 1 }
                );
                s.copyCount = (s.copyCount || 0) + 1;
                return 1;
            } catch (err) {
                if (!s.lastError) s.lastError = String(err && err.message ? err.message : err);
                return 0;
            }
        },

        forwardPointer(id, move, down, up, button, nx, ny, wheelY) {
            const s = mgr.sessions.get(id);
            if (!s || !s.iframe || !s.iframe.contentDocument) return;
            const doc = s.iframe.contentDocument;
            const canvas = doc.querySelector('canvas') || doc.body;
            if (!canvas) return;
            const cx = nx * (s.width || 1280);
            const cy = ny * (s.height || 720);
            if (move) {
                canvas.dispatchEvent(new PointerEvent('pointermove', { bubbles: true, clientX: cx, clientY: cy, pointerId: 1 }));
                canvas.dispatchEvent(new MouseEvent('mousemove', { bubbles: true, clientX: cx, clientY: cy }));
            }
            if (down) {
                canvas.dispatchEvent(new PointerEvent('pointerdown', { bubbles: true, button, clientX: cx, clientY: cy, pointerId: 1 }));
                canvas.dispatchEvent(new MouseEvent('mousedown', { bubbles: true, button, clientX: cx, clientY: cy }));
            }
            if (up) {
                canvas.dispatchEvent(new PointerEvent('pointerup', { bubbles: true, button, clientX: cx, clientY: cy, pointerId: 1 }));
                canvas.dispatchEvent(new MouseEvent('mouseup', { bubbles: true, button, clientX: cx, clientY: cy }));
            }
            if (Math.abs(wheelY) > 1e-4) {
                canvas.dispatchEvent(new WheelEvent('wheel', { bubbles: true, cancelable: true, deltaY: wheelY, clientX: cx, clientY: cy }));
            }
        }
    };

    globalThis.__luciaThreeJsWeb = mgr;
    globalThis.__luciaThreeJsWebStatus = function() {
        const s = mgr.activeId ? mgr.sessions.get(mgr.activeId) : null;
        if (!s) {
            return {
                active: false, paused: false, entry: '', frameCount: 0, copyCount: 0,
                canvasWidth: 0, canvasHeight: 0, webglActive: false, webgpuActive: false, lastError: ''
            };
        }
        return {
            active: !!s.active,
            paused: !!s.paused,
            entry: s.entry || '',
            frameCount: s.frameCount || 0,
            copyCount: s.copyCount || 0,
            canvasWidth: s.canvasWidth || 0,
            canvasHeight: s.canvasHeight || 0,
            webglActive: !!s.webglActive,
            webgpuActive: !!s.webgpuActive,
            lastError: s.lastError || ''
        };
    };
})();
)JS";

#if defined(__clang__)
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdollar-in-identifier-extension"
#endif

void EnsureJsRuntimeInstalled()
{
    EM_ASM({ if (!globalThis.__luciaThreeJsWeb) (0, eval)(UTF8ToString($0)); }, kThreeJsWebRuntimeJs);
}

int JsCreateThreeJsSession(const char* payloadJson)
{
    EnsureJsRuntimeInstalled();
    return EM_ASM_INT({ return globalThis.__luciaThreeJsWeb.createSession(UTF8ToString($0)); }, payloadJson);
}

void JsDestroyThreeJsSession(int sessionId)
{
    if (sessionId <= 0)
        return;
    EM_ASM({ if (globalThis.__luciaThreeJsWeb) globalThis.__luciaThreeJsWeb.destroySession($0); }, sessionId);
}

void JsUpdateThreeJsSessionState(int sessionId, bool paused, uint32_t vpW, uint32_t vpH)
{
    if (sessionId <= 0)
        return;
    EM_ASM({ if (globalThis.__luciaThreeJsWeb) globalThis.__luciaThreeJsWeb.updateSessionState($0, $1, $2, $3); },
           sessionId, paused ? 1 : 0, vpW, vpH);
}

bool JsPollStatusSafe(int sessionId, WebSessionSnapshot& out)
{
    if (sessionId <= 0)
        return false;
    uint32_t frames = 0;
    uint32_t copies = 0;
    uint32_t cw = 0;
    uint32_t ch = 0;
    uint32_t flags = 0;
    char errBuf[1024]{};
    // clang-format off
    const int active = EM_ASM_INT({
        const mgr = globalThis.__luciaThreeJsWeb;
        const s = mgr ? mgr.sessions.get($0) : null;
        if (!s || !s.active) return 0;
        setValue($1, (s.frameCount || 0) >>> 0, 'i32');
        setValue($2, (s.copyCount || 0) >>> 0, 'i32');
        setValue($3, (s.canvasWidth || 0) >>> 0, 'i32');
        setValue($4, (s.canvasHeight || 0) >>> 0, 'i32');
        setValue($5, (s.webglActive ? 1 : 0) | (s.webgpuActive ? 2 : 0), 'i32');
        if (s.lastError) stringToUTF8(String(s.lastError), $6, $7);
        else HEAPU8[$6] = 0;
        return 1;
    }, sessionId, &frames, &copies, &cw, &ch, &flags, errBuf, static_cast<int>(sizeof(errBuf)));
    // clang-format on
    out.Active = (active != 0);
    out.FrameCount = frames;
    out.CopyCount = copies;
    out.CanvasWidth = cw;
    out.CanvasHeight = ch;
    out.WebGLActive = (flags & 1u) != 0;
    out.WebGpuActive = (flags & 2u) != 0;
    out.LastError = errBuf;
    return out.Active;
}

bool JsCopyIframeCanvasToWgpuTexture(int sessionId, void* wgpuDevicePtr, void* wgpuTexturePtr,
                                     uint32_t targetW, uint32_t targetH)
{
    if (sessionId <= 0 || !wgpuDevicePtr || !wgpuTexturePtr || targetW == 0 || targetH == 0)
        return false;
    return EM_ASM_INT(
               {
                   const mgr = globalThis.__luciaThreeJsWeb;
                   if (!mgr || typeof WebGPU === 'undefined' || !WebGPU.getJsObject) return 0;
                   return mgr.copyToWgpuTexture($0, WebGPU.getJsObject($1), WebGPU.getJsObject($2), $3, $4);
               },
               sessionId, wgpuDevicePtr, wgpuTexturePtr, targetW, targetH) != 0;
}

void JsForwardPointerOrWheel(int sessionId, bool move, bool down, bool up, int button, float nx, float ny,
                             float wheelY)
{
    if (sessionId <= 0)
        return;
    EM_ASM(
        {
            if (globalThis.__luciaThreeJsWeb)
                globalThis.__luciaThreeJsWeb.forwardPointer($0, $1, $2, $3, $4, $5, $6, $7);
        },
        sessionId, move ? 1 : 0, down ? 1 : 0, up ? 1 : 0, button, nx, ny, wheelY);
}

#if defined(__clang__)
#pragma clang diagnostic pop
#endif

class ThreeJsWebEnginePlugin final : public Plugins::IEnginePlugin
{
public:
    const Plugins::PluginDescriptor& GetDescriptor() const override
    {
        static const Plugins::PluginDescriptor descriptor{"threejs-runtime", "Three.js Native Runtime", "0.1.0", true};
        return descriptor;
    }

    void RegisterEngineComponents() override { RegisterThreeJsSceneComponent(); }
    void RegisterSceneSchemas() override { RegisterThreeJsSceneSchema(); }
};

class ThreeJsWebEditorPlugin final : public Editor::IEditorPlugin
{
public:
    ThreeJsWebEditorPlugin() : m_Alive(std::make_shared<bool>(true)) {}
    ~ThreeJsWebEditorPlugin() override
    {
        *m_Alive = false;
        StopSession(/*userInitiated=*/false);
    }

    const Plugins::PluginDescriptor& GetDescriptor() const override
    {
        static const Plugins::PluginDescriptor descriptor{"threejs-runtime", "Three.js Scene", "0.1.0", true};
        return descriptor;
    }

    void RegisterInspectors() override
    {
        RegisterThreeJsSceneComponentAndSchema();

        const ECS::ComponentTypeId sceneTypeId = ECS::GetComponentTypeId<Components::ThreeJsScene>();
        Editor::EditorComponentTraits traits;
        traits.DisplayName = "Three.js Scene";
        traits.InspectorCategory = "Rendering";
        traits.InspectorTooltip = "Browser Three.js / WebGL2 / WebGPU scene presented inside Lucia Editor";
        Editor::EditorComponentTraitsRegistry::Get().Register(sceneTypeId, std::move(traits));

        std::weak_ptr<bool> alive = m_Alive;
        InspectorRegistry::Get().RegisterComponentInspector<Components::ThreeJsScene>(
            [this, alive](const InspectorContext& ctx) {
                ECS::World* initWorld = ctx.GetWorld ? ctx.GetWorld() : ctx.World;
                if (!initWorld || !initWorld->IsValid(ctx.Entity))
                    return;
                const auto* compPtr = initWorld->GetComponent<Components::ThreeJsScene>(ctx.Entity);
                if (!compPtr)
                    return;

                const Components::ThreeJsScene initialComp = *compPtr;
                const ECS::EntityHandle entity = ctx.Entity;
                auto getWorld = ctx.GetWorld;
                auto fallbackWorld = ctx.World;
                auto changeNotifications = ctx.ChangeNotifications;

                auto resolveWorld = [getWorld, fallbackWorld]() -> ECS::World* {
                    return getWorld ? getWorld() : fallbackWorld;
                };
                auto mutateComp = [resolveWorld, entity, changeNotifications](auto&& mutator, bool dirty) {
                    ECS::World* w = resolveWorld();
                    if (!w || !w->IsValid(entity))
                        return;
                    auto* comp = w->GetComponentForWrite<Components::ThreeJsScene>(entity);
                    if (!comp)
                        return;
                    mutator(*comp);
                    if (changeNotifications)
                    {
                        Editor::EditorChangeNotifications::ComponentChangedEvent ev{};
                        ev.world = w;
                        ev.entity = entity;
                        ev.componentType = ECS::GetComponentTypeId<Components::ThreeJsScene>();
                        ev.kind = Editor::EditorChangeNotifications::ChangeKind::Commit;
                        ev.Untracked = !dirty;
                        changeNotifications->NotifyComponentChanged(ev);
                    }
                };

                WebSessionSnapshot snap{};
                if (m_SessionId > 0)
                    JsPollStatusSafe(m_SessionId, snap);

                auto statusLabel = std::make_unique<Label>();
                if (snap.Active)
                {
                    statusLabel->SetText("Web Three.js Active  |  Frames: " + std::to_string(snap.FrameCount) +
                                         "  |  Copies: " + std::to_string(snap.CopyCount) + "  |  Canvas: " +
                                         std::to_string(snap.CanvasWidth) + "x" + std::to_string(snap.CanvasHeight));
                }
                else
                {
                    statusLabel->SetText("Web Three.js Idle");
                }
                ctx.Parent->AddChild(std::move(statusLabel));

                if (!snap.LastError.empty())
                    InspectorUI::AddNotice(ctx.Parent, snap.LastError, EditorUI::InspectorNotice::Kind::Error);

                {
                    auto row = std::make_unique<UIElement>();
                    row->AddClass("inspector-row");

                    auto runBtn = std::make_unique<Button>();
                    runBtn->AddClass("small");
                    runBtn->AddClass("secondary");
                    runBtn->SetText(snap.Active ? "Reload" : "Run");
                    runBtn->SetOnClick([this, alive, resolveWorld, entity](UIEvent&) {
                        const auto lock = alive.lock();
                        if (!lock || !*lock || !m_Attached)
                            return;
                        ECS::World* w = resolveWorld();
                        if (!w || !w->IsValid(entity))
                            return;
                        const auto* comp = w->GetComponent<Components::ThreeJsScene>(entity);
                        if (!comp)
                            return;
                        const std::filesystem::path projectRoot = EngineCore::GetInstance().GetWorkspaceRoot();
                        const std::filesystem::path entry = ResolveStoredPath(GetEntryScript(*comp), projectRoot);
                        const std::filesystem::path threeRoot = ResolveStoredPath(GetThreeRoot(*comp), projectRoot);
                        const std::filesystem::path webRoot = ResolveStoredPath(GetWebLibraryRoot(*comp), projectRoot);
                        std::string err;
                        if (!StartSession(entry, threeRoot, webRoot, 1280, 720, err, entity))
                            Logger::Log::Error("[ThreeJsWebEditorPlugin] Failed to start '{}': {}", entry.string(), err);
                    });
                    row->AddChild(std::move(runBtn));

                    auto stopBtn = std::make_unique<Button>();
                    stopBtn->AddClass("small");
                    stopBtn->AddClass("secondary");
                    stopBtn->SetText("Stop");
                    stopBtn->SetEnabled(snap.Active);
                    stopBtn->SetOnClick([this, alive](UIEvent&) {
                        const auto lock = alive.lock();
                        if (!lock || !*lock || !m_Attached)
                            return;
                        StopSession(/*userInitiated=*/true);
                    });
                    row->AddChild(std::move(stopBtn));
                    ctx.Parent->AddChild(std::move(row));
                }

                TextField* entryField = InspectorUI::AddTextRow(
                    ctx.Parent, "Entry Script", GetEntryScript(initialComp),
                    "HTML (.html/.htm) or ES module (.js/.mjs) path for the Three.js scene");
                entryField->SetOnValueChanged([this, alive, mutateComp, resolveWorld, entity](const std::string& v) {
                    mutateComp([&v](Components::ThreeJsScene& c) { SetEntryScript(c, v); }, /*dirty=*/true);
                    const auto lock = alive.lock();
                    if (!lock || !*lock || !m_Attached || v.empty())
                        return;
                    ECS::World* w = resolveWorld();
                    const auto* comp = (w && w->IsValid(entity)) ? w->GetComponent<Components::ThreeJsScene>(entity) : nullptr;
                    if (!comp || (!comp->AutoStart && m_SessionId <= 0))
                        return;
                    const std::filesystem::path projectRoot = EngineCore::GetInstance().GetWorkspaceRoot();
                    const std::filesystem::path resolved = ResolveStoredPath(v, projectRoot);
                    std::error_code ec;
                    if (!resolved.empty() && std::filesystem::is_regular_file(resolved, ec))
                    {
                        std::string err;
                        if (!StartSession(resolved, ResolveStoredPath(GetThreeRoot(*comp), projectRoot),
                                          ResolveStoredPath(GetWebLibraryRoot(*comp), projectRoot), 1280, 720, err, entity))
                        {
                            Logger::Log::Error("[ThreeJsWebEditorPlugin] Failed to launch '{}': {}", resolved.string(), err);
                        }
                    }
                });

                InspectorDrag::AddToggleRow(
                    ctx.Parent, "Auto Start", initialComp.AutoStart,
                    [mutateComp](bool v) { mutateComp([v](Components::ThreeJsScene& c) { c.AutoStart = v; }, true); },
                    "Automatically launch the Three.js scene when opened");

                {
                    const float initialScale = std::clamp(initialComp.ResolutionScale, 0.25f, 2.0f);
                    auto applyScale = [this, alive, mutateComp](float v) {
                        const float clamped = std::clamp(v, 0.25f, 2.0f);
                        mutateComp([clamped](Components::ThreeJsScene& c) { c.ResolutionScale = clamped; }, true);
                        if (const auto lock = alive.lock(); lock && *lock)
                        {
                            m_ResolutionScale = clamped;
                            m_LastViewportW = 0;
                            m_LastViewportH = 0;
                        }
                    };
                    auto row = InspectorDrag::AddFloatSliderRow(ctx.Parent, "Resolution Scale", initialScale, 0.25f, 2.0f,
                                                                applyScale, applyScale,
                                                                "Render resolution multiplier relative to viewport size");
                    if (row.Slider)
                        row.Slider->SetStep(0.05f);
                }

                auto pathsFoldout = std::make_unique<Foldout>();
                pathsFoldout->SetTitle("Module Paths");
                pathsFoldout->AddClass("rp-foldout");
                pathsFoldout->SetExpanded(false);
                Foldout* pathsPtr = pathsFoldout.get();
                ctx.Parent->AddChild(std::move(pathsFoldout));

                TextField* threeField = InspectorUI::AddTextRow(pathsPtr, "Three.js Root", GetThreeRoot(initialComp),
                                                                "Optional custom Three.js directory path");
                threeField->SetOnValueChanged([mutateComp](const std::string& v) {
                    mutateComp([&v](Components::ThreeJsScene& c) { SetThreeRoot(c, v); }, true);
                });

                TextField* webField = InspectorUI::AddTextRow(pathsPtr, "WebLibrary Root", GetWebLibraryRoot(initialComp),
                                                              "Optional custom WebLibrary modules path");
                webField->SetOnValueChanged([mutateComp](const std::string& v) {
                    mutateComp([&v](Components::ThreeJsScene& c) { SetWebLibraryRoot(c, v); }, true);
                });
            });
    }

    void OnEditorAttach(const Editor::EditorHostServices& host) override
    {
        m_Host = host;
        m_Attached = true;
        EnsureJsRuntimeInstalled();
        RegisterThreeJsSceneComponentAndSchema();
        std::weak_ptr<bool> alive = m_Alive;

        if (m_Host.RegisterRenderGraphTick && m_RenderGraphTick == 0)
        {
            m_RenderGraphTick = m_Host.RegisterRenderGraphTick(
                [this, alive](uint64_t windowId, UIManager* ui, Rendering::RenderGraph::RGFrame& frame) {
                    const auto lock = alive.lock();
                    if (!lock || !*lock || !m_Attached)
                        return;
                    TickRenderGraph(windowId, ui, frame);
                },
                [this, alive]() {
                    const auto lock = alive.lock();
                    m_RenderGraphTick = 0;
                    if (lock && *lock)
                    {
                        DestroyOutputTexture();
                        ClearExternalViewportOverride();
                        if (m_SessionId > 0)
                        {
                            JsDestroyThreeJsSession(m_SessionId);
                            m_SessionId = 0;
                        }
                    }
                });
        }

        m_StopMenuItem = Editor::EditorMenuRegistry::Get().RegisterMenuItem({kPluginsMenuStop, 10, [this, alive] {
            const auto lock = alive.lock();
            if (!lock || !*lock || !m_Attached)
                return;
            StopSession(/*userInitiated=*/true);
        }});

        Editor::AssetOpenerRegistry::Get().Register(
            {"threejs.html",
             [alive](std::string_view lowerExt) {
                 const auto lock = alive.lock();
                 return lock && *lock && IsSupportedHtmlExtension(lowerExt);
             },
             [this, alive](const std::filesystem::path& file) {
                 const auto lock = alive.lock();
                 if (!lock || !*lock || !m_Attached)
                     return false;
                 std::error_code ec;
                 if (file.empty() || !std::filesystem::is_regular_file(file, ec))
                     return false;
                 std::string err;
                 if (!StartSession(file, {}, {}, 1280, 720, err))
                 {
                     Logger::Log::Error("[ThreeJsWebEditorPlugin] Failed to open HTML asset '{}': {}",
                                        file.string(), err);
                     return false;
                 }
                 return true;
             }});
    }

    void OnEditorUpdate() override
    {
        if (m_SessionId <= 0)
        {
            TryAutoStartFromWorld();
            if (m_SessionId <= 0)
                return;
        }

        const bool inPlayMode = m_Host.IsPlayingOrPaused && m_Host.IsPlayingOrPaused();
        const bool isPaused = m_Host.IsPaused && m_Host.IsPaused();
        // Keep the Three.js scene ticking in Scene View preview while paused only if explicitly wanted;
        // default: active in edit preview or actively playing, paused when play mode is paused.
        const bool pausedForIframe = (inPlayMode && isPaused);
        JsUpdateThreeJsSessionState(m_SessionId, pausedForIframe, m_LastViewportW, m_LastViewportH);

        if (inPlayMode && !isPaused)
            ForwardInputIfFocused();

        WebSessionSnapshot snap{};
        if (JsPollStatusSafe(m_SessionId, snap) && !snap.LastError.empty() && snap.LastError != m_LastReportedError)
        {
            m_LastReportedError = snap.LastError;
            Logger::Log::Error("[ThreeJsWebEditorPlugin] Browser JS error: {}", m_LastReportedError);
        }
    }

    void OnSceneInvalidated() override
    {
        ClearExternalViewportOverride();
        StopSession(/*userInitiated=*/false);
        m_ManuallyStoppedRoot = {};
        m_FailedAutoStartKey.clear();
    }

    void OnEditorShutdown() override
    {
        m_Attached = false;
        if (m_RenderGraphTick != 0 && m_Host.UnregisterRenderGraphTick)
            m_Host.UnregisterRenderGraphTick(m_RenderGraphTick);
        m_RenderGraphTick = 0;
        m_StopMenuItem.Reset();
        m_Host = {};
        DestroyOutputTexture();
        StopSession(/*userInitiated=*/false);
    }

    bool TryInvokeCommand(std::string_view method, const nlohmann::json& params, nlohmann::json& outResult) override
    {
        if (method == "threejs_status")
        {
            WebSessionSnapshot snap{};
            if (m_SessionId > 0)
                JsPollStatusSafe(m_SessionId, snap);
            outResult = nlohmann::json{
                {"running", snap.Active},
                {"entry", snap.EntryScript.empty() ? m_LastEntry.generic_string() : snap.EntryScript},
                {"frameCount", snap.FrameCount},
                {"copyCount", snap.CopyCount},
                {"outputWidth", m_OutputWidth},
                {"outputHeight", m_OutputHeight},
                {"canvasWidth", snap.CanvasWidth},
                {"canvasHeight", snap.CanvasHeight},
                {"webglActive", snap.WebGLActive},
                {"webgpuActive", snap.WebGpuActive},
                {"lastError", snap.LastError},
            };
            return true;
        }
        if (method == "threejs_stop")
        {
            StopSession(/*userInitiated=*/true);
            outResult = nlohmann::json{{"stopped", true}};
            return true;
        }
        if (method == "threejs_run")
        {
            if (!params.contains("entry") || !params["entry"].is_string())
            {
                outResult = nlohmann::json{{"error", "threejs_run requires string parameter 'entry'"}};
                return true;
            }
            const std::filesystem::path projectRoot = EngineCore::GetInstance().GetWorkspaceRoot();
            const std::filesystem::path entry = ResolveStoredPath(params["entry"].get<std::string>(), projectRoot);
            const std::filesystem::path threeRoot =
                ResolveStoredPath(params.value("threeRoot", std::string{}), projectRoot);
            const std::filesystem::path webRoot =
                ResolveStoredPath(params.value("webLibraryRoot", std::string{}), projectRoot);
            std::string err;
            if (!StartSession(entry, threeRoot, webRoot, params.value("width", 1280), params.value("height", 720), err))
            {
                outResult = nlohmann::json{{"error", err}};
                return true;
            }
            outResult = nlohmann::json{{"running", true}, {"entry", entry.generic_string()}};
            return true;
        }
        return false;
    }

private:
    bool StartSession(const std::filesystem::path& entryScript, const std::filesystem::path& explicitThree,
                      const std::filesystem::path& explicitWeb, int32_t width, int32_t height,
                      std::string& outError, ECS::EntityHandle existingRoot = {})
    {
        outError.clear();
        const std::filesystem::path projectRoot = EngineCore::GetInstance().GetWorkspaceRoot();
        const std::filesystem::path resolvedEntry = ResolveStoredPath(entryScript.generic_string(), projectRoot);
        std::error_code ec;
        if (resolvedEntry.empty() || !std::filesystem::is_regular_file(resolvedEntry, ec))
        {
            outError = "Three.js entry file does not exist: " + resolvedEntry.generic_string();
            return false;
        }

        const std::string ext = resolvedEntry.extension().string();
        const bool isHtml = IsSupportedHtmlExtension(ext);
        if (!isHtml && !IsSupportedScriptExtension(ext))
        {
            outError = "Unsupported Three.js entry extension: " + ext;
            return false;
        }

        bool readOk = false;
        const std::string entryText = ReadFileBytes(resolvedEntry, readOk);
        if (!readOk)
        {
            outError = "Failed to read Three.js entry file: " + resolvedEntry.generic_string();
            return false;
        }

        if (m_SessionId > 0)
        {
            JsDestroyThreeJsSession(m_SessionId);
            m_SessionId = 0;
        }

        ECS::World* world = EngineCore::GetInstance().GetPrimaryWorld();
        ECS::EntityHandle rootEntity =
            (existingRoot.IsValid() && world && world->IsValid(existingRoot) &&
             world->HasComponent<Components::ThreeJsScene>(existingRoot))
                ? existingRoot
                : (world ? FindThreeJsSceneEntity(*world) : ECS::EntityHandle{});
        if (world && rootEntity.IsValid())
        {
            if (auto* comp = world->GetComponentForWrite<Components::ThreeJsScene>(rootEntity))
            {
                m_ResolutionScale = std::clamp(comp->ResolutionScale, 0.25f, 2.0f);
                const std::string stored = MakeStoredPath(resolvedEntry, projectRoot);
                if (GetEntryScript(*comp) != stored)
                    SetEntryScript(*comp, stored);
            }
        }

        int32_t vpW = std::clamp(width, 64, 3840);
        int32_t vpH = std::clamp(height, 64, 3840);
        if (m_Host.GetViewportSize)
        {
            uint32_t liveW = 0;
            uint32_t liveH = 0;
            if (m_Host.GetViewportSize(0, liveW, liveH) && liveW >= 64u && liveH >= 64u)
            {
                vpW = static_cast<int32_t>(std::clamp(
                    static_cast<uint32_t>(std::lround(static_cast<double>(liveW) * m_ResolutionScale)), 64u, 3840u));
                vpH = static_cast<int32_t>(std::clamp(
                    static_cast<uint32_t>(std::lround(static_cast<double>(liveH) * m_ResolutionScale)), 64u, 3840u));
            }
        }

        nlohmann::json vfsEntries = nlohmann::json::object();
        std::size_t totalBytes = 0;
        std::size_t totalFiles = 0;
        const std::filesystem::path entryDir = resolvedEntry.parent_path();
        CollectDirectoryVfsEntries(entryDir, "", vfsEntries, totalBytes, totalFiles);
        if (!explicitThree.empty())
            CollectDirectoryVfsEntries(explicitThree, "three", vfsEntries, totalBytes, totalFiles);
        if (!explicitWeb.empty())
            CollectDirectoryVfsEntries(explicitWeb, "weblibrary", vfsEntries, totalBytes, totalFiles);

        const nlohmann::json payload = {
            {"entry", resolvedEntry.generic_string()},
            {"entryKey", resolvedEntry.filename().generic_string()},
            {"entryIsHtml", isHtml},
            {"entryText", entryText},
            {"paused", false},
            {"width", vpW},
            {"height", vpH},
            {"vfs", std::move(vfsEntries)},
        };
        const std::string payloadStr = payload.dump();

        m_SessionId = JsCreateThreeJsSession(payloadStr.c_str());
        if (m_SessionId <= 0)
        {
            outError = "Failed to instantiate browser Three.js iframe session";
            return false;
        }

        m_LastEntry = resolvedEntry;
        m_LastViewportW = static_cast<uint32_t>(vpW);
        m_LastViewportH = static_cast<uint32_t>(vpH);
        m_RootEntity = rootEntity;
        m_ManuallyStoppedRoot = {};
        m_FailedAutoStartKey.clear();
        m_LastReportedError.clear();
        Logger::Log::Info("[ThreeJsWebEditorPlugin] Started browser Three.js session #{} for '{}' ({}x{})",
                          m_SessionId, resolvedEntry.generic_string(), vpW, vpH);
        return true;
    }

    void StopSession(bool userInitiated)
    {
        if (userInitiated && m_RootEntity.IsValid())
            m_ManuallyStoppedRoot = m_RootEntity;
        ClearExternalViewportOverride();
        if (m_SessionId > 0)
        {
            JsDestroyThreeJsSession(m_SessionId);
            m_SessionId = 0;
        }
        m_LastViewportW = 0;
        m_LastViewportH = 0;
        m_RootEntity = {};
        m_HasPrevMouse = false;
        m_PrevMouseLeftDown = false;
    }

    void TryAutoStartFromWorld()
    {
        ECS::World* world = EngineCore::GetInstance().GetPrimaryWorld();
        if (!world || !EngineCore::GetInstance().GetRenderServices())
            return;

        ECS::EntityHandle candidate = FindThreeJsSceneEntity(*world);
        if (!candidate.IsValid() || candidate == m_ManuallyStoppedRoot)
            return;

        const auto* comp = world->GetComponent<Components::ThreeJsScene>(candidate);
        if (!comp || !comp->AutoStart)
            return;

        const std::filesystem::path projectRoot = EngineCore::GetInstance().GetWorkspaceRoot();
        const std::filesystem::path entry = ResolveStoredPath(GetEntryScript(*comp), projectRoot);
        if (entry.empty())
            return;

        const std::string key = AutoStartKey(candidate, entry);
        if (key == m_FailedAutoStartKey)
            return;

        std::string err;
        if (!StartSession(entry, ResolveStoredPath(GetThreeRoot(*comp), projectRoot),
                          ResolveStoredPath(GetWebLibraryRoot(*comp), projectRoot), 1280, 720, err, candidate))
        {
            m_FailedAutoStartKey = key;
            Logger::Log::Error("[ThreeJsWebEditorPlugin] Auto-start failed for '{}': {}", entry.string(), err);
        }
    }

    void EnsureOutputTexture(Rendering::IDevice* device, uint32_t w, uint32_t h)
    {
        if (!device || w == 0 || h == 0)
            return;
        if (m_OutputTexture.IsValid() && m_TextureDevice == device && m_OutputWidth == w && m_OutputHeight == h)
            return;

        DestroyOutputTexture();

        Rendering::TextureDesc desc{};
        desc.width = w;
        desc.height = h;
        desc.depth = 1;
        desc.mipLevels = 1;
        desc.arrayLayers = 1;
        desc.format = static_cast<uint32_t>(Rendering::TextureFormat::RGBA8_UNORM);
        desc.usage = static_cast<uint32_t>(Rendering::TextureUsage::ShaderResource |
                                           Rendering::TextureUsage::RenderTarget |
                                           Rendering::TextureUsage::TransferDst);
        desc.persistent = true;
        desc.initialState = Rendering::ResourceState::ShaderResource;
        desc.debugName = "ThreeJs.WebOutput";

        m_OutputTexture = device->CreateTexture(desc);
        if (m_OutputTexture.IsValid())
        {
            m_TextureDevice = device;
            m_OutputWidth = w;
            m_OutputHeight = h;
        }
    }

    void DestroyOutputTexture()
    {
        if (m_OutputTexture.IsValid() && m_TextureDevice)
            m_TextureDevice->DestroyTexture(m_OutputTexture);
        m_OutputTexture = {};
        m_TextureDevice = nullptr;
        m_OutputWidth = 0;
        m_OutputHeight = 0;
    }

    void TickRenderGraph(uint64_t windowId, UIManager* ui, Rendering::RenderGraph::RGFrame& frame)
    {
        if (!ui || m_SessionId <= 0)
            return;

        uint32_t vpW = 0;
        uint32_t vpH = 0;
        if (!m_Host.GetViewportSize || !m_Host.GetViewportSize(windowId, vpW, vpH))
            return;

        vpW = std::clamp(static_cast<uint32_t>(std::lround(static_cast<double>(vpW) * m_ResolutionScale)), 64u, 3840u);
        vpH = std::clamp(static_cast<uint32_t>(std::lround(static_cast<double>(vpH) * m_ResolutionScale)), 64u, 3840u);
        if (vpW != m_LastViewportW || vpH != m_LastViewportH)
        {
            m_LastViewportW = vpW;
            m_LastViewportH = vpH;
            JsUpdateThreeJsSessionState(m_SessionId, false, vpW, vpH);
        }

        Engine::Renderer::RenderServices* rs = EngineCore::GetInstance().GetRenderServices();
        Rendering::IDevice* device = rs ? rs->GetDevice() : nullptr;
        if (!device)
            return;

        EnsureOutputTexture(device, vpW, vpH);
        if (!m_OutputTexture.IsValid())
            return;

        void* wgpuDev = device->GetNativeDeviceHandle();
        void* wgpuTex = device->GetNativeTextureHandle(m_OutputTexture);
        if (wgpuDev && wgpuTex)
            JsCopyIframeCanvasToWgpuTexture(m_SessionId, wgpuDev, wgpuTex, m_OutputWidth, m_OutputHeight);

        const Rendering::RenderGraph::RGTexture rgTex = frame.ImportExternalTexture(
            "ThreeJs.WebOutput", m_OutputTexture, Rendering::ResourceState::ShaderResource,
            Rendering::TextureFormat::RGBA8_UNORM);
        if (!rgTex.IsValid())
            return;

        const bool playing = m_Host.IsPlayingOrPaused && m_Host.IsPlayingOrPaused();
        if (!playing && m_Host.DeclareExternalSceneOverlaysRG)
            m_Host.DeclareExternalSceneOverlaysRG(windowId, frame, rgTex);

        ui->SetExternalTextureRG("scene_main", m_OutputWidth, m_OutputHeight, UI::UITextureSpace::SdrFinalized(),
                                 Rendering::TextureFormat::RGBA8_UNORM);
        ui->PublishExternalTextureRG("scene_main", frame, rgTex);
        ui->SetExternalTextureRG("game_main", m_OutputWidth, m_OutputHeight, UI::UITextureSpace::SdrFinalized(),
                                 Rendering::TextureFormat::RGBA8_UNORM);
        ui->PublishExternalTextureRG("game_main", frame, rgTex);

        if (m_Host.SetExternalGameViewActive)
            m_Host.SetExternalGameViewActive(windowId, true);
        if (m_Host.SetExternalViewportOverride)
        {
            m_Host.SetExternalViewportOverride(windowId, true);
            m_ExternalViewportActive = true;
        }
    }

    void ClearExternalViewportOverride()
    {
        if (m_ExternalViewportActive && m_Host.SetExternalViewportOverride)
        {
            m_Host.SetExternalViewportOverride(0, false);
            m_ExternalViewportActive = false;
        }
    }

    void ForwardInputIfFocused()
    {
        if (m_SessionId <= 0)
            return;
        auto* input = EngineCore::GetInstance().GetInputSystem();
        if (!input)
            return;
        const Mathematics::Vector2 pos = input->GetMousePosition();
        const float nx = (m_LastViewportW > 0) ? std::clamp(pos.x / static_cast<float>(m_LastViewportW), 0.0f, 1.0f) : 0.5f;
        const float ny = (m_LastViewportH > 0) ? std::clamp(pos.y / static_cast<float>(m_LastViewportH), 0.0f, 1.0f) : 0.5f;
        const bool moved = !m_HasPrevMouse || std::abs(nx - m_PrevMouseNx) > 1e-4f || std::abs(ny - m_PrevMouseNy) > 1e-4f;
        m_PrevMouseNx = nx;
        m_PrevMouseNy = ny;
        m_HasPrevMouse = true;
        const bool leftDown = input->IsMouseButtonDown(static_cast<Input::MouseCode>(0));
        const bool pressed = leftDown && !m_PrevMouseLeftDown;
        const bool released = !leftDown && m_PrevMouseLeftDown;
        m_PrevMouseLeftDown = leftDown;
        if (moved || pressed || released)
            JsForwardPointerOrWheel(m_SessionId, moved, pressed, released, 0, nx, ny, 0.0f);
    }

    Editor::EditorHostServices m_Host{};
    std::shared_ptr<bool> m_Alive;
    ScopedSubscription m_StopMenuItem;
    uint64_t m_RenderGraphTick = 0;
    int m_SessionId = 0;
    bool m_Attached = false;
    bool m_ExternalViewportActive = false;
    float m_ResolutionScale = 1.0f;
    uint32_t m_LastViewportW = 0;
    uint32_t m_LastViewportH = 0;
    Rendering::IDevice* m_TextureDevice = nullptr;
    Rendering::TextureHandle m_OutputTexture{};
    uint32_t m_OutputWidth = 0;
    uint32_t m_OutputHeight = 0;
    ECS::EntityHandle m_RootEntity{};
    ECS::EntityHandle m_ManuallyStoppedRoot{};
    std::filesystem::path m_LastEntry;
    std::string m_FailedAutoStartKey;
    std::string m_LastReportedError;
    bool m_HasPrevMouse = false;
    float m_PrevMouseNx = 0.5f;
    float m_PrevMouseNy = 0.5f;
    bool m_PrevMouseLeftDown = false;
};

struct ThreeJsWebStaticRegistrar
{
    ThreeJsWebStaticRegistrar()
    {
        static ThreeJsWebEnginePlugin enginePlugin;
        static ThreeJsWebEditorPlugin editorPlugin;
        Plugins::EnginePluginRegistry::Get().RegisterPlugin(enginePlugin);
        Editor::EditorPluginRegistry::Get().RegisterPlugin(editorPlugin);
    }
};

ThreeJsWebStaticRegistrar s_ThreeJsWebStaticRegistrar;

} // namespace
} // namespace GameEngine::ThreeJsRuntime

#endif // defined(__EMSCRIPTEN__)
