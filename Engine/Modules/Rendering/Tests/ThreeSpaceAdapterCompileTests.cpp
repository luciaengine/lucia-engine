// A page vertex program and its varyings compile through the real compose and shaderc path in the
// variants a mesh material draws with: the color pass, the depth and mask heads, the motion pass and the
// compatibility profile. The surface reads every three.js name of three_space.glsl and samples a
// declared texture with a bias and with explicit gradients.

#include <gtest/gtest.h>

#include "Rendering/Geometry/VertexAttributeFlags.h"
#include "Rendering/Materials/MaterialBuildService.h"
#include "Rendering/Materials/MaterialDocument.h"
#include "Rendering/Materials/Shader/ShaderProfileDefines.h"
#include "Rendering/Materials/Shader/ShaderVariantKey.h"
#include "Rendering/ShaderCache/ShaderPackageIO.h"
#include "TestTempDir.h"
#include "TestUtils.h"

#include <filesystem>
#include <fstream>
#include <string>

using namespace GameEngine;
using namespace GameEngine::Rendering;

namespace
{
namespace fs = std::filesystem;

constexpr const char* kPageVertexProgram = R"glsl(// @threeVaryings
#include "Includes/three_space.glsl"

vec4 ThreeVertexMain(InstanceData inst)
{
    mat4 modelView = GE_ThreeViewMatrix * GE_ThreeModelMatrix;
    vec3 normalView = GE_ThreeCameraNormalMatrix * (GE_ThreeModelNormalMatrix * GE_ThreeNormal);
    GE_ThreeVarying0 = vec4(normalView, GE_ThreeIsOrthographic ? 1.0 : 0.0);
    GE_ThreeVarying1 = GE_ThreeModelMatrixInverse * vec4(GE_ThreeCameraPosition, 1.0);
    GE_ThreeVarying2 = GE_ThreeTangent;
    GE_ThreeVarying3 = GE_ThreeProjectionMatrixInverse * vec4(0.0, 0.0, 0.0, 1.0);
    GE_ThreeVarying4 = GE_ThreeCameraWorldMatrix * vec4(0.0, 0.0, 0.0, 1.0);
    GE_ThreeVarying5 = vec4(GE_ThreeCameraNear, GE_ThreeCameraFar, Props.waveHeight, 0.0);
    return GE_ThreeProjectionMatrix * modelView * vec4(GE_ThreePosition, 1.0);
}
)glsl";

constexpr const char* kPageSurface = R"glsl(// @property float waveHeight default=0.5
// @texture pattern
#include "Includes/three_space.glsl"

SurfaceOutput EvaluateSurface(SurfaceInput sIn)
{
    SurfaceOutput o = DefaultSurfaceOutput();
    vec2 uv = GE_ThreeFragCoord.xy * ge_screenSize.zw;
    vec4 biased = texture(GE_USER_TEXTURE(pattern), uv, 1.5);
    vec4 graded = textureGrad(GE_USER_TEXTURE(pattern), uv, vec2(0.01, 0.0), vec2(0.0, 0.01));
    vec4 sum = GE_ThreeVarying0 + GE_ThreeVarying1 + GE_ThreeVarying2 + GE_ThreeVarying3 + GE_ThreeVarying4 +
               GE_ThreeVarying5;
    o.baseColor = biased.rgb * graded.rgb + sum.rgb + GE_ThreeCameraPosition * Props.waveHeight;
    o.opacity = biased.a;
    return o;
}
)glsl";

void WriteFile(const fs::path& path, const char* text)
{
    fs::create_directories(path.parent_path());
    std::ofstream(path, std::ios::binary | std::ios::trunc) << text;
}

MaterialBuildResult BuildPageMaterial(const fs::path& root, MaterialAlphaMode alphaMode, MaterialKeyword keywords)
{
    MaterialDocument doc{};
    doc.materialName = "ThreeSpaceAdapterProbe";
    doc.lightingModel = "Unlit";
    doc.surfaceShader = "Surfaces/page.glsl";
    doc.vertexModifier = "Modifiers/page.glsl";
    doc.alphaMode = alphaMode;
    MaterialBuildContext context{};
    context.AdapterShaderDir = GameEngine::Rendering::Tests::GetAdapterShaderDir();
    context.IncludeDirs = {context.AdapterShaderDir};
    context.CacheRoot = root / "Cache";
    const auto vertexFlags =
        VertexAttributeFlags::StandardMeshWithTangent | VertexAttributeFlags::HasUV2 | VertexAttributeFlags::HasUV7;
    return BuildMaterialToShaderPackage(doc, root / "Page.material", "ThreeSpaceAdapterProbe", context,
                                        ShaderSourceKind::SpirV, keywords, vertexFlags);
}

void ExpectBuilt(const MaterialBuildResult& result, const char* variant)
{
    for (const auto& error : result.errors)
    {
        if (error.find("shaderc is not available") != std::string::npos)
            GTEST_SKIP() << "shaderc not built into this target";
        ADD_FAILURE() << variant << ": " << error;
    }
    EXPECT_TRUE(result.success) << variant;
}
} // namespace

TEST(ThreeSpaceAdapterCompile, APageVertexProgramAndItsVaryingsCompileInEveryVariantAMeshDrawsWith)
{
    const TestUtils::ScopedTempDir root{TestUtils::MakeUniqueTempDirectory("ge_three_space_compile")};
    WriteFile(root.Path() / "Modifiers" / "page.glsl", kPageVertexProgram);
    WriteFile(root.Path() / "Surfaces" / "page.glsl", kPageSurface);

    const bool originalProfile = IsCompatShaderProfile();
    for (const bool compat : {false, true})
    {
        SetCompatShaderProfile(compat);
        const MaterialKeyword base = compat ? MaterialKeyword::None : MaterialKeyword::Instanced;
        ExpectBuilt(BuildPageMaterial(root.Path(), MaterialAlphaMode::Opaque, base), "color");
        ExpectBuilt(BuildPageMaterial(root.Path(), MaterialAlphaMode::Mask, base | MaterialKeyword::DepthOnlyFragment),
                    "mask depth");
        ExpectBuilt(BuildPageMaterial(root.Path(), MaterialAlphaMode::Opaque,
                                      base | MaterialKeyword::DirectionalCascade | MaterialKeyword::DepthOnlyFragment),
                    "cascade depth");
        if (!compat)
            ExpectBuilt(BuildPageMaterial(root.Path(), MaterialAlphaMode::Opaque, base | MaterialKeyword::MotionVectors),
                        "motion");
    }
    SetCompatShaderProfile(originalProfile);
}
