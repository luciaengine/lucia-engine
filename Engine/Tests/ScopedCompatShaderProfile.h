#pragma once

// Sets the compat shader profile (the WebGPU-class device subset, ShaderProfileDefines.h) on or off for a
// scope and restores the previous value. A test that composes for one profile sets it: a device test
// earlier in the process sets the profile from its device, and under GE_FORCE_COMPAT=1 that is compat.

#include "Rendering/Materials/Shader/ShaderProfileDefines.h"

namespace GameEngine::TestSupport
{

struct ScopedCompatShaderProfile
{
    explicit ScopedCompatShaderProfile(bool compat) : Prev(Rendering::IsCompatShaderProfile())
    {
        Rendering::SetCompatShaderProfile(compat);
    }
    ~ScopedCompatShaderProfile() { Rendering::SetCompatShaderProfile(Prev); }
    ScopedCompatShaderProfile(const ScopedCompatShaderProfile&) = delete;
    ScopedCompatShaderProfile& operator=(const ScopedCompatShaderProfile&) = delete;
    bool Prev;
};

} // namespace GameEngine::TestSupport
