#pragma once

#include "Particles/ParticleProcessor/ParticleProcessorRegistry.h"

#include <array>
#include <span>

namespace GameEngine::Particles
{
// The values of one processor for every particle of a batch, each hoisted to a single number when
// it is the same for every particle. Values share the processor's input, sampled once.
struct ParticleValueSamples
{
    std::array<std::span<const float>, 4> PerParticle;
    std::array<float, 4> Uniform{};
    std::array<bool, 4> IsUniform{};

    float Get(uint32 value, size_t particle) const
    {
        return IsUniform[value] ? Uniform[value] : PerParticle[value][particle];
    }
};

// Samples `values` (at most four) over the batch. Scratch array 0 holds the inputs and array
// 1 + n value n; random streams are 1 + n so the values of a processor pick independently.
template <typename Values>
ParticleValueSamples SampleParticleValues(ParticleProcessorContext& context, const ParticleValueInput& input,
                                                 const Values& values)
{
    ParticleValueSamples samples;
    const bool sharedDriver = input.Driver == ParticleDriver::EmitterSpeed;
    bool needsInput = false;
    bool needsSharedInput = false;
    for (const ParticleValue& value : values)
    {
        if (value.Mode == ParticleValueMode::Curve && sharedDriver)
            needsSharedInput = true;
        else
            needsInput |= value.UsesCurve();
    }
    const auto inputs = context.SampleInputs(input, needsInput, 0);
    const float sharedInput = needsSharedInput ? RemapParticleInput(input, context.Emitter.Velocity.Length()) : 0.0f;
    for (uint32 index = 0; index < std::size(values) && index < 4; ++index)
    {
        const ParticleValue& value = values[index];
        const bool sharedCurve = sharedDriver && value.Mode == ParticleValueMode::Curve;
        samples.IsUniform[index] = sharedCurve || value.Mode == ParticleValueMode::Constant ||
                                   (value.Mode == ParticleValueMode::Range && value.Minimum == value.Maximum);
        if (sharedCurve)
            samples.Uniform[index] = EvaluateParticleValue(value, sharedInput, 0.0f);
        else if (samples.IsUniform[index])
            samples.Uniform[index] = value.Minimum;
        else
            samples.PerParticle[index] = context.SampleValue(value, inputs, 1 + index, 1 + index);
    }
    return samples;
}
} // namespace GameEngine::Particles
