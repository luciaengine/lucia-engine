#pragma once

#include "Engine/Rendering/SkyEnvironmentSource.h"
#include "Mathematics/WorldPosition.h"
#include "Rendering/Camera/CameraTypes.h"
#include "Rendering/Core/RenderGraph/RGFrame.h"
#include "Rendering/RenderLayerMask.h"
#include "Types/Color.h"

#include <cstdint>
#include <string>

namespace GameEngine::Rendering
{
struct ViewCullingContext;
}

namespace GameEngine::Engine::Renderer
{
class RenderServices;

/// The point a cube capture draws a world from, and what it draws.
struct CubeFaceCaptureDesc
{
    Mathematics::WorldPosition Position{};
    /// The near plane and the culling range of the six 90-degree faces, in meters.
    Rendering::CameraRanges Ranges{};
    Rendering::RenderLayerMask Layers = Rendering::RenderLayerMask::All();
    uint64_t WorldId = 0;
};

/// How one face draws.
struct CubeFaceOptions
{
    /// The color of the face where it draws no sky and no surface: the world has no sky.
    ColorLinear Background{0.0f, 0.0f, 0.0f, 1.0f};
    /// True: the face shades with a zero environment, so a capture never samples the cube that it bakes.
    bool ExcludeEnvironment = false;
};

/// @brief Draws a world into the six layers of a cube from one point, on world axes (EnvironmentCubeFaces.h): the
/// sky first, then the world through the Forward+ capture pass (AddProbeCaptureWorldPass). One OnDemand view
/// serves every face. Arm requests the faces one frame ahead, so the next frame's extraction and culling feed them;
/// the view's culling strategy culls each armed face into its own slice. Reflection probes and cube render
/// targets use it. Main thread only.
class CubeFaceCapture final
{
  public:
    static constexpr uint32_t kFaceCount = 6;
    static constexpr uint32_t kAllFaces = (1u << kFaceCount) - 1u;

    explicit CubeFaceCapture(RenderServices& services);
    /// Releases the view and its camera.
    ~CubeFaceCapture();
    CubeFaceCapture(const CubeFaceCapture&) = delete;
    CubeFaceCapture& operator=(const CubeFaceCapture&) = delete;

    /// Makes the view once, named `name`; its world pass is "RenderEntities[name#...]". Later calls keep the name.
    void EnsureView(const std::string& name);
    Rendering::ViewId View() const { return m_ViewId; }

    /// Requests the faces of `faceMask` for the next frame, drawn from `desc`. Call after EnsureView.
    void Arm(const CubeFaceCaptureDesc& desc, uint32_t faceMask);
    /// Culls no face until the next Arm.
    void Disarm() { m_ArmedFaces = 0; }
    uint32_t ArmedFaces() const { return m_ArmedFaces; }
    /// True when this frame's extraction fed the view, so DeclareFrame can draw it.
    bool IsFed() const;

    /// The camera of face `face` at the armed point.
    Rendering::CameraData FaceCamera(uint32_t face) const;

    /// The sky behind the faces. A reflection probe turns and exposes it through SetProbeOverrides.
    SkyEnvironmentSource& Sky() { return m_Sky; }
    const SkyEnvironmentSource& Sky() const { return m_Sky; }

    /// The frame's prelude for the faces of `faceMask`: camera, light buffer, batch keys and one scatter slice per
    /// face. Call once per frame, before DeclareFace. False when the scatter is not declared.
    bool DeclareFrame(Rendering::RenderGraph::RGFrame& frame, uint32_t faceMask);
    /// Draws face `face` into mip 0 of layer `face` of `cube`, a `size` square: the sky, then the world. The face
    /// must be in the mask of this frame's DeclareFrame. False when the world pass is not declared; arm it again.
    bool DeclareFace(Rendering::RenderGraph::RGFrame& frame, Rendering::RenderGraph::RGTexture cube, uint32_t size,
                     uint32_t face, const CubeFaceOptions& options);

  private:
    class FaceCulling;
    friend class FaceCulling;

    void ScheduleFaceCulling(const Rendering::ViewCullingContext& context) const;

    RenderServices* m_Services = nullptr;
    SkyEnvironmentSource m_Sky;
    CubeFaceCaptureDesc m_Desc{};
    std::string m_Name;
    Rendering::CameraId m_CameraId = 0;
    Rendering::ViewId m_ViewId = 0;
    uint32_t m_ArmedFaces = 0;
};

} // namespace GameEngine::Engine::Renderer
