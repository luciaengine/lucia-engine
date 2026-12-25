#include "Particles/ParticleBytecodeVm.h"

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstring>

namespace GameEngine::Particles
{
namespace
{

enum class ConstZeroState : uint8
{
    Unset = 0,
    ZeroConst = 1,
    NonZeroConst = 2,
    Unknown = 3
};

using RegisterConstStates = std::array<ConstZeroState, kParticleVmMaxRegisters>;

ParticleVmVerifyResult MakeVerifyError(ParticleVmVerifyError error, uint32 instructionIndex, const char* message)
{
    ParticleVmVerifyResult result;
    result.Ok = false;
    result.Error = error;
    result.InstructionIndex = instructionIndex;
    result.Message = message;
    return result;
}

bool IsValidRegister(uint8 reg, uint8 registerCount)
{
    return reg < registerCount;
}

ConstZeroState MergeConstState(ConstZeroState a, ConstZeroState b)
{
    if (a == ConstZeroState::Unset)
    {
        return b;
    }
    if (b == ConstZeroState::Unset || a == b)
    {
        return a;
    }
    return ConstZeroState::Unknown;
}

float32 HashToUnitFloat(float32 seedValue, uint32 particleId, uint32 batchSeed, uint16 salt)
{
    uint32 state = std::bit_cast<uint32>(seedValue);
    state ^= particleId * 0x9E3779B9u;
    state ^= batchSeed * 0x85EBCA6Bu;
    state ^= static_cast<uint32>(salt) * 0xC2B2AE35u;
    state += 0x9E3779B9u;
    state = (state ^ (state >> 16)) * 0x85EBCA6Bu;
    state = (state ^ (state >> 13)) * 0xC2B2AE35u;
    state = state ^ (state >> 16);
    // Use upper 24 bits for exact IEEE-754 float mapping into [0, 1).
    constexpr float32 kInvTwoPow24 = 1.0f / 16777216.0f;
    return static_cast<float32>(state >> 8) * kInvTwoPow24;
}

float32 SafeDivide(float32 numerator, float32 denominator)
{
    return denominator == 0.0f ? 0.0f : (numerator / denominator);
}

uint32 ClampChildCount(float32 rawCount)
{
    if (!std::isfinite(rawCount) || rawCount <= 0.0f)
    {
        return 0;
    }
    const float32 clamped = std::min(rawCount, static_cast<float32>(kParticleVmMaxChildrenPerSpawn));
    return static_cast<uint32>(clamped);
}

void ExecuteChunked(const ParticleProgram& program,
                    ParticleSoABuffer& batch,
                    ParticleVmWorkspace& workspace,
                    ParticleVmExecutionStats& stats)
{
    const uint32 totalCount = batch.Count;
    const std::size_t instructionCount = program.Instructions.size();

    for (uint32 chunkStart = 0; chunkStart < totalCount; chunkStart += kParticleVmChunkSize)
    {
        const uint32 chunkCount = std::min(kParticleVmChunkSize, totalCount - chunkStart);
        stats.ChunksExecuted += 1;
        stats.ChunkParticlesExecuted += chunkCount;

        for (std::size_t pc = 0; pc < instructionCount; ++pc)
        {
            const ParticleInstruction& ins = program.Instructions[pc];
            switch (ins.OpCode)
            {
            case ParticleOpCode::LoadConst:
            {
                float32* dst = workspace.RegisterData(ins.Dst);
                const float32 value = program.Constants[ins.ImmediateIndex];
                std::fill_n(dst, chunkCount, value);
                break;
            }
            case ParticleOpCode::LoadChannel:
            {
                float32* dst = workspace.RegisterData(ins.Dst);
                const std::span<float32> channel = batch.Channels[ins.SrcA];
                if (channel.size() >= chunkStart + chunkCount)
                {
                    std::memcpy(dst, channel.data() + chunkStart, static_cast<std::size_t>(chunkCount) * sizeof(float32));
                }
                else
                {
                    std::fill_n(dst, chunkCount, 0.0f);
                }
                break;
            }
            case ParticleOpCode::StoreChannel:
            {
                const std::span<float32> channel = batch.Channels[ins.Dst];
                if (channel.size() >= chunkStart + chunkCount)
                {
                    const float32* src = workspace.RegisterData(ins.SrcA);
                    if (batch.Alive.size() >= chunkStart + chunkCount)
                    {
                        float32* out = channel.data() + chunkStart;
                        const uint8* alive = batch.Alive.data() + chunkStart;
                        for (uint32 i = 0; i < chunkCount; ++i)
                        {
                            if (alive[i] != 0)
                            {
                                out[i] = src[i];
                            }
                        }
                    }
                    else
                    {
                        std::memcpy(channel.data() + chunkStart, src, static_cast<std::size_t>(chunkCount) * sizeof(float32));
                    }
                }
                break;
            }
            case ParticleOpCode::Add:
            {
                float32* dst = workspace.RegisterData(ins.Dst);
                const float32* a = workspace.RegisterData(ins.SrcA);
                const float32* b = workspace.RegisterData(ins.SrcB);
                for (uint32 i = 0; i < chunkCount; ++i)
                {
                    dst[i] = a[i] + b[i];
                }
                break;
            }
            case ParticleOpCode::Sub:
            {
                float32* dst = workspace.RegisterData(ins.Dst);
                const float32* a = workspace.RegisterData(ins.SrcA);
                const float32* b = workspace.RegisterData(ins.SrcB);
                for (uint32 i = 0; i < chunkCount; ++i)
                {
                    dst[i] = a[i] - b[i];
                }
                break;
            }
            case ParticleOpCode::Mul:
            {
                float32* dst = workspace.RegisterData(ins.Dst);
                const float32* a = workspace.RegisterData(ins.SrcA);
                const float32* b = workspace.RegisterData(ins.SrcB);
                for (uint32 i = 0; i < chunkCount; ++i)
                {
                    dst[i] = a[i] * b[i];
                }
                break;
            }
            case ParticleOpCode::Div:
            {
                float32* dst = workspace.RegisterData(ins.Dst);
                const float32* a = workspace.RegisterData(ins.SrcA);
                const float32* b = workspace.RegisterData(ins.SrcB);
                for (uint32 i = 0; i < chunkCount; ++i)
                {
                    dst[i] = SafeDivide(a[i], b[i]);
                }
                break;
            }
            case ParticleOpCode::Min:
            {
                float32* dst = workspace.RegisterData(ins.Dst);
                const float32* a = workspace.RegisterData(ins.SrcA);
                const float32* b = workspace.RegisterData(ins.SrcB);
                for (uint32 i = 0; i < chunkCount; ++i)
                {
                    dst[i] = std::min(a[i], b[i]);
                }
                break;
            }
            case ParticleOpCode::Max:
            {
                float32* dst = workspace.RegisterData(ins.Dst);
                const float32* a = workspace.RegisterData(ins.SrcA);
                const float32* b = workspace.RegisterData(ins.SrcB);
                for (uint32 i = 0; i < chunkCount; ++i)
                {
                    dst[i] = std::max(a[i], b[i]);
                }
                break;
            }
            case ParticleOpCode::Clamp:
            {
                float32* dst = workspace.RegisterData(ins.Dst);
                const float32* v = workspace.RegisterData(ins.SrcA);
                const float32* lo = workspace.RegisterData(ins.SrcB);
                const float32* hi = workspace.RegisterData(ins.SrcC);
                for (uint32 i = 0; i < chunkCount; ++i)
                {
                    const float32 upper = std::max(lo[i], hi[i]);
                    dst[i] = std::clamp(v[i], lo[i], upper);
                }
                break;
            }
            case ParticleOpCode::Sin:
            {
                float32* dst = workspace.RegisterData(ins.Dst);
                const float32* src = workspace.RegisterData(ins.SrcA);
                for (uint32 i = 0; i < chunkCount; ++i)
                {
                    dst[i] = std::sin(src[i]);
                }
                break;
            }
            case ParticleOpCode::Cos:
            {
                float32* dst = workspace.RegisterData(ins.Dst);
                const float32* src = workspace.RegisterData(ins.SrcA);
                for (uint32 i = 0; i < chunkCount; ++i)
                {
                    dst[i] = std::cos(src[i]);
                }
                break;
            }
            case ParticleOpCode::Rand:
            {
                float32* dst = workspace.RegisterData(ins.Dst);
                const float32* seed = workspace.RegisterData(ins.SrcA);
                const uint16 salt = ins.ImmediateIndex;
                for (uint32 i = 0; i < chunkCount; ++i)
                {
                    const uint32 particleId = batch.BaseParticleId + chunkStart + i;
                    dst[i] = HashToUnitFloat(seed[i], particleId, batch.RandomSeed, salt);
                }
                break;
            }
            case ParticleOpCode::End:
                pc = instructionCount;
                break;
            case ParticleOpCode::BranchIf:
            case ParticleOpCode::Kill:
            case ParticleOpCode::SpawnChild:
                // Never reached in straight-line chunked mode.
                pc = instructionCount;
                break;
            }
        }
    }
}

void ExecuteScalarFallback(const ParticleProgram& program,
                           ParticleSoABuffer& batch,
                           ParticleVmWorkspace& workspace,
                           ParticleVmExecutionStats& stats)
{
    stats.UsedScalarFallback = true;
    std::array<float32, kParticleVmMaxRegisters> regs{};
    const uint32 totalCount = batch.Count;
    const bool hasAlive = batch.Alive.size() >= totalCount;
    const std::size_t instructionCount = program.Instructions.size();

    for (uint32 i = 0; i < totalCount; ++i)
    {
        if (hasAlive && batch.Alive[i] == 0)
        {
            continue;
        }

        regs.fill(0.0f);
        stats.ScalarFallbackParticles += 1;
        const uint32 particleId = batch.BaseParticleId + i;

        std::size_t pc = 0;
        while (pc < instructionCount)
        {
            const ParticleInstruction& ins = program.Instructions[pc];
            switch (ins.OpCode)
            {
            case ParticleOpCode::LoadConst:
                regs[ins.Dst] = program.Constants[ins.ImmediateIndex];
                ++pc;
                break;
            case ParticleOpCode::LoadChannel:
            {
                const std::span<float32> channel = batch.Channels[ins.SrcA];
                regs[ins.Dst] = (i < channel.size()) ? channel[i] : 0.0f;
                ++pc;
                break;
            }
            case ParticleOpCode::StoreChannel:
            {
                const std::span<float32> channel = batch.Channels[ins.Dst];
                if (i < channel.size())
                {
                    channel[i] = regs[ins.SrcA];
                }
                ++pc;
                break;
            }
            case ParticleOpCode::Add:
                regs[ins.Dst] = regs[ins.SrcA] + regs[ins.SrcB];
                ++pc;
                break;
            case ParticleOpCode::Sub:
                regs[ins.Dst] = regs[ins.SrcA] - regs[ins.SrcB];
                ++pc;
                break;
            case ParticleOpCode::Mul:
                regs[ins.Dst] = regs[ins.SrcA] * regs[ins.SrcB];
                ++pc;
                break;
            case ParticleOpCode::Div:
                regs[ins.Dst] = SafeDivide(regs[ins.SrcA], regs[ins.SrcB]);
                ++pc;
                break;
            case ParticleOpCode::Min:
                regs[ins.Dst] = std::min(regs[ins.SrcA], regs[ins.SrcB]);
                ++pc;
                break;
            case ParticleOpCode::Max:
                regs[ins.Dst] = std::max(regs[ins.SrcA], regs[ins.SrcB]);
                ++pc;
                break;
            case ParticleOpCode::Clamp:
            {
                const float32 lo = regs[ins.SrcB];
                const float32 hi = std::max(lo, regs[ins.SrcC]);
                regs[ins.Dst] = std::clamp(regs[ins.SrcA], lo, hi);
                ++pc;
                break;
            }
            case ParticleOpCode::Sin:
                regs[ins.Dst] = std::sin(regs[ins.SrcA]);
                ++pc;
                break;
            case ParticleOpCode::Cos:
                regs[ins.Dst] = std::cos(regs[ins.SrcA]);
                ++pc;
                break;
            case ParticleOpCode::Rand:
                regs[ins.Dst] = HashToUnitFloat(regs[ins.SrcA], particleId, batch.RandomSeed, ins.ImmediateIndex);
                ++pc;
                break;
            case ParticleOpCode::BranchIf:
                if (regs[ins.SrcA] > 0.0f)
                {
                    pc = ins.JumpTarget;
                }
                else
                {
                    ++pc;
                }
                break;
            case ParticleOpCode::Kill:
                if (hasAlive)
                {
                    batch.Alive[i] = 0;
                }
                workspace.KilledIndices.push_back(i);
                stats.KilledCount += 1;
                pc = instructionCount;
                break;
            case ParticleOpCode::SpawnChild:
            {
                const uint32 spawnCount = ClampChildCount(regs[ins.SrcA]);
                if (spawnCount > 0)
                {
                    ParticleVmSpawnCommand cmd;
                    cmd.ParticleIndex = i;
                    cmd.ParticleId = particleId;
                    cmd.SubEmitterSlot = ins.ImmediateIndex;
                    cmd.Count = spawnCount;
                    workspace.SpawnCommands.push_back(cmd);
                    stats.SpawnedChildCount += spawnCount;
                }
                ++pc;
                break;
            }
            case ParticleOpCode::End:
                pc = instructionCount;
                break;
            }
        }
    }
}

} // namespace

const char* ParticleVmVerifyErrorToString(ParticleVmVerifyError error)
{
    switch (error)
    {
    case ParticleVmVerifyError::Ok:
        return "Ok";
    case ParticleVmVerifyError::EmptyProgram:
        return "EmptyProgram";
    case ParticleVmVerifyError::TooManyRegisters:
        return "TooManyRegisters";
    case ParticleVmVerifyError::InvalidRegister:
        return "InvalidRegister";
    case ParticleVmVerifyError::InvalidChannel:
        return "InvalidChannel";
    case ParticleVmVerifyError::InvalidConstantIndex:
        return "InvalidConstantIndex";
    case ParticleVmVerifyError::UnknownOpCode:
        return "UnknownOpCode";
    case ParticleVmVerifyError::DivisionByZeroConstant:
        return "DivisionByZeroConstant";
    case ParticleVmVerifyError::InvalidBranchTarget:
        return "InvalidBranchTarget";
    case ParticleVmVerifyError::MissingEnd:
        return "MissingEnd";
    }
    return "Unknown";
}

ParticleVmVerifyResult VerifyParticleProgram(const ParticleProgram& program, uint32 channelLimit)
{
    if (program.Instructions.empty())
    {
        return MakeVerifyError(ParticleVmVerifyError::EmptyProgram, 0, "Program contains no instructions.");
    }
    if (program.RegisterCount > kParticleVmMaxRegisters)
    {
        return MakeVerifyError(ParticleVmVerifyError::TooManyRegisters, 0, "Program exceeds maximum register count.");
    }
    if (program.Instructions.back().OpCode != ParticleOpCode::End)
    {
        return MakeVerifyError(ParticleVmVerifyError::MissingEnd,
                               static_cast<uint32>(program.Instructions.size() - 1),
                               "Program must terminate with an End instruction.");
    }

    const uint32 clampedChannelLimit = std::min(channelLimit, static_cast<uint32>(kParticleVmMaxChannels));
    const std::size_t count = program.Instructions.size();

    Vector<RegisterConstStates> incoming(count);
    Vector<uint8> reachable(count, 0);
    reachable[0] = 1;

    bool requiresScalarFallback = false;

    auto mergeInto = [&](std::size_t target, const RegisterConstStates& state)
    {
        if (reachable[target] == 0)
        {
            incoming[target] = state;
            reachable[target] = 1;
            return;
        }
        for (uint8 r = 0; r < program.RegisterCount; ++r)
        {
            incoming[target][r] = MergeConstState(incoming[target][r], state[r]);
        }
    };

    for (std::size_t i = 0; i < count; ++i)
    {
        const uint32 pc = static_cast<uint32>(i);
        const ParticleInstruction& ins = program.Instructions[i];
        RegisterConstStates state = incoming[i];

        switch (ins.OpCode)
        {
        case ParticleOpCode::LoadConst:
            if (!IsValidRegister(ins.Dst, program.RegisterCount))
            {
                return MakeVerifyError(ParticleVmVerifyError::InvalidRegister, pc, "LoadConst destination register out of range.");
            }
            if (ins.ImmediateIndex >= program.Constants.size())
            {
                return MakeVerifyError(ParticleVmVerifyError::InvalidConstantIndex, pc, "LoadConst constant index out of range.");
            }
            state[ins.Dst] = (program.Constants[ins.ImmediateIndex] == 0.0f)
                                 ? ConstZeroState::ZeroConst
                                 : ConstZeroState::NonZeroConst;
            break;

        case ParticleOpCode::LoadChannel:
            if (!IsValidRegister(ins.Dst, program.RegisterCount))
            {
                return MakeVerifyError(ParticleVmVerifyError::InvalidRegister, pc, "LoadChannel destination register out of range.");
            }
            if (ins.SrcA >= clampedChannelLimit)
            {
                return MakeVerifyError(ParticleVmVerifyError::InvalidChannel, pc, "LoadChannel source channel out of range.");
            }
            state[ins.Dst] = ConstZeroState::Unknown;
            break;

        case ParticleOpCode::StoreChannel:
            if (ins.Dst >= clampedChannelLimit)
            {
                return MakeVerifyError(ParticleVmVerifyError::InvalidChannel, pc, "StoreChannel destination channel out of range.");
            }
            if (!IsValidRegister(ins.SrcA, program.RegisterCount))
            {
                return MakeVerifyError(ParticleVmVerifyError::InvalidRegister, pc, "StoreChannel source register out of range.");
            }
            break;

        case ParticleOpCode::Add:
        case ParticleOpCode::Sub:
        case ParticleOpCode::Mul:
        case ParticleOpCode::Min:
        case ParticleOpCode::Max:
            if (!IsValidRegister(ins.Dst, program.RegisterCount) ||
                !IsValidRegister(ins.SrcA, program.RegisterCount) ||
                !IsValidRegister(ins.SrcB, program.RegisterCount))
            {
                return MakeVerifyError(ParticleVmVerifyError::InvalidRegister, pc, "Binary op register out of range.");
            }
            state[ins.Dst] = ConstZeroState::Unknown;
            break;

        case ParticleOpCode::Div:
            if (!IsValidRegister(ins.Dst, program.RegisterCount) ||
                !IsValidRegister(ins.SrcA, program.RegisterCount) ||
                !IsValidRegister(ins.SrcB, program.RegisterCount))
            {
                return MakeVerifyError(ParticleVmVerifyError::InvalidRegister, pc, "Div register out of range.");
            }
            if (reachable[i] != 0 && state[ins.SrcB] == ConstZeroState::ZeroConst)
            {
                return MakeVerifyError(ParticleVmVerifyError::DivisionByZeroConstant, pc, "Division by constant zero rejected.");
            }
            state[ins.Dst] = ConstZeroState::Unknown;
            break;

        case ParticleOpCode::Clamp:
            if (!IsValidRegister(ins.Dst, program.RegisterCount) ||
                !IsValidRegister(ins.SrcA, program.RegisterCount) ||
                !IsValidRegister(ins.SrcB, program.RegisterCount) ||
                !IsValidRegister(ins.SrcC, program.RegisterCount))
            {
                return MakeVerifyError(ParticleVmVerifyError::InvalidRegister, pc, "Clamp register out of range.");
            }
            state[ins.Dst] = ConstZeroState::Unknown;
            break;

        case ParticleOpCode::Sin:
        case ParticleOpCode::Cos:
        case ParticleOpCode::Rand:
            if (!IsValidRegister(ins.Dst, program.RegisterCount) ||
                !IsValidRegister(ins.SrcA, program.RegisterCount))
            {
                return MakeVerifyError(ParticleVmVerifyError::InvalidRegister, pc, "Unary op register out of range.");
            }
            state[ins.Dst] = ConstZeroState::Unknown;
            break;

        case ParticleOpCode::BranchIf:
            if (!IsValidRegister(ins.SrcA, program.RegisterCount))
            {
                return MakeVerifyError(ParticleVmVerifyError::InvalidRegister, pc, "BranchIf condition register out of range.");
            }
            if (ins.JumpTarget <= pc || ins.JumpTarget >= count)
            {
                return MakeVerifyError(ParticleVmVerifyError::InvalidBranchTarget, pc, "BranchIf target must be strictly forward and in bounds.");
            }
            requiresScalarFallback = true;
            if (reachable[i] != 0)
            {
                mergeInto(ins.JumpTarget, state);
            }
            break;

        case ParticleOpCode::Kill:
            requiresScalarFallback = true;
            break;

        case ParticleOpCode::SpawnChild:
            if (!IsValidRegister(ins.SrcA, program.RegisterCount))
            {
                return MakeVerifyError(ParticleVmVerifyError::InvalidRegister, pc, "SpawnChild count register out of range.");
            }
            requiresScalarFallback = true;
            break;

        case ParticleOpCode::End:
            break;

        default:
            return MakeVerifyError(ParticleVmVerifyError::UnknownOpCode, pc, "Unknown particle bytecode opcode.");
        }

        if (reachable[i] != 0 && ins.OpCode != ParticleOpCode::End && ins.OpCode != ParticleOpCode::Kill && i + 1 < count)
        {
            mergeInto(i + 1, state);
        }
    }

    ParticleVmVerifyResult okResult;
    okResult.Ok = true;
    okResult.Error = ParticleVmVerifyError::Ok;
    okResult.RequiresScalarFallback = requiresScalarFallback;
    return okResult;
}

ParticleVmVerifyResult VerifyParticleProgramSet(const ParticleVmProgramSet& programSet, uint32 channelLimit)
{
    ParticleVmVerifyResult emitResult = VerifyParticleProgram(programSet.Emit, channelLimit);
    if (!emitResult.Ok)
    {
        return emitResult;
    }
    ParticleVmVerifyResult updateResult = VerifyParticleProgram(programSet.Update, channelLimit);
    if (!updateResult.Ok)
    {
        return updateResult;
    }
    return VerifyParticleProgram(programSet.Output, channelLimit);
}

ParticleVmExecutionResult ExecuteParticleProgram(const ParticleProgram& program,
                                                 ParticleSoABuffer& batch,
                                                 ParticleVmWorkspace& workspace)
{
    ParticleVmExecutionResult result;
    const ParticleVmVerifyResult verify = VerifyParticleProgram(program);
    if (!verify.Ok)
    {
        result.Ok = false;
        result.Error = verify.Error;
        result.Message = verify.Message;
        return result;
    }

    workspace.ClearOutputs();
    if (batch.Count == 0)
    {
        result.Ok = true;
        return result;
    }

    if (verify.RequiresScalarFallback)
    {
        ExecuteScalarFallback(program, batch, workspace, result.Stats);
    }
    else
    {
        workspace.EnsureCapacity(program.RegisterCount);
        ExecuteChunked(program, batch, workspace, result.Stats);
    }

    result.Ok = true;
    return result;
}

ParticleVmExecutionResult ExecuteParticleProgram(const ParticleProgram& program,
                                                 ParticleSoABuffer& batch)
{
    ParticleVmWorkspace workspace;
    return ExecuteParticleProgram(program, batch, workspace);
}

ParticleVmExecutionResult ExecuteParticleStage(const ParticleVmProgramSet& programSet,
                                               ParticleVmStage stage,
                                               ParticleSoABuffer& batch,
                                               ParticleVmWorkspace& workspace)
{
    return ExecuteParticleProgram(programSet.ProgramFor(stage), batch, workspace);
}

} // namespace GameEngine::Particles
