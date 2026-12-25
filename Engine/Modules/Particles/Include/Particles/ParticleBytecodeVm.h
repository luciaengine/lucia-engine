#pragma once

#include "Types/Types.h"

#include <array>
#include <cstddef>
#include <span>
#include <string>
#include <vector>

namespace GameEngine::Particles
{

/// Number of particles processed per structure-of-arrays chunk.
inline constexpr uint32 kParticleVmChunkSize = 1024;
/// Maximum virtual registers available to a particle bytecode program.
inline constexpr uint8 kParticleVmMaxRegisters = 32;
/// Maximum structure-of-arrays channels bindable to a single execution call.
inline constexpr uint8 kParticleVmMaxChannels = 64;
/// Upper bound on particles emitted by a single SpawnChild instruction to guard against runaway graphs.
inline constexpr uint32 kParticleVmMaxChildrenPerSpawn = 256;

/// Which execution stage of an emitter a bytecode program belongs to.
enum class ParticleVmStage : uint8
{
    Emit = 0,
    Update = 1,
    Output = 2
};

/// Typed instruction set for the particle bytecode virtual machine.
enum class ParticleOpCode : uint8
{
    LoadConst = 0,
    LoadChannel = 1,
    StoreChannel = 2,
    Add = 3,
    Sub = 4,
    Mul = 5,
    Div = 6,
    Min = 7,
    Max = 8,
    Clamp = 9,
    Sin = 10,
    Cos = 11,
    Rand = 12,
    BranchIf = 13,
    Kill = 14,
    SpawnChild = 15,
    End = 16
};

/// Fixed-size typed bytecode instruction.
struct ParticleInstruction
{
    ParticleOpCode OpCode = ParticleOpCode::End;
    uint8 Dst = 0;
    uint8 SrcA = 0;
    uint8 SrcB = 0;
    uint8 SrcC = 0;
    uint8 Flags = 0;
    uint16 ImmediateIndex = 0;
    uint32 JumpTarget = 0;

    static constexpr ParticleInstruction MakeLoadConst(uint8 dst, uint16 constIndex)
    {
        return {ParticleOpCode::LoadConst, dst, 0, 0, 0, 0, constIndex, 0};
    }

    static constexpr ParticleInstruction MakeLoadChannel(uint8 dst, uint8 channelIndex)
    {
        return {ParticleOpCode::LoadChannel, dst, channelIndex, 0, 0, 0, 0, 0};
    }

    static constexpr ParticleInstruction MakeStoreChannel(uint8 channelIndex, uint8 src)
    {
        return {ParticleOpCode::StoreChannel, channelIndex, src, 0, 0, 0, 0, 0};
    }

    static constexpr ParticleInstruction MakeAdd(uint8 dst, uint8 a, uint8 b)
    {
        return {ParticleOpCode::Add, dst, a, b, 0, 0, 0, 0};
    }

    static constexpr ParticleInstruction MakeSub(uint8 dst, uint8 a, uint8 b)
    {
        return {ParticleOpCode::Sub, dst, a, b, 0, 0, 0, 0};
    }

    static constexpr ParticleInstruction MakeMul(uint8 dst, uint8 a, uint8 b)
    {
        return {ParticleOpCode::Mul, dst, a, b, 0, 0, 0, 0};
    }

    static constexpr ParticleInstruction MakeDiv(uint8 dst, uint8 a, uint8 b)
    {
        return {ParticleOpCode::Div, dst, a, b, 0, 0, 0, 0};
    }

    static constexpr ParticleInstruction MakeMin(uint8 dst, uint8 a, uint8 b)
    {
        return {ParticleOpCode::Min, dst, a, b, 0, 0, 0, 0};
    }

    static constexpr ParticleInstruction MakeMax(uint8 dst, uint8 a, uint8 b)
    {
        return {ParticleOpCode::Max, dst, a, b, 0, 0, 0, 0};
    }

    static constexpr ParticleInstruction MakeClamp(uint8 dst, uint8 value, uint8 minReg, uint8 maxReg)
    {
        return {ParticleOpCode::Clamp, dst, value, minReg, maxReg, 0, 0, 0};
    }

    static constexpr ParticleInstruction MakeSin(uint8 dst, uint8 src)
    {
        return {ParticleOpCode::Sin, dst, src, 0, 0, 0, 0, 0};
    }

    static constexpr ParticleInstruction MakeCos(uint8 dst, uint8 src)
    {
        return {ParticleOpCode::Cos, dst, src, 0, 0, 0, 0, 0};
    }

    static constexpr ParticleInstruction MakeRand(uint8 dst, uint8 seedReg, uint16 salt = 0)
    {
        return {ParticleOpCode::Rand, dst, seedReg, 0, 0, 0, salt, 0};
    }

    /// Jumps to `jumpTarget` (must be strictly forward) when register `condReg` is greater than zero.
    static constexpr ParticleInstruction MakeBranchIf(uint8 condReg, uint32 jumpTarget)
    {
        return {ParticleOpCode::BranchIf, 0, condReg, 0, 0, 0, 0, jumpTarget};
    }

    /// Kills the active particle immediately when reached.
    static constexpr ParticleInstruction MakeKill()
    {
        return {ParticleOpCode::Kill, 0, 0, 0, 0, 0, 0, 0};
    }

    /// Emits a child spawn command for `subEmitterSlot` using integer count from `countReg`.
    static constexpr ParticleInstruction MakeSpawnChild(uint16 subEmitterSlot, uint8 countReg)
    {
        return {ParticleOpCode::SpawnChild, 0, countReg, 0, 0, 0, subEmitterSlot, 0};
    }

    static constexpr ParticleInstruction MakeEnd()
    {
        return {ParticleOpCode::End, 0, 0, 0, 0, 0, 0, 0};
    }
};

/// Verified or author-built bytecode program for one emitter stage.
struct ParticleProgram
{
    Vector<ParticleInstruction> Instructions;
    Vector<float32> Constants;
    uint8 RegisterCount = 0;

    uint16 AddConstant(float32 value)
    {
        const uint16 index = static_cast<uint16>(Constants.size());
        Constants.push_back(value);
        return index;
    }

    void Clear()
    {
        Instructions.clear();
        Constants.clear();
        RegisterCount = 0;
    }
};

/// Complete trio of bytecode programs associated with an emitter.
struct ParticleVmProgramSet
{
    ParticleProgram Emit;
    ParticleProgram Update;
    ParticleProgram Output;

    ParticleProgram& ProgramFor(ParticleVmStage stage)
    {
        switch (stage)
        {
        case ParticleVmStage::Emit:
            return Emit;
        case ParticleVmStage::Update:
            return Update;
        case ParticleVmStage::Output:
            return Output;
        }
        return Update;
    }

    const ParticleProgram& ProgramFor(ParticleVmStage stage) const
    {
        switch (stage)
        {
        case ParticleVmStage::Emit:
            return Emit;
        case ParticleVmStage::Update:
            return Update;
        case ParticleVmStage::Output:
            return Output;
        }
        return Update;
    }
};

/// Diagnostic status returned by the bytecode verifier.
enum class ParticleVmVerifyError : uint8
{
    Ok = 0,
    EmptyProgram,
    TooManyRegisters,
    InvalidRegister,
    InvalidChannel,
    InvalidConstantIndex,
    UnknownOpCode,
    DivisionByZeroConstant,
    InvalidBranchTarget,
    MissingEnd
};

/// Structured output from `VerifyParticleProgram`.
struct ParticleVmVerifyResult
{
    bool Ok = false;
    ParticleVmVerifyError Error = ParticleVmVerifyError::Ok;
    uint32 InstructionIndex = 0;
    bool RequiresScalarFallback = false;
    String Message;
};

/// Child spawn request emitted by `SpawnChild` during execution.
struct ParticleVmSpawnCommand
{
    uint32 ParticleIndex = 0;
    uint32 ParticleId = 0;
    uint16 SubEmitterSlot = 0;
    uint32 Count = 1;
};

/// Non-owning structure-of-arrays particle batch view bound to the VM.
struct ParticleSoABuffer
{
    std::array<std::span<float32>, kParticleVmMaxChannels> Channels{};
    std::span<uint8> Alive{};
    uint32 Count = 0;
    uint32 BaseParticleId = 0;
    uint32 RandomSeed = 1;

    void BindChannel(uint32 channelIndex, std::span<float32> values)
    {
        if (channelIndex < kParticleVmMaxChannels)
        {
            Channels[channelIndex] = values;
        }
    }
};

/// Reusable scratch storage keeping chunk registers off the call stack.
struct ParticleVmWorkspace
{
    Vector<float32> Registers;
    Vector<uint32> KilledIndices;
    Vector<ParticleVmSpawnCommand> SpawnCommands;

    void EnsureCapacity(uint8 registerCount)
    {
        const std::size_t required = static_cast<std::size_t>(registerCount) * kParticleVmChunkSize;
        if (Registers.size() < required)
        {
            Registers.resize(required, 0.0f);
        }
    }

    float32* RegisterData(uint8 registerIndex)
    {
        return Registers.data() + static_cast<std::size_t>(registerIndex) * kParticleVmChunkSize;
    }

    void ClearOutputs()
    {
        KilledIndices.clear();
        SpawnCommands.clear();
    }
};

/// Telemetry gathered while executing a particle bytecode program.
struct ParticleVmExecutionStats
{
    uint32 ChunksExecuted = 0;
    uint32 ChunkParticlesExecuted = 0;
    uint32 ScalarFallbackParticles = 0;
    uint32 KilledCount = 0;
    uint32 SpawnedChildCount = 0;
    bool UsedScalarFallback = false;
};

/// Result of verifying and executing a bytecode program against an SoA batch.
struct ParticleVmExecutionResult
{
    bool Ok = false;
    ParticleVmVerifyError Error = ParticleVmVerifyError::Ok;
    ParticleVmExecutionStats Stats{};
    String Message;
};

/// Converts a verification error enum to a short diagnostic name.
const char* ParticleVmVerifyErrorToString(ParticleVmVerifyError error);

/// Verifies register bounds, channel indices, constant indices, forward branch targets,
/// constant zero divisors, opcode validity, and presence of a terminating `End` instruction.
ParticleVmVerifyResult VerifyParticleProgram(const ParticleProgram& program,
                                             uint32 channelLimit = kParticleVmMaxChannels);

/// Verifies all three emitter programs (`Emit`, `Update`, `Output`).
ParticleVmVerifyResult VerifyParticleProgramSet(const ParticleVmProgramSet& programSet,
                                                uint32 channelLimit = kParticleVmMaxChannels);

/// Executes `program` over `batch`, using `workspace` for chunk register arrays and output lists.
/// Straight-line programs execute in `kParticleVmChunkSize` SoA chunks; programs containing
/// `BranchIf`, `Kill`, or `SpawnChild` cleanly drop to the per-particle scalar interpreter.
ParticleVmExecutionResult ExecuteParticleProgram(const ParticleProgram& program,
                                                 ParticleSoABuffer& batch,
                                                 ParticleVmWorkspace& workspace);

/// Convenience overload allocating a temporary workspace for single-shot calls.
ParticleVmExecutionResult ExecuteParticleProgram(const ParticleProgram& program,
                                                 ParticleSoABuffer& batch);

/// Executes one stage (`Emit`, `Update`, or `Output`) from a program set.
ParticleVmExecutionResult ExecuteParticleStage(const ParticleVmProgramSet& programSet,
                                               ParticleVmStage stage,
                                               ParticleSoABuffer& batch,
                                               ParticleVmWorkspace& workspace);

} // namespace GameEngine::Particles
