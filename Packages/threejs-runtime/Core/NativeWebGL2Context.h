#pragma once

#include "JsEngineApi.h"

#include <cstdint>
#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

namespace GameEngine::ThreeJsRuntime
{

class QuickJsRuntime;

/// Real hardware WebGL2RenderingContext backed by OpenGL 4.1 Core offscreen FBOs
/// (CGL on macOS; surfaceless EGL or hidden-window GLFW on Linux; hidden-window GLFW on Windows).
/// Exposes WebGL2 bindings onto `globalThis.__luciaCreateWebGL2Context` so unmodified
/// `THREE.WebGLRenderer`, Three.js's PBR ShaderLib, `onBeforeCompile`, PMREM, ShadowMap,
/// `SkinnedMesh`, `MorphTargets` (`DataArrayTexture` / `texImage3D`), and third-party
/// Three.js bundles execute natively on desktop GPU hardware.
class NativeWebGL2Context
{
public:
    NativeWebGL2Context() = default;
    ~NativeWebGL2Context();

    NativeWebGL2Context(const NativeWebGL2Context&) = delete;
    NativeWebGL2Context& operator=(const NativeWebGL2Context&) = delete;

    bool Install(QuickJsRuntime& runtime, std::string& outError);
    void Shutdown();

    bool IsActive() const { return m_HasContextCreated; }
    uint32_t Width() const { return m_Width; }
    uint32_t Height() const { return m_Height; }

    /// If new draws have targeted the default framebuffer since the last consume,
    /// reads back RGBA8 pixels (OpenGL bottom-up rows) into `outRgba` and clears the dirty flag.
    bool ConsumeDirtyFrame(std::vector<uint8_t>& outRgba, uint32_t& outWidth, uint32_t& outHeight);

    /// Translates GLSL ES 3.00 / ES 1.00 shaders into desktop OpenGL 4.10 Core GLSL.
    static std::string TranslateWebGLShaderToGl410(std::string_view source, bool isVertex);

private:
    bool EnsureGlContext(uint32_t width, uint32_t height, std::string& outError);
    bool ResizeDefaultFboIfNeeded(uint32_t width, uint32_t height);
    void MakeCurrent() const;
    void SyncCanvasDimensionsFromJs();
    void MarkDirtyIfDefaultDrawFbo();

    static NativeWebGL2Context* FromJsContext(JSContext* ctx);
    static JSValue JsCreateWebGL2Context(JSContext* ctx, JSValueConst thisVal, int argc, JSValueConst* argv);

    // Core WebGL2 method bindings (registered on context object via C functions)
    struct GlState;
    GlState* m_Gl = nullptr;

    QuickJsRuntime* m_Runtime = nullptr;
    JSContext* m_Context = nullptr;
    JSValue m_CanvasObj = JS_UNDEFINED;
    JSValue m_JsCtxObj = JS_UNDEFINED;

    bool m_HasContextCreated = false;
    bool m_FrameDirty = false;
    uint32_t m_Width = 1280;
    uint32_t m_Height = 720;

    bool m_UnpackFlipY = false;
    bool m_UnpackPremultiplyAlpha = false;
    uint32_t m_UnpackAlignment = 4;
    uint32_t m_BoundDrawFbo = 0;
    uint32_t m_BoundReadFbo = 0;
    uint32_t m_CurrentProgram = 0;
    uint32_t m_ActiveTextureUnit = 0;
};

} // namespace GameEngine::ThreeJsRuntime
