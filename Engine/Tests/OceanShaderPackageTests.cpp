#include <gtest/gtest.h>

#include "../Modules/Rendering/Source/Materials/Shader/SpirvInstructions.h"
#include "Rendering/Core/Device.h" // ShaderSourceKind
#include "Rendering/ShaderCache/ShaderPackageIO.h"

#include <cstdint>
#include <span>
#include <string>
#include <string_view>

using namespace GameEngine::Rendering;

// The ocean loads every program by name from a cooked package first; a program
// with no package can only compile from source, which no shipped runtime does.
TEST(OceanShaderPackages, EveryRequestedOceanProgramIsCooked)
{
    const char* programs[] = {"ocean_shadow_sim",          "ocean_spline_raster_depth", "ocean_spline_raster_flow",
                              "ocean_spline_raster_clip",  "ocean_spline_raster_albedo", "ocean_spray_sim",
                              "ocean_spray_cull",          "ocean_spray_draw"};
    for (const char* program : programs)
    {
        ShaderPackage package{};
        std::string error;
        EXPECT_TRUE(LoadShaderPkg(std::string("Shaders/") + program + ".shaderpkg", ShaderSourceKind::SpirV,
                                  package, &error))
            << program << ": " << error;
        EXPECT_FALSE(package.stageBytes.empty()) << program;
    }
}

namespace
{
// The test packages retain function names. OpLoopMerge identifies the block
// where lanes rejoin. Count top-level loops and the normal taps after them.
struct OceanIntersectionLoops
{
    uint32_t Intersection = 0;
    uint32_t Height = 0;
    uint32_t Merge = 0;
    uint32_t SeparateLoops = 0;
    uint32_t NormalTaps = 0;
    bool InIntersection = false;

    bool operator()(uint32_t opcode, std::span<const uint32_t> operands)
    {
        constexpr uint32_t kOpLoopMerge = 246;
        if (opcode == Spirv::kOpName && operands.size() >= 2)
        {
            const auto text = operands.subspan(1);
            const std::string_view name(reinterpret_cast<const char*>(text.data()), text.size_bytes());
            if (name.starts_with("PtIntersectOceanWater("))
                Intersection = operands[0];
            if (name.starts_with("PtWaterHeight("))
                Height = operands[0];
        }
        if (opcode == Spirv::kOpFunction && operands.size() >= 2)
            InIntersection = operands[1] == Intersection;
        if (!InIntersection)
            return true;
        if (opcode == kOpLoopMerge && !operands.empty() && Merge == 0)
        {
            Merge = operands[0];
            ++SeparateLoops;
        }
        if (opcode == Spirv::kOpLabel && !operands.empty() && operands[0] == Merge)
            Merge = 0;
        if (opcode == Spirv::kOpFunctionCall && operands.size() >= 3 && operands[2] == Height &&
            Merge == 0 && SeparateLoops == 2)
            ++NormalTaps;
        return opcode != Spirv::kOpFunctionEnd;
    }
};
} // namespace

TEST(OceanShaderPackages, PathTraceRaysRejoinBeforeRefiningAndSamplingTheNormal)
{
    for (const char* program : {"path_trace", "path_trace_wf_raygen", "path_trace_wf_raygen_direct_opaque",
                                "path_trace_wf_delta", "path_trace_wf_diffuse", "path_trace_wf_diffuse_opaque",
                                "path_trace_wf_glossy", "path_trace_wf_glossy_opaque"})
    {
        SCOPED_TRACE(program);
        ShaderPackage package{};
        std::string error;
        ASSERT_TRUE(LoadShaderPkg(std::string("Shaders/") + program + ".shaderpkg", ShaderSourceKind::SpirV,
                                  package, &error)) << error;
        const auto stage = package.stageBytes.find("cs");
        ASSERT_NE(stage, package.stageBytes.end());
        const auto words = ReadSpirvWords(stage->second);
        ASSERT_TRUE(words);
        OceanIntersectionLoops loops;
        ASSERT_TRUE(ForEachSpirvInstruction(*words, loops));
        ASSERT_NE(loops.Intersection, 0u) << "Missing PtIntersectOceanWater in the test package";
        ASSERT_NE(loops.Height, 0u) << "Missing PtWaterHeight in the test package";
        EXPECT_EQ(loops.SeparateLoops, 2u);
        EXPECT_EQ(loops.NormalTaps, 4u);
    }
}
