#include "Engine/Hosting/HostCubeCaptures.h"

#include "Engine/Rendering/CubeFaceCapture.h"
#include "Engine/Rendering/RenderServices.h"
#include "Logger/Logger.h"

#include <algorithm>
#include <cassert>
#include <string>

namespace GameEngine
{
namespace RG = Rendering::RenderGraph;
using Engine::Renderer::CubeFaceCapture;

HostCubeCaptures::HostCubeCaptures(Engine::Renderer::RenderServices& renderServices,
                                   Engine::Renderer::RenderTargetTextures& targets)
    : m_RenderServices(renderServices), m_Targets(targets)
{
}

HostCubeCaptures::~HostCubeCaptures() = default;

void HostCubeCaptures::Record(const HostCubeCaptureRecord& record)
{
    if (!m_Targets.IsCube(record.Target) || !(record.Near > 0.0f) || !(record.Far > record.Near))
    {
        assert(false && "HostCubeCaptures::Record: a live cube target and 0 < Near < Far");
        Logger::Log::Error("HostViews: a cube capture needs a live cube target and 0 < near < far; it is not drawn");
        return;
    }
    FindOrAdd(record.Target).Pending = record;
}

bool HostCubeCaptures::HasPending() const
{
    return std::any_of(m_Captures.begin(), m_Captures.end(), [](const Capture& c)
                       { return c.Pending.has_value(); });
}

HostCubeCaptures::Capture& HostCubeCaptures::FindOrAdd(Engine::Renderer::RenderTargetTextureHandle target)
{
    const auto found =
        std::find_if(m_Captures.begin(), m_Captures.end(), [target](const Capture& c)
                     { return c.Target == target; });
    if (found != m_Captures.end())
        return *found;
    Capture capture{};
    capture.Target = target;
    capture.Faces = std::make_unique<CubeFaceCapture>(m_RenderServices);
    capture.Faces->EnsureView("HostViews.Cube" + std::to_string(target.Index()));
    capture.LastFrame = m_FrameCount;
    m_Captures.push_back(std::move(capture));
    return m_Captures.back();
}

void HostCubeCaptures::Arm(uint64 worldId)
{
    m_WorldId = worldId;
    for (Capture& capture : m_Captures)
    {
        if (!capture.Pending)
            continue;
        const HostCubeCaptureRecord& record = *capture.Pending;
        Engine::Renderer::CubeFaceCaptureDesc desc{};
        desc.Position = record.Position;
        desc.Ranges = {record.Near, record.Far};
        desc.Layers = record.Layers.value_or(Rendering::RenderLayerMask::All());
        desc.WorldId = worldId;
        capture.Faces->Arm(desc, CubeFaceCapture::kAllFaces);
    }
}

bool HostCubeCaptures::HasFed() const
{
    return std::any_of(m_Captures.begin(), m_Captures.end(),
                       [](const Capture& c)
                       { return c.Pending && c.Faces->IsFed(); });
}

std::span<const RG::RGTexture> HostCubeCaptures::Declare(RG::RGFrame& frame)
{
    m_Written.clear();
    for (Capture& capture : m_Captures)
        if (capture.Pending && capture.Faces->IsFed() && DeclareCapture(frame, capture))
        {
            capture.Pending.reset();
            capture.Faces->Disarm();
            capture.LastFrame = m_FrameCount;
        }
    return m_Written;
}

bool HostCubeCaptures::DeclareCapture(RG::RGFrame& frame, Capture& capture)
{
    const RG::RGTexture cube = m_Targets.Import(capture.Target, frame);
    if (!cube.IsValid())
        return false;
    const uint32 size = m_Targets.Width(capture.Target);
    // The capture's world pass draws in the probe's RGBA16F format.
    const RG::RGResourceDesc& desc = frame.Graph().ResourceDesc(cube.Id);
    if (size == 0 || desc.ArrayLayers != CubeFaceCapture::kFaceCount ||
        desc.Format != static_cast<uint32>(Rendering::TextureFormat::R16G16B16A16_FLOAT))
    {
        Logger::Log::Error("HostViews: a cube capture names a target that is not an RGBA16F cube; it is not drawn");
        capture.Pending.reset();
        return false;
    }
    // The cube keeps a sampling layout after a failed capture, so a later read of it is ordered.
    if (!capture.Faces->DeclareFrame(frame, CubeFaceCapture::kAllFaces))
    {
        frame.MarkOutput(cube, RG::RGImageLayout::ShaderReadOnly);
        return false;
    }
    Engine::Renderer::CubeFaceOptions options{};
    options.Background = capture.Pending->Background;
    for (uint32 face = 0; face < CubeFaceCapture::kFaceCount; ++face)
        if (!capture.Faces->DeclareFace(frame, cube, size, face, options))
        {
            frame.MarkOutput(cube, RG::RGImageLayout::ShaderReadOnly);
            return false;
        }
    m_Targets.MarkWritten(capture.Target, frame, cube);
    m_Written.push_back(cube);
    return true;
}

void HostCubeCaptures::EndFrame()
{
    ++m_FrameCount;
    std::erase_if(m_Captures,
                  [this](const Capture& c)
                  {
                      return !m_Targets.IsAlive(c.Target) ||
                             (!c.Pending && m_FrameCount - c.LastFrame > kRetireFrames);
                  });
}

} // namespace GameEngine
