#include "SceneView/SceneViewOverlayShared.h"

#include "Logger/Logger.h"
#include "Rendering/Common/Utils.h"
#include "Rendering/Core/Device.h"
#include "Rendering/ShaderCache/ShaderPackageIO.h"

namespace GameEngine
{

bool LoadEditorLinesShaderBytes(Rendering::ShaderSourceKind kind,
                                std::vector<uint8_t>& outVs,
                                std::vector<uint8_t>& outFs)
{
    static std::vector<uint8_t> sVs;
    static std::vector<uint8_t> sFs;
    static bool sTried = false;
    static bool sLoggedFailure = false;

    if (!sTried)
    {
        sTried = true;

        GameEngine::Rendering::ShaderPackage pkg{};
        std::string err;
        if (GameEngine::Rendering::LoadShaderPkg("Shaders/editor_lines.shaderpkg", kind, pkg, &err))
        {
            auto itVs = pkg.stageBytes.find("vs");
            auto itFs = pkg.stageBytes.find("fs");
            if (itVs != pkg.stageBytes.end())
                sVs = std::move(itVs->second);
            if (itFs != pkg.stageBytes.end())
                sFs = std::move(itFs->second);
        }
        else
        {
            if (!sLoggedFailure)
            {
                sLoggedFailure = true;
                Logger::Log::Error("SceneView: failed to load shaderpkg 'Shaders/editor_lines.shaderpkg': {}", err);
            }
        }

        // Fallback: try loose SPIR-V (dev convenience; may not be staged in packaged builds).
        if (sVs.empty())
            sVs = GameEngine::Rendering::Utils::LoadShaderFile("Shaders/lines.vert.spv");
        if (sFs.empty())
            sFs = GameEngine::Rendering::Utils::LoadShaderFile("Shaders/lines.frag.spv");
    }

    outVs = sVs;
    outFs = sFs;
    return !outVs.empty() && !outFs.empty();
}

// Loads the fullscreen copy shader used by the Scene View gizmo composite pass.
// The gizmo overlay renders into a dedicated SceneView.GizmoColor target; this
// shader samples it and the composite pipeline alpha-blends the result onto the
// tonemapped SceneView.Color.
bool LoadGizmoCompositeShaderBytes(std::vector<uint8_t>& outVs, std::vector<uint8_t>& outFs)
{
    static std::vector<uint8_t> sVs;
    static std::vector<uint8_t> sFs;
    static bool sTried = false;

    if (!sTried)
    {
        sTried = true;
        sVs = GameEngine::Rendering::Utils::LoadShaderFile("Shaders/fullscreen_noinput.vert.spv");
        sFs = GameEngine::Rendering::Utils::LoadShaderFile("Shaders/copy.frag.spv");
    }

    outVs = sVs;
    outFs = sFs;
    return !outVs.empty() && !outFs.empty();
}

} // namespace GameEngine
