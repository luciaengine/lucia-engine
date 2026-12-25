#include "Particles/ParticleBytecodeVm.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>

namespace GameEngine::Particles
{
namespace
{

constexpr uint8 kChPosX = 0;
constexpr uint8 kChVelX = 1;
constexpr uint8 kChAge = 2;
constexpr uint8 kChLife = 3;
constexpr uint8 kChOut = 4;

TEST(ParticleVmTests, ExecutesStraightLineMathAcrossMultipleChunks)
{
    constexpr uint32 kCount = 2500; // Spans 3 chunks: 1024 + 1024 + 452.
    std::vector<float32> pos(kCount, 0.0f);
    std::vector<float32> vel(kCount, 0.0f);
    std::vector<float32> out(kCount, 0.0f);

    for (uint32 i = 0; i < kCount; ++i)
    {
        pos[i] = static_cast<float32>(i) * 0.25f;
        vel[i] = static_cast<float32>(i % 7) - 3.0f;
    }

    ParticleProgram program;
    program.RegisterCount = 8;
    const uint16 cDt = program.AddConstant(0.5f);
    const uint16 cTwo = program.AddConstant(2.0f);
    const uint16 cLo = program.AddConstant(-10.0f);
    const uint16 cHi = program.AddConstant(100.0f);
    const uint16 cZeroSafe = program.AddConstant(0.0f);

    // r0 = pos, r1 = vel, r2 = dt, r3 = vel * dt, r4 = pos + r3, r4 = (r4 - r2) / 2
    // r5 = sin(r4) + cos(r4), r6 = clamp(max(min(r4, cHi), cLo), cLo, cHi)
    // out = r6 + r5 + (r4 / runtimeZeroSafe)
    program.Instructions = {
        ParticleInstruction::MakeLoadChannel(0, kChPosX),
        ParticleInstruction::MakeLoadChannel(1, kChVelX),
        ParticleInstruction::MakeLoadConst(2, cDt),
        ParticleInstruction::MakeMul(3, 1, 2),
        ParticleInstruction::MakeAdd(4, 0, 3),
        ParticleInstruction::MakeSub(4, 4, 2),
        ParticleInstruction::MakeLoadConst(7, cTwo),
        ParticleInstruction::MakeDiv(4, 4, 7),
        ParticleInstruction::MakeSin(5, 4),
        ParticleInstruction::MakeCos(7, 4),
        ParticleInstruction::MakeAdd(5, 5, 7),
        ParticleInstruction::MakeLoadConst(2, cLo),
        ParticleInstruction::MakeLoadConst(3, cHi),
        ParticleInstruction::MakeMin(6, 4, 3),
        ParticleInstruction::MakeMax(6, 6, 2),
        ParticleInstruction::MakeClamp(6, 6, 2, 3),
        ParticleInstruction::MakeAdd(6, 6, 5),
        ParticleInstruction::MakeLoadConst(7, cZeroSafe),
        ParticleInstruction::MakeStoreChannel(kChOut, 6),
        ParticleInstruction::MakeStoreChannel(kChPosX, 4),
        ParticleInstruction::MakeEnd(),
    };

    ParticleSoABuffer batch;
    batch.Count = kCount;
    batch.BindChannel(kChPosX, pos);
    batch.BindChannel(kChVelX, vel);
    batch.BindChannel(kChOut, out);

    ParticleVmWorkspace workspace;
    const ParticleVmExecutionResult result = ExecuteParticleProgram(program, batch, workspace);
    ASSERT_TRUE(result.Ok) << result.Message;
    EXPECT_FALSE(result.Stats.UsedScalarFallback);
    EXPECT_EQ(result.Stats.ChunksExecuted, 3u);
    EXPECT_EQ(result.Stats.ChunkParticlesExecuted, kCount);
    EXPECT_EQ(result.Stats.ScalarFallbackParticles, 0u);

    for (uint32 i = 0; i < kCount; ++i)
    {
        const float32 p = static_cast<float32>(i) * 0.25f;
        const float32 v = static_cast<float32>(i % 7) - 3.0f;
        const float32 expectedPos = (p + v * 0.5f - 0.5f) * 0.5f;
        const float32 expectedTrig = std::sin(expectedPos) + std::cos(expectedPos);
        const float32 expectedOut = std::clamp(expectedPos, -10.0f, 100.0f) + expectedTrig;
        EXPECT_NEAR(pos[i], expectedPos, 1e-4f);
        EXPECT_NEAR(out[i], expectedOut, 1e-4f);
    }
}

TEST(ParticleVmTests, DynamicDivideByZeroProducesZeroWithoutNaN)
{
    std::vector<float32> num = {10.0f, -5.0f, 7.0f};
    std::vector<float32> denom = {2.0f, 0.0f, -0.0f};
    std::vector<float32> out(3, 99.0f);

    ParticleProgram program;
    program.RegisterCount = 3;
    program.Instructions = {
        ParticleInstruction::MakeLoadChannel(0, 0),
        ParticleInstruction::MakeLoadChannel(1, 1),
        ParticleInstruction::MakeDiv(2, 0, 1),
        ParticleInstruction::MakeStoreChannel(2, 2),
        ParticleInstruction::MakeEnd(),
    };

    ParticleSoABuffer batch;
    batch.Count = 3;
    batch.BindChannel(0, num);
    batch.BindChannel(1, denom);
    batch.BindChannel(2, out);

    const ParticleVmExecutionResult result = ExecuteParticleProgram(program, batch);
    ASSERT_TRUE(result.Ok);
    EXPECT_FLOAT_EQ(out[0], 5.0f);
    EXPECT_FLOAT_EQ(out[1], 0.0f);
    EXPECT_FLOAT_EQ(out[2], 0.0f);
}

TEST(ParticleVmTests, RandIsDeterministicAndInUnitInterval)
{
    constexpr uint32 kCount = 128;
    std::vector<float32> seeds(kCount, 1.5f);
    std::vector<float32> runA(kCount, 0.0f);
    std::vector<float32> runB(kCount, 0.0f);
    std::vector<float32> runC(kCount, 0.0f);

    ParticleProgram program;
    program.RegisterCount = 2;
    program.Instructions = {
        ParticleInstruction::MakeLoadChannel(0, 0),
        ParticleInstruction::MakeRand(1, 0, 42),
        ParticleInstruction::MakeStoreChannel(1, 1),
        ParticleInstruction::MakeEnd(),
    };

    ParticleSoABuffer batch;
    batch.Count = kCount;
    batch.RandomSeed = 12345;
    batch.BindChannel(0, seeds);
    batch.BindChannel(1, runA);
    ASSERT_TRUE(ExecuteParticleProgram(program, batch).Ok);

    batch.BindChannel(1, runB);
    ASSERT_TRUE(ExecuteParticleProgram(program, batch).Ok);

    batch.RandomSeed = 54321;
    batch.BindChannel(1, runC);
    ASSERT_TRUE(ExecuteParticleProgram(program, batch).Ok);

    bool anyDifference = false;
    for (uint32 i = 0; i < kCount; ++i)
    {
        EXPECT_GE(runA[i], 0.0f);
        EXPECT_LT(runA[i], 1.0f);
        EXPECT_FLOAT_EQ(runA[i], runB[i]);
        if (runA[i] != runC[i])
        {
            anyDifference = true;
        }
    }
    EXPECT_TRUE(anyDifference);
}

TEST(ParticleVmTests, VerifierRejectsMalformedPrograms)
{
    {
        ParticleProgram empty;
        const auto res = VerifyParticleProgram(empty);
        EXPECT_FALSE(res.Ok);
        EXPECT_EQ(res.Error, ParticleVmVerifyError::EmptyProgram);
    }
    {
        ParticleProgram tooManyRegs;
        tooManyRegs.RegisterCount = kParticleVmMaxRegisters + 1;
        tooManyRegs.Instructions = {ParticleInstruction::MakeEnd()};
        const auto res = VerifyParticleProgram(tooManyRegs);
        EXPECT_FALSE(res.Ok);
        EXPECT_EQ(res.Error, ParticleVmVerifyError::TooManyRegisters);
    }
    {
        ParticleProgram invalidReg;
        invalidReg.RegisterCount = 2;
        invalidReg.AddConstant(1.0f);
        invalidReg.Instructions = {
            ParticleInstruction::MakeLoadConst(5, 0),
            ParticleInstruction::MakeEnd(),
        };
        const auto res = VerifyParticleProgram(invalidReg);
        EXPECT_FALSE(res.Ok);
        EXPECT_EQ(res.Error, ParticleVmVerifyError::InvalidRegister);
    }
    {
        ParticleProgram invalidChannel;
        invalidChannel.RegisterCount = 1;
        invalidChannel.Instructions = {
            ParticleInstruction::MakeLoadChannel(0, 10),
            ParticleInstruction::MakeEnd(),
        };
        const auto res = VerifyParticleProgram(invalidChannel, 4);
        EXPECT_FALSE(res.Ok);
        EXPECT_EQ(res.Error, ParticleVmVerifyError::InvalidChannel);
    }
    {
        ParticleProgram invalidConst;
        invalidConst.RegisterCount = 1;
        invalidConst.Instructions = {
            ParticleInstruction::MakeLoadConst(0, 3),
            ParticleInstruction::MakeEnd(),
        };
        const auto res = VerifyParticleProgram(invalidConst);
        EXPECT_FALSE(res.Ok);
        EXPECT_EQ(res.Error, ParticleVmVerifyError::InvalidConstantIndex);
    }
    {
        ParticleProgram unknownOp;
        unknownOp.RegisterCount = 1;
        ParticleInstruction bad;
        bad.OpCode = static_cast<ParticleOpCode>(250);
        unknownOp.Instructions = {bad, ParticleInstruction::MakeEnd()};
        const auto res = VerifyParticleProgram(unknownOp);
        EXPECT_FALSE(res.Ok);
        EXPECT_EQ(res.Error, ParticleVmVerifyError::UnknownOpCode);
    }
    {
        ParticleProgram divZero;
        divZero.RegisterCount = 3;
        const uint16 cOne = divZero.AddConstant(1.0f);
        const uint16 cZero = divZero.AddConstant(0.0f);
        divZero.Instructions = {
            ParticleInstruction::MakeLoadConst(0, cOne),
            ParticleInstruction::MakeLoadConst(1, cZero),
            ParticleInstruction::MakeDiv(2, 0, 1),
            ParticleInstruction::MakeEnd(),
        };
        const auto res = VerifyParticleProgram(divZero);
        EXPECT_FALSE(res.Ok);
        EXPECT_EQ(res.Error, ParticleVmVerifyError::DivisionByZeroConstant);
    }
    {
        ParticleProgram missingEnd;
        missingEnd.RegisterCount = 1;
        const uint16 cOne = missingEnd.AddConstant(1.0f);
        missingEnd.Instructions = {ParticleInstruction::MakeLoadConst(0, cOne)};
        const auto res = VerifyParticleProgram(missingEnd);
        EXPECT_FALSE(res.Ok);
        EXPECT_EQ(res.Error, ParticleVmVerifyError::MissingEnd);
    }
    {
        ParticleProgram backwardBranch;
        backwardBranch.RegisterCount = 1;
        backwardBranch.Instructions = {
            ParticleInstruction::MakeBranchIf(0, 0),
            ParticleInstruction::MakeEnd(),
        };
        const auto res = VerifyParticleProgram(backwardBranch);
        EXPECT_FALSE(res.Ok);
        EXPECT_EQ(res.Error, ParticleVmVerifyError::InvalidBranchTarget);
    }
}

TEST(ParticleVmTests, ScalarFallbackHandlesBranchKillAndSpawnChild)
{
    std::vector<float32> age = {0.5f, 1.5f, 2.5f, 0.2f};
    std::vector<float32> life = {1.0f, 1.0f, 2.0f, 1.0f};
    std::vector<float32> out = {0.0f, 0.0f, 0.0f, 0.0f};
    std::vector<uint8> alive = {1, 1, 1, 1};

    // r0 = age, r1 = life, r2 = life - age (positive while still alive)
    // If r2 > 0 jump to instruction 6 (mark out = 1.0 and end).
    // Else: spawn 2 children into slot 3, kill particle (must NOT write out = 1.0).
    ParticleProgram program;
    program.RegisterCount = 4;
    const uint16 cTwo = program.AddConstant(2.0f);
    const uint16 cOne = program.AddConstant(1.0f);
    program.Instructions = {
        ParticleInstruction::MakeLoadChannel(0, kChAge),  // 0
        ParticleInstruction::MakeLoadChannel(1, kChLife), // 1
        ParticleInstruction::MakeSub(2, 1, 0),            // 2
        ParticleInstruction::MakeBranchIf(2, 7),          // 3
        ParticleInstruction::MakeLoadConst(3, cTwo),      // 4
        ParticleInstruction::MakeSpawnChild(3, 3),        // 5
        ParticleInstruction::MakeKill(),                  // 6
        ParticleInstruction::MakeLoadConst(3, cOne),      // 7
        ParticleInstruction::MakeStoreChannel(kChOut, 3), // 8
        ParticleInstruction::MakeEnd(),                   // 9
    };

    ParticleSoABuffer batch;
    batch.Count = 4;
    batch.BaseParticleId = 100;
    batch.Alive = alive;
    batch.BindChannel(kChAge, age);
    batch.BindChannel(kChLife, life);
    batch.BindChannel(kChOut, out);

    ParticleVmWorkspace workspace;
    const ParticleVmExecutionResult result = ExecuteParticleProgram(program, batch, workspace);
    ASSERT_TRUE(result.Ok) << result.Message;
    EXPECT_TRUE(result.Stats.UsedScalarFallback);
    EXPECT_EQ(result.Stats.ScalarFallbackParticles, 4u);
    EXPECT_EQ(result.Stats.KilledCount, 2u);
    EXPECT_EQ(result.Stats.SpawnedChildCount, 4u);

    EXPECT_EQ(alive[0], 1u);
    EXPECT_EQ(alive[1], 0u);
    EXPECT_EQ(alive[2], 0u);
    EXPECT_EQ(alive[3], 1u);

    EXPECT_FLOAT_EQ(out[0], 1.0f);
    EXPECT_FLOAT_EQ(out[1], 0.0f);
    EXPECT_FLOAT_EQ(out[2], 0.0f);
    EXPECT_FLOAT_EQ(out[3], 1.0f);

    ASSERT_EQ(workspace.KilledIndices.size(), 2u);
    EXPECT_EQ(workspace.KilledIndices[0], 1u);
    EXPECT_EQ(workspace.KilledIndices[1], 2u);

    ASSERT_EQ(workspace.SpawnCommands.size(), 2u);
    EXPECT_EQ(workspace.SpawnCommands[0].ParticleIndex, 1u);
    EXPECT_EQ(workspace.SpawnCommands[0].ParticleId, 101u);
    EXPECT_EQ(workspace.SpawnCommands[0].SubEmitterSlot, 3u);
    EXPECT_EQ(workspace.SpawnCommands[0].Count, 2u);
    EXPECT_EQ(workspace.SpawnCommands[1].ParticleIndex, 2u);
    EXPECT_EQ(workspace.SpawnCommands[1].ParticleId, 102u);

    // Re-running skips already-dead particles.
    const ParticleVmExecutionResult secondRun = ExecuteParticleProgram(program, batch, workspace);
    ASSERT_TRUE(secondRun.Ok);
    EXPECT_EQ(secondRun.Stats.ScalarFallbackParticles, 2u);
    EXPECT_EQ(secondRun.Stats.KilledCount, 0u);
}

TEST(ParticleVmTests, ProgramSetVerifiesAndExecutesAllThreeStages)
{
    ParticleVmProgramSet set;

    // Emit: set position = 2.0, velocity = 3.0
    set.Emit.RegisterCount = 2;
    const uint16 cTwo = set.Emit.AddConstant(2.0f);
    const uint16 cThree = set.Emit.AddConstant(3.0f);
    set.Emit.Instructions = {
        ParticleInstruction::MakeLoadConst(0, cTwo),
        ParticleInstruction::MakeLoadConst(1, cThree),
        ParticleInstruction::MakeStoreChannel(kChPosX, 0),
        ParticleInstruction::MakeStoreChannel(kChVelX, 1),
        ParticleInstruction::MakeEnd(),
    };

    // Update: pos = pos + vel
    set.Update.RegisterCount = 2;
    set.Update.Instructions = {
        ParticleInstruction::MakeLoadChannel(0, kChPosX),
        ParticleInstruction::MakeLoadChannel(1, kChVelX),
        ParticleInstruction::MakeAdd(0, 0, 1),
        ParticleInstruction::MakeStoreChannel(kChPosX, 0),
        ParticleInstruction::MakeEnd(),
    };

    // Output: out = pos * 10.0
    set.Output.RegisterCount = 2;
    const uint16 cTen = set.Output.AddConstant(10.0f);
    set.Output.Instructions = {
        ParticleInstruction::MakeLoadChannel(0, kChPosX),
        ParticleInstruction::MakeLoadConst(1, cTen),
        ParticleInstruction::MakeMul(0, 0, 1),
        ParticleInstruction::MakeStoreChannel(kChOut, 0),
        ParticleInstruction::MakeEnd(),
    };

    ASSERT_TRUE(VerifyParticleProgramSet(set).Ok);

    std::vector<float32> pos(16, 0.0f);
    std::vector<float32> vel(16, 0.0f);
    std::vector<float32> out(16, 0.0f);

    ParticleSoABuffer batch;
    batch.Count = 16;
    batch.BindChannel(kChPosX, pos);
    batch.BindChannel(kChVelX, vel);
    batch.BindChannel(kChOut, out);

    ParticleVmWorkspace workspace;
    ASSERT_TRUE(ExecuteParticleStage(set, ParticleVmStage::Emit, batch, workspace).Ok);
    ASSERT_TRUE(ExecuteParticleStage(set, ParticleVmStage::Update, batch, workspace).Ok);
    ASSERT_TRUE(ExecuteParticleStage(set, ParticleVmStage::Output, batch, workspace).Ok);

    for (uint32 i = 0; i < 16; ++i)
    {
        EXPECT_FLOAT_EQ(pos[i], 5.0f);
        EXPECT_FLOAT_EQ(vel[i], 3.0f);
        EXPECT_FLOAT_EQ(out[i], 50.0f);
    }
}

} // namespace
} // namespace GameEngine::Particles
