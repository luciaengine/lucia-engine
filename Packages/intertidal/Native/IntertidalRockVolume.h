// Ported from jeantimex/Intertidal web/src/render/rock.ts (MIT License).
// Copyright (c) 2026 Yong Su (jeantimex). See Packages/intertidal/Licenses/Intertidal-MIT.txt.
#pragma once

#include "IntertidalGpu.h"

#include <cstdint>
#include <functional>
#include <memory>
#include <string>

namespace GameEngine::Intertidal
{

#if defined(GE_INTERTIDAL_HAS_WGPU)

class IntertidalRockVolume
{
public:
    explicit IntertidalRockVolume(IntertidalGpu& gpu);
    ~IntertidalRockVolume();
    IntertidalRockVolume(const IntertidalRockVolume&) = delete;
    IntertidalRockVolume& operator=(const IntertidalRockVolume&) = delete;

    bool Compile(std::string* outError = nullptr);
    bool Bake(float voxel, const std::function<void(float)>& progress = nullptr,
              std::string* outError = nullptr);
    void Destroy();

    const GpuTexture& Texture() const noexcept { return m_Texture; }
    bool IsBaked() const noexcept { return m_Texture.Handle != nullptr; }
    float Voxel() const noexcept { return m_Voxel; }
    std::uint32_t Version() const noexcept { return m_Version; }

private:
    IntertidalGpu& m_Gpu;
    std::unique_ptr<GpuKernel> m_FieldKernel;
    std::unique_ptr<GpuKernel> m_SettleKernel;
    std::unique_ptr<GpuKernel> m_SeedKernel;
    std::unique_ptr<GpuKernel> m_SpreadKernel;
    std::unique_ptr<GpuKernel> m_LimitKernel;
    GpuTexture m_Texture{};
    float m_Voxel = 0.0f;
    std::uint32_t m_Version = 0u;
    bool m_Compiled = false;
};

#endif // GE_INTERTIDAL_HAS_WGPU

} // namespace GameEngine::Intertidal
