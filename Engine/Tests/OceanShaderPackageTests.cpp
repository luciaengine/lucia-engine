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
    uint32_t GeometryWaveSizes = 0;
    uint32_t Footprint = 0;
    uint32_t FilteredFFT = 0;
    uint32_t MarchStep = 0;
    uint32_t RefineStep = 0;
    uint32_t Function = 0;
    uint32_t Merge = 0;
    uint32_t SeparateLoops = 0;
    uint32_t NormalTaps = 0;
    bool UsesRingBands = false;
    bool FiltersDistantGeometry = false;
    bool FiltersHeight = false;
    bool QueriesFullStack = false;
    bool AdvancesByClearance = false;
    bool RefinesFromBracket = false;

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
            if (name.starts_with("OceanGeometryWaveSizes("))
                GeometryWaveSizes = operands[0];
            if (name.starts_with("PtOceanFootprint("))
                Footprint = operands[0];
            if (name.starts_with("PtOceanBandSum("))
                FilteredFFT = operands[0];
            if (name.starts_with("PtOceanMarchStep("))
                MarchStep = operands[0];
            if (name.starts_with("PtOceanRefineStep("))
                RefineStep = operands[0];
        }
        if (opcode == Spirv::kOpFunction && operands.size() >= 2)
            Function = operands[1];
        if (Function != 0 && Function == Height)
        {
            if (opcode == Spirv::kOpFunctionCall && operands.size() >= 3)
            {
                UsesRingBands |= operands[2] == GeometryWaveSizes;
                FiltersDistantGeometry |= operands[2] == Footprint;
                FiltersHeight |= operands[2] == FilteredFFT;
            }
            QueriesFullStack |= opcode == Spirv::kOpImageQuerySizeLod;
        }
        if (Function == 0 || Function != Intersection)
            return true;
        if (opcode == kOpLoopMerge && !operands.empty() && Merge == 0)
        {
            Merge = operands[0];
            ++SeparateLoops;
        }
        if (opcode == Spirv::kOpLabel && !operands.empty() && operands[0] == Merge)
            Merge = 0;
        if (opcode == Spirv::kOpFunctionCall && operands.size() >= 3 && Merge != 0)
        {
            AdvancesByClearance |= SeparateLoops == 1 && operands[2] == MarchStep;
            RefinesFromBracket |= SeparateLoops == 2 && operands[2] == RefineStep;
        }
        if (opcode == Spirv::kOpFunctionCall && operands.size() >= 3 && operands[2] == Height &&
            Merge == 0 && SeparateLoops == 2)
            ++NormalTaps;
        return true;
    }
};
} // namespace

TEST(OceanShaderPackages, OceanOpticsFollowWaveDataInBothPathTracers)
{
    for (const char* program : {"path_trace", "path_trace_wf_raygen", "path_trace_wf_delta",
                                "path_trace_wf_diffuse", "path_trace_wf_glossy"})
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

        // std140 offsets must match TraceParamsUBO, including the complete wave table.
        uint32_t block = 0, extinction = 0, body = 0, shallow = 0, inscatter = 0;
        uint32_t extinctionOffset = 0, bodyOffset = 0, shallowOffset = 0, inscatterOffset = 0;
        auto inspect = [&](uint32_t opcode, std::span<const uint32_t> operands)
        {
            constexpr uint32_t kOpMemberName = 6;
            constexpr uint32_t kOffset = 35;
            if (opcode == kOpMemberName && operands.size() >= 3)
            {
                const auto text = operands.subspan(2);
                const std::string_view name(reinterpret_cast<const char*>(text.data()), text.size_bytes());
                if (name.starts_with("uOceanExtinction"))
                {
                    block = operands[0];
                    extinction = operands[1];
                }
                if (name.starts_with("uOceanBody"))
                    body = operands[1];
                if (name.starts_with("uOceanShallow"))
                    shallow = operands[1];
                if (name.starts_with("uOceanInscatter"))
                    inscatter = operands[1];
            }
            if (opcode == Spirv::kOpMemberDecorate && operands.size() >= 4 &&
                operands[0] == block && operands[2] == kOffset)
            {
                if (operands[1] == extinction)
                    extinctionOffset = operands[3];
                if (operands[1] == body)
                    bodyOffset = operands[3];
                if (operands[1] == shallow)
                    shallowOffset = operands[3];
                if (operands[1] == inscatter)
                    inscatterOffset = operands[3];
            }
            return true;
        };
        ASSERT_TRUE(ForEachSpirvInstruction(*words, inspect));
        EXPECT_EQ(extinctionOffset, 1120u);
        EXPECT_EQ(bodyOffset, 1136u);
        EXPECT_EQ(shallowOffset, 1152u);
        EXPECT_EQ(inscatterOffset, 1168u);
    }
}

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
        EXPECT_TRUE(loops.UsesRingBands);
        EXPECT_TRUE(loops.FiltersDistantGeometry)
            << "Distant silhouettes must filter the displaced height as well as the normal";
        EXPECT_TRUE(loops.FiltersHeight) << "The height lookup must use the active portion of the spectrum";
        EXPECT_TRUE(loops.QueriesFullStack) << "Inactive slices do not change the coarsest wave band";
        EXPECT_TRUE(loops.AdvancesByClearance) << "Use the sampled distance to skip empty water and air";
        EXPECT_TRUE(loops.RefinesFromBracket) << "Reuse both endpoint heights when narrowing a crossing";
        EXPECT_EQ(loops.SeparateLoops, 2u);
        EXPECT_EQ(loops.NormalTaps, 4u);
    }
}
