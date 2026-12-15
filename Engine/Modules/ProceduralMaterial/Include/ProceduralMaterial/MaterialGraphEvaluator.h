// Procedural material graph evaluator adapted from Falcon (MIT, Copyright (c) 2026 Tebarem,
// https://github.com/Tebarem/falcon).

#pragma once

#include "JobSystem/WorkStealingThreadPool.h"
#include "ProceduralMaterial/MaterialGraphTypes.h"

namespace GameEngine::ProceduralMaterial
{

struct MaterialEvalOptions
{
    JobSystem::WorkStealingThreadPool* ThreadPool = nullptr;
    uint32 SizeOverride = 0; // 0 uses graph's own Size
};

struct BakedMaterialOutputs
{
    uint32 Size = 0;
    MaterialImageBuffer BaseColor;
    MaterialImageBuffer Normal;
    MaterialImageBuffer Metallic;
    MaterialImageBuffer Roughness;
    MaterialImageBuffer Occlusion;
    MaterialImageBuffer Height;
    MaterialImageBuffer Emissive;
};

bool EvaluateMaterialGraph(const CompiledMaterialGraph& graph, BakedMaterialOutputs& outMaps,
                           const MaterialEvalOptions& options = {});

} // namespace GameEngine::ProceduralMaterial
