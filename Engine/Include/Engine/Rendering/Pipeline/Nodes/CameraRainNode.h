// Adapted from SardineFish/raindrop-fx (MIT License, Copyright (c) 2021 SardineFish).
#pragma once

#include "Engine/Rendering/Pipeline/RenderPipelineNodes.h"
#include "Engine/Rendering/RaindropFxSimulator.h"
#include "Mathematics/Vector2.h"
#include "Mathematics/Vector3.h"
#include "Mathematics/WorldPosition.h"
#include "Rendering/Core/Handle.h"
#include "Rendering/Core/Pipeline/PipelineIdentifiers.h"
#include "Rendering/Core/Pipeline/PipelineTypes.h"
#include "Types/FlatMap.h"

#include <cstdint>
#include <string>
#include <vector>

namespace GameEngine::Engine::Renderer::Pipeline::Nodes
{

// Simulates colliding, merging, motion- and rotation-adapted lens raindrops into a
// half-resolution additive metaball field, updates a lens-locked wipe mask, then
// composites crisp raindrop-fx refraction with out-of-focus front-element bokeh.
class CameraRainNode final : public IRenderPipelineNode
{
public:
    const char* GetTypeName() const override { return "CameraRain"; }

    bool Initialize(std::string nodeId, std::string nodeJson, std::string* outError) override;
    void RequestPipelinesAhead(const ViewPipelinesAhead& ahead) override;
    void Declare(RenderPipelineInstance& instance, const PipelineDeclareContext& ctx) override;
    void DeclareForView(ViewDeclare& d) override;

private:
    struct ViewState
    {
        RaindropFxSimulator Sim;
        Mathematics::WorldPosition PrevEye{};
        Mathematics::Vector3 PrevForward{0.0f, 0.0f, 1.0f};
        Mathematics::Vector3 PrevRight{1.0f, 0.0f, 0.0f};
        Mathematics::Vector3 PrevUp{0.0f, 1.0f, 0.0f};
        Mathematics::Vector3 PrevVelWS{0.0f, 0.0f, 0.0f};
        Mathematics::Vector2 PrevAngVel{0.0f, 0.0f};
        bool HasPrevCamera = false;
        bool HasPrevVel = false;
        bool Seeded = false;
        std::string WipeTextureName;
        uint32_t WipeWidth = 0u;
        uint32_t WipeHeight = 0u;
        bool WipeInitialized = false;
        std::vector<GpuLensRaindrop> PackedDrops;
    };

    bool EnsurePipelines(Rendering::IDevice& device);

    std::string m_Id = "CameraRain";
    std::string m_InputRef = "LDRSmaa";
    std::string m_OutputRef = "LDRAfterCameraRain";
    float m_Refraction = 2.0f;
    float m_DeltaTimeSeconds = 1.0f / 60.0f;

    Rendering::IDevice* m_PipelineDevice = nullptr;
    Rendering::GraphicsPipelineId m_FieldPipelineId{};
    Rendering::GraphicsPipelineId m_WipePipelineId{};
    Rendering::GraphicsPipelineId m_CompositePipelineId{};
    Rendering::DescriptorSetLayoutDesc m_FieldSet0Layout{};
    Rendering::DescriptorSetDesc m_FieldSet0Desc{};
    Rendering::DescriptorSetLayoutDesc m_WipeSet0Layout{};
    Rendering::DescriptorSetDesc m_WipeSet0Desc{};
    Rendering::DescriptorSetLayoutDesc m_CompositeSet0Layout{};
    Rendering::DescriptorSetDesc m_CompositeSet0Desc{};
    bool m_PipelinesAttempted = false;
    bool m_PipelinesReady = false;

    FlatMap<uint32_t, ViewState> m_Views;
};

} // namespace GameEngine::Engine::Renderer::Pipeline::Nodes
