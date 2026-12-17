#pragma once

#include "JsEngineApi.h"
#include "NativeWebGLRenderer.h"

#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

namespace GameEngine::ThreeJsRuntime
{

class QuickJsRuntime;
class ThreeJsSceneMirror;

struct EditCameraOverride
{
    bool Enabled = false;
    bool Orthographic = false;
    float ViewMatrix[16] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
    float ProjectionMatrix[16] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
    float CameraPosition[4] = {0, 0, 0, 1};
};

struct AppCameraSnapshot
{
    bool Valid = false;
    float Position[3] = {0.0f, 0.0f, 0.0f};
    float Forward[3] = {0.0f, 0.0f, -1.0f};
    float FovYDeg = 45.0f;
    float NearClip = 0.11f;
    float FarClip = 1900.0f;
};

/// Exposes NativeWebGLRenderer to QuickJS as globalThis.__LuciaNativeWebGLRenderer.
class NativeWebGLBridge
{
public:
    NativeWebGLBridge() = default;
    ~NativeWebGLBridge();

    NativeWebGLBridge(const NativeWebGLBridge&) = delete;
    NativeWebGLBridge& operator=(const NativeWebGLBridge&) = delete;

    bool Install(QuickJsRuntime& runtime, NativeWebGLRenderer& renderer, ThreeJsSceneMirror* sceneMirror,
                 std::string& outError);
    void Shutdown();

    void SetEditCameraOverride(const EditCameraOverride& cameraOverride);
    void ClearEditCameraOverride();
    bool HasEditCameraOverride() const { return m_EditCamera.Enabled; }
    bool HasInitialAppCamera() const { return m_InitialAppCamera.Valid; }
    const AppCameraSnapshot& InitialAppCamera() const { return m_InitialAppCamera; }

private:
    static NativeWebGLBridge* FromContext(JSContext* ctx);

    static JSValue JsSetSize(JSContext* ctx, JSValueConst thisVal, int argc, JSValueConst* argv);
    static JSValue JsCreateTexture(JSContext* ctx, JSValueConst thisVal, int argc, JSValueConst* argv);
    static JSValue JsConfigureTexture(JSContext* ctx, JSValueConst thisVal, int argc, JSValueConst* argv);
    static JSValue JsUploadTexture(JSContext* ctx, JSValueConst thisVal, int argc, JSValueConst* argv);
    static JSValue JsCreateRenderTarget(JSContext* ctx, JSValueConst thisVal, int argc, JSValueConst* argv);
    static JSValue JsResizeRenderTarget(JSContext* ctx, JSValueConst thisVal, int argc, JSValueConst* argv);
    static JSValue JsCreateGeometry(JSContext* ctx, JSValueConst thisVal, int argc, JSValueConst* argv);
    static JSValue JsCreateSharedBuf(JSContext* ctx, JSValueConst thisVal, int argc, JSValueConst* argv);
    static JSValue JsUploadSharedBuf(JSContext* ctx, JSValueConst thisVal, int argc, JSValueConst* argv);
    static JSValue JsSetGeometryAttr(JSContext* ctx, JSValueConst thisVal, int argc, JSValueConst* argv);
    static JSValue JsSetGeometryInterleavedAttr(JSContext* ctx, JSValueConst thisVal, int argc, JSValueConst* argv);
    static JSValue JsSetGeometryIndex(JSContext* ctx, JSValueConst thisVal, int argc, JSValueConst* argv);
    static JSValue JsCompileProgram(JSContext* ctx, JSValueConst thisVal, int argc, JSValueConst* argv);
    static JSValue JsGetProgramSamplers(JSContext* ctx, JSValueConst thisVal, int argc, JSValueConst* argv);
    static JSValue JsSubmitPass(JSContext* ctx, JSValueConst thisVal, int argc, JSValueConst* argv);
    static JSValue JsRegisterMirrorGeometry(JSContext* ctx, JSValueConst thisVal, int argc, JSValueConst* argv);
    static JSValue JsPullMirrorEdits(JSContext* ctx, JSValueConst thisVal, int argc, JSValueConst* argv);
    static JSValue JsUsesNativePresentation(JSContext* ctx, JSValueConst thisVal, int argc, JSValueConst* argv);
    static JSValue JsReadAuthoredPose(JSContext* ctx, JSValueConst thisVal, int argc, JSValueConst* argv);
    static JSValue JsSyncSceneMirror(JSContext* ctx, JSValueConst thisVal, int argc, JSValueConst* argv);
    static JSValue JsReportAppCamera(JSContext* ctx, JSValueConst thisVal, int argc, JSValueConst* argv);
    static JSValue JsFillEditCamera(JSContext* ctx, JSValueConst thisVal, int argc, JSValueConst* argv);
    static JSValue JsSetPathTracing(JSContext* ctx, JSValueConst thisVal, int argc, JSValueConst* argv);
    static JSValue JsGetPathTracingStats(JSContext* ctx, JSValueConst thisVal, int argc, JSValueConst* argv);
    static JSValue JsSubmitPathTraceFrame(JSContext* ctx, JSValueConst thisVal, int argc, JSValueConst* argv);

    struct CachedUniformAtom
    {
        JSAtom Atom = JS_ATOM_NULL;
        NativeWebGLRenderer::UniformMemberLayout Layout;
    };

    struct CachedProgramBridgeMeta
    {
        uint32_t UserUboSize = 0;
        std::vector<CachedUniformAtom> Uniforms;
        std::vector<JSAtom> SamplerAtoms;
    };

    const CachedProgramBridgeMeta& GetOrCreateProgramMeta(uint32_t progId);

    QuickJsRuntime* m_Runtime = nullptr;
    JSContext* m_Context = nullptr;
    NativeWebGLRenderer* m_Renderer = nullptr;
    ThreeJsSceneMirror* m_SceneMirror = nullptr;
    EditCameraOverride m_EditCamera{};
    AppCameraSnapshot m_InitialAppCamera{};

    bool m_AtomsInitialized = false;
    JSAtom m_AtomRtId = JS_ATOM_NULL;
    JSAtom m_AtomWidth = JS_ATOM_NULL;
    JSAtom m_AtomHeight = JS_ATOM_NULL;
    JSAtom m_AtomClearColor = JS_ATOM_NULL;
    JSAtom m_AtomClearDepth = JS_ATOM_NULL;
    JSAtom m_AtomClearRgba = JS_ATOM_NULL;
    JSAtom m_AtomDraws = JS_ATOM_NULL;
    JSAtom m_AtomProgramId = JS_ATOM_NULL;
    JSAtom m_AtomGeometryId = JS_ATOM_NULL;
    JSAtom m_AtomDrawCount = JS_ATOM_NULL;
    JSAtom m_AtomFirstVertex = JS_ATOM_NULL;
    JSAtom m_AtomInstanceCount = JS_ATOM_NULL;
    JSAtom m_AtomIndexed = JS_ATOM_NULL;
    JSAtom m_AtomIsPoints = JS_ATOM_NULL;
    JSAtom m_AtomSide = JS_ATOM_NULL;
    JSAtom m_AtomDepthTest = JS_ATOM_NULL;
    JSAtom m_AtomDepthWrite = JS_ATOM_NULL;
    JSAtom m_AtomBlending = JS_ATOM_NULL;
    JSAtom m_AtomModelMatrix = JS_ATOM_NULL;
    JSAtom m_AtomModelViewMatrix = JS_ATOM_NULL;
    JSAtom m_AtomProjectionMatrix = JS_ATOM_NULL;
    JSAtom m_AtomViewMatrix = JS_ATOM_NULL;
    JSAtom m_AtomNormalMatrix = JS_ATOM_NULL;
    JSAtom m_AtomCameraPosition = JS_ATOM_NULL;
    JSAtom m_AtomUniforms = JS_ATOM_NULL;
    JSAtom m_AtomValue = JS_ATOM_NULL;
    JSAtom m_AtomX = JS_ATOM_NULL;
    JSAtom m_AtomY = JS_ATOM_NULL;
    JSAtom m_AtomZ = JS_ATOM_NULL;
    JSAtom m_AtomW = JS_ATOM_NULL;
    JSAtom m_AtomR = JS_ATOM_NULL;
    JSAtom m_AtomG = JS_ATOM_NULL;
    JSAtom m_AtomB = JS_ATOM_NULL;
    JSAtom m_AtomElements = JS_ATOM_NULL;
    JSAtom m_AtomIsVector2 = JS_ATOM_NULL;
    JSAtom m_AtomIsVector3 = JS_ATOM_NULL;
    JSAtom m_AtomIsVector4 = JS_ATOM_NULL;
    JSAtom m_AtomIsQuaternion = JS_ATOM_NULL;
    JSAtom m_AtomIsColor = JS_ATOM_NULL;
    JSAtom m_AtomIsMatrix3 = JS_ATOM_NULL;
    JSAtom m_AtomIsMatrix4 = JS_ATOM_NULL;
    JSAtom m_AtomLuciaGlTexId = JS_ATOM_NULL;
    JSAtom m_AtomTexId = JS_ATOM_NULL;
    JSAtom m_AtomFloats = JS_ATOM_NULL;
    JSAtom m_AtomIsBool = JS_ATOM_NULL;
    JSAtom m_AtomLength = JS_ATOM_NULL;
    JSAtom m_AtomId = JS_ATOM_NULL;
    JSAtom m_AtomParentId = JS_ATOM_NULL;
    JSAtom m_AtomOrder = JS_ATOM_NULL;
    JSAtom m_AtomName = JS_ATOM_NULL;
    JSAtom m_AtomLocalMatrix = JS_ATOM_NULL;
    JSAtom m_AtomWorldMatrix = JS_ATOM_NULL;
    JSAtom m_AtomVisible = JS_ATOM_NULL;
    JSAtom m_AtomPoseBound = JS_ATOM_NULL;
    JSAtom m_AtomBoundsMin = JS_ATOM_NULL;
    JSAtom m_AtomBoundsMax = JS_ATOM_NULL;
    JSAtom m_AtomIsCamera = JS_ATOM_NULL;
    JSAtom m_AtomFovY = JS_ATOM_NULL;
    JSAtom m_AtomNear = JS_ATOM_NULL;
    JSAtom m_AtomFar = JS_ATOM_NULL;
    JSAtom m_AtomOrthoSize = JS_ATOM_NULL;
    JSAtom m_AtomPerspective = JS_ATOM_NULL;
    JSAtom m_AtomOutlineGeoId = JS_ATOM_NULL;
    JSAtom m_AtomHasMaterial = JS_ATOM_NULL;
    JSAtom m_AtomSupportsSharedScene = JS_ATOM_NULL;
    JSAtom m_AtomIsDrawable = JS_ATOM_NULL;
    JSAtom m_AtomMeshCastsShadows = JS_ATOM_NULL;
    JSAtom m_AtomMeshReceivesShadows = JS_ATOM_NULL;
    JSAtom m_AtomBaseColor = JS_ATOM_NULL;
    JSAtom m_AtomRoughness = JS_ATOM_NULL;
    JSAtom m_AtomMetallic = JS_ATOM_NULL;
    JSAtom m_AtomEmissive = JS_ATOM_NULL;
    JSAtom m_AtomEmissiveIntensity = JS_ATOM_NULL;
    JSAtom m_AtomDoubleSided = JS_ATOM_NULL;
    JSAtom m_AtomLightKind = JS_ATOM_NULL;
    JSAtom m_AtomLightColor = JS_ATOM_NULL;
    JSAtom m_AtomLightIntensity = JS_ATOM_NULL;
    JSAtom m_AtomLightRange = JS_ATOM_NULL;
    JSAtom m_AtomLightInnerAngle = JS_ATOM_NULL;
    JSAtom m_AtomLightOuterAngle = JS_ATOM_NULL;
    JSAtom m_AtomLightCastShadow = JS_ATOM_NULL;

    std::unordered_map<uint32_t, CachedProgramBridgeMeta> m_ProgramMetaCache;
};

} // namespace GameEngine::ThreeJsRuntime
