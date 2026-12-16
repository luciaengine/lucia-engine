#pragma once

// Adapted from felixpy/tailfin (MIT License, Copyright (c) 2026 Felix Yang).

#include "Engine/Rendering/Pipeline/RenderPipelineNodes.h"
#include "Mathematics/Vector3.h"
#include "Rendering/Sky/ProgressiveSkyRefine.h"
#include "Types/FlatMap.h"

#include <cstdint>
#include <string>

namespace GameEngine::Engine::Renderer::Pipeline::Nodes
{

// Resolves the volumetric-clouds settings, Tailfin sky/cloud lighting palette,
// cascade snap centers, and wind advection into the CloudParams UBO each frame.
class VolumetricCloudsParamsUploadNode final : public IRenderPipelineNode
{
  public:
    const char* GetTypeName() const override { return "VolumetricCloudsParamsUpload"; }
    bool Initialize(std::string nodeId, std::string nodeJson, std::string* outError) override;
    void DeclareForView(ViewDeclare& d) override;

  private:
    struct ViewTemporalState
    {
        uint32_t FrameIndex = 0u;
        Mathematics::Vector3 LastForward{0.0f, 0.0f, 1.0f};
        bool HasLastForward = false;
        double LastCamX = 0.0;
        double LastCamY = 0.0;
        double LastCamZ = 0.0;
        bool HasLastCamPos = false;
        float LastWindX = 0.0f;
        float LastWindZ = 0.0f;
        bool HasLastWind = false;
    };

    std::string m_Id;
    std::string m_Json;
    std::string m_BufferRef = "CloudParams";
    FlatMap<uint32_t, Rendering::ProgressiveSkyRefineState> m_ViewRefine;
    FlatMap<uint32_t, ViewTemporalState> m_ViewTemporal;
};

} // namespace GameEngine::Engine::Renderer::Pipeline::Nodes
