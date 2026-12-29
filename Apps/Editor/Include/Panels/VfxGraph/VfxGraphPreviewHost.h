#pragma once

#include "Particles/VfxGraph/VfxGraph.h"
#include "Rendering/Core/Device.h"
#include "UI/UIElement.h"

#include <chrono>
#include <cstdint>
#include <string>
#include <vector>

namespace GameEngine
{

class Label;
struct EditorContext;

/// Floating live 3D particle preview panel for VfxGraphPanel, reusing the
/// .node-graph-preview chrome, move/collapse/resize gestures, and orbit feel of
/// MaterialGraphPreviewHost while simulating the authored VFX graph in real time.
class VfxGraphPreviewHost final
{
  public:
    enum class OutputMode : uint8_t
    {
        Billboard,
        Ribbon,
        Mesh
    };

    explicit VfxGraphPreviewHost(UIElement& parent);
    ~VfxGraphPreviewHost();

    void SetContext(const EditorContext* ctx);
    void SetPreviewVisible(bool visible);
    bool IsPreviewVisible() const { return m_Active; }

    void SetGraph(const Particles::VfxGraph& graph, bool compiledOk);
    void ClearPreview();
    void OnParentLayoutReady();
    void Update(float dt);

    /// Renders the current simulated particle state into tightly packed RGBA8 sRGB pixels.
    void RenderFrameToRgba(std::vector<uint8_t>& outRgba, uint32_t width, uint32_t height) const;

    bool HasPreviewGraph() const { return m_HasGraph; }
    size_t ParticleCount() const { return m_Particles.size(); }
    OutputMode ActiveOutputMode() const { return m_OutputMode; }
    float OrbitYaw() const { return m_OrbitYaw; }
    float OrbitPitch() const { return m_OrbitPitch; }
    bool IsCollapsed() const { return m_Collapsed; }
    bool IsPaused() const { return m_Paused; }

  private:
    enum class ResizeAnchor : uint8_t
    {
        None,
        Left,
        Right,
        Bottom
    };

    struct SimParticle
    {
        Mathematics::Vector3 Pos{};
        Mathematics::Vector3 PrevPos{};
        Mathematics::Vector3 Vel{};
        ColorLinear Color{1.0f, 1.0f, 1.0f, 1.0f};
        float Age = 0.0f;
        float Lifetime = 1.5f;
        float Size = 0.25f;
        float Rotation = 0.0f;
        float Seed = 0.0f;
        float SubUvFrame = 0.0f;
    };

    struct CompiledPreviewParams
    {
        bool HasSpawnRate = false;
        float SpawnRate = 48.0f;
        bool HasSpawnBurst = false;
        float BurstCount = 0.0f;
        float BurstDelay = 0.0f;
        bool HasSpawnPeriodic = false;
        float PeriodicCount = 0.0f;
        float PeriodicPeriod = 0.5f;
        bool HasSpawnOnDistance = false;

        bool HasSphere = false;
        Mathematics::Vector3 SphereCenter{0.0f, 0.0f, 0.0f};
        float SphereRadius = 0.5f;
        bool HasBox = false;
        Mathematics::Vector3 BoxCenter{0.0f, 0.0f, 0.0f};
        Mathematics::Vector3 BoxExtents{0.5f, 0.5f, 0.5f};
        bool HasConePos = false;
        Mathematics::Vector3 ConeOrigin{0.0f, 0.0f, 0.0f};
        float ConeRadius = 0.5f;
        float ConeHeight = 1.0f;
        bool HasRing = false;
        Mathematics::Vector3 RingCenter{0.0f, 0.0f, 0.0f};
        float RingRadius = 1.0f;
        float RingThickness = 0.1f;

        bool HasInitVelocity = false;
        Mathematics::Vector3 InitVelDir{0.0f, 1.0f, 0.0f};
        float InitVelSpeed = 3.0f;
        float InitVelSpread = 0.25f;
        bool HasInitVelocityCone = false;
        Mathematics::Vector3 InitVelConeAxis{0.0f, 1.0f, 0.0f};
        float InitVelConeAngle = 0.45f;
        float InitVelConeSpeed = 3.0f;

        float MinLife = 1.0f;
        float MaxLife = 2.5f;
        float MinSize = 0.18f;
        float MaxSize = 0.30f;
        bool HasInitColor = false;
        ColorLinear InitColor{1.0f, 0.85f, 0.4f, 1.0f};
        float MinRot = 0.0f;
        float MaxRot = 0.0f;

        bool HasGravity = false;
        Mathematics::Vector3 Gravity{0.0f, -9.81f, 0.0f};
        bool HasCurlNoise = false;
        float CurlStrength = 0.0f;
        float CurlFreq = 0.75f;
        float CurlScroll = 0.5f;
        float Drag = 0.0f;
        bool HasVortex = false;
        Mathematics::Vector3 VortexAxis{0.0f, 1.0f, 0.0f};
        Mathematics::Vector3 VortexCenter{0.0f, 0.0f, 0.0f};
        float VortexStrength = 0.0f;
        bool HasAttractor = false;
        Mathematics::Vector3 AttractorTarget{0.0f, 1.0f, 0.0f};
        float AttractorStrength = 0.0f;
        float AttractorRadius = 4.0f;
        bool HasWind = false;
        Mathematics::Vector3 WindDir{1.0f, 0.0f, 0.0f};
        float WindStrength = 0.0f;
        float WindGust = 1.0f;
        bool HasTurbulence = false;
        float TurbStrength = 0.0f;
        float TurbFreq = 1.25f;
        int TurbOctaves = 2;

        bool HasColorOverLife = false;
        ColorLinear StartColor{1.0f, 0.6f, 0.2f, 1.0f};
        ColorLinear EndColor{0.8f, 0.1f, 0.05f, 0.0f};
        bool HasSizeOverLife = false;
        float StartSize = 0.35f;
        float EndSize = 0.05f;
        bool HasAlphaOverLife = false;
        float StartAlpha = 1.0f;
        float EndAlpha = 0.0f;
        bool HasVelocityOverLife = false;
        float StartVelScale = 1.0f;
        float EndVelScale = 0.25f;
        bool HasRotationOverLife = false;
        float AngularSpeed = 1.5f;
        bool HasSubUv = false;
        float SubUvColumns = 4.0f;
        float SubUvRows = 4.0f;
        float SubUvSpeed = 1.0f;

        bool HasCollisionPlane = false;
        Mathematics::Vector3 PlanePoint{0.0f, 0.0f, 0.0f};
        Mathematics::Vector3 PlaneNormal{0.0f, 1.0f, 0.0f};
        float PlaneBounce = 0.4f;
        float PlaneFriction = 0.2f;

        OutputMode Output = OutputMode::Billboard;
        float RibbonTailWidth = 0.1f;
    };

    void EnsureUi(UIElement& parent);
    UIElement* Root() const { return m_Root.Get(); }
    bool EnsurePreviewBoundsInitialized();
    void ApplyPreviewBounds(float left, float top, float width, float height);
    void AddMoveHandle(const char* className);
    void SetMoveHint(bool on);
    void AddResizeZone(ResizeAnchor anchor, const char* className);
    void BeginMove(float x, float y);
    void UpdateMove(float x, float y);
    void ToggleCollapsed();
    void ApplyCollapsedState();
    void BeginResize(ResizeAnchor anchor, float x, float y);
    void UpdateResize(float x, float y);

    void ExtractParams(const Particles::VfxGraph& graph);
    void ResetSimulation();
    void StepSimulation(float dt);
    void SpawnOneParticle();
    float NextRand01() noexcept;
    void UploadFrame();
    void ReleaseTexture();

    const EditorContext* m_Context = nullptr;
    UIElement::WeakRef<UIElement> m_Root;
    UIElement* m_Image = nullptr;
    Label* m_Title = nullptr;

    CompiledPreviewParams m_Params{};
    std::vector<SimParticle> m_Particles;
    std::vector<uint8_t> m_RgbaBuffer;
    OutputMode m_OutputMode = OutputMode::Billboard;
    bool m_HasGraph = false;
    bool m_CompiledOk = false;
    bool m_Active = true;
    bool m_Paused = false;
    bool m_BurstFired = false;
    float m_ElapsedTime = 0.0f;
    float m_SpawnAccum = 0.0f;
    float m_PeriodicTimer = 0.0f;
    float m_UploadAccum = 0.0f;
    bool m_FrameDirty = true;
    uint32_t m_RngState = 0x51F2A7C9u;

    std::string m_ExternalTextureName;
    Rendering::TextureHandle m_Texture{};

    bool m_IsDragging = false;
    bool m_DidDrag = false;
    float m_LastDragX = 0.0f;
    float m_LastDragY = 0.0f;
    float m_OrbitYaw = 0.55f;
    float m_OrbitPitch = 0.30f;

    bool m_IsMovingPreview = false;
    bool m_IsResizingPreview = false;
    bool m_MoveDidDrag = false;
    bool m_Collapsed = false;
    bool m_HasPreviewBounds = false;
    bool m_UserPlacedPreview = false;
    ResizeAnchor m_ResizeAnchor = ResizeAnchor::None;
    float m_PreviewLeft = 0.0f;
    float m_PreviewTop = 0.0f;
    float m_PreviewSize = 0.0f;
    float m_PreferredPreviewLeft = 0.0f;
    float m_PreferredPreviewTop = 0.0f;
    float m_PreferredPreviewSize = 0.0f;
    float m_LastParentWidth = 0.0f;
    float m_LastParentHeight = 0.0f;
    float m_GestureStartX = 0.0f;
    float m_GestureStartY = 0.0f;
    float m_GestureStartLeft = 0.0f;
    float m_GestureStartTop = 0.0f;
    float m_GestureStartWidth = 0.0f;
    float m_GestureStartHeight = 0.0f;
    std::chrono::steady_clock::time_point m_MoveHandleLastClickTime{};
};

} // namespace GameEngine
