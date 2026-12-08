#pragma once

// Sets the process-wide shader compile profile for a scope and restores the previous value. A test
// that composes for one profile sets it: RenderServices::Initialize sets the profile from its device,
// and under GE_FORCE_COMPAT=1 an earlier device test leaves it on compat.

#include "Rendering/Materials/Shader/ShaderProfileDefines.h"

#include <cstdint>

namespace GameEngine::TestSupport
{

/// The shader compile profiles. Compat is the WebGPU-class device subset (ShaderProfileDefines.h).
enum class ShaderProfile : uint8_t
{
    Compat,
    Full,
};

class ScopedShaderProfile
{
public:
    explicit ScopedShaderProfile(ShaderProfile profile) : m_Previous(Rendering::IsCompatShaderProfile())
    {
        Rendering::SetCompatShaderProfile(profile == ShaderProfile::Compat);
    }
    ~ScopedShaderProfile() { Rendering::SetCompatShaderProfile(m_Previous); }

    ScopedShaderProfile(const ScopedShaderProfile&) = delete;
    ScopedShaderProfile& operator=(const ScopedShaderProfile&) = delete;

private:
    bool m_Previous;
};

} // namespace GameEngine::TestSupport
