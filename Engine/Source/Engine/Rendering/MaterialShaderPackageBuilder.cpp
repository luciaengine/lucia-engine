#include "Engine/Rendering/MaterialShaderPackageBuilder.h"

#include "Engine/Rendering/ShaderGraphMaterial.h"

#include <utility>

namespace GameEngine::Engine::Renderer
{
MaterialShaderPackageBuilder::MaterialShaderPackageBuilder(
    MaterialDocument document, std::filesystem::path materialPath,
    std::string debugName, Rendering::MaterialBuildContext& context)
    : m_Document(std::move(document)), m_MaterialPath(std::move(materialPath)),
      m_DebugName(std::move(debugName)), m_Context(context)
{
    m_Prepared = PrepareMaterialDocumentForShaderPackage(
        m_Document, m_MaterialPath, context, m_Errors, &m_GraphSourcePath, &m_GraphDependencies);
}

Rendering::MaterialBuildResult MaterialShaderPackageBuilder::Build(
    Rendering::ShaderSourceKind kind, Rendering::MaterialKeyword pipelineKeywords,
    Rendering::VertexAttributeFlags meshVertexFlags,
    const Rendering::ShaderCompileTarget& target) const
{
    Rendering::MaterialBuildResult result;
    if (!m_Prepared)
        result.errors = m_Errors;
    else
        result = Rendering::BuildMaterialToShaderPackage(
            m_Document, m_MaterialPath, m_DebugName, m_Context, kind,
            pipelineKeywords, meshVertexFlags, target);
    for (const auto& path : m_GraphDependencies)
        result.includeClosurePaths.push_back(path.generic_string());
    return result;
}

bool MaterialShaderPackageBuilder::ComputeProgramKey(Rendering::MaterialKeyword pipelineKeywords,
                                                     Rendering::VertexAttributeFlags meshVertexFlags,
                                                     std::span<const std::string_view> droppedDefines,
                                                     std::string& outKey, std::vector<std::string>& errors) const
{
    if (!m_Prepared)
    {
        errors.insert(errors.end(), m_Errors.begin(), m_Errors.end());
        return false;
    }
    return Rendering::ComputeMaterialProgramKey(m_Document, m_MaterialPath, m_Context, pipelineKeywords,
                                                meshVertexFlags, droppedDefines, outKey, errors);
}
} // namespace GameEngine::Engine::Renderer
