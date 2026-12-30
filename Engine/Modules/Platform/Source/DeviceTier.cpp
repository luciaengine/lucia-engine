#include "Platform/DeviceTier.h"

namespace GameEngine::Platform
{

QualityCaps GetQualityCapsForTier(DeviceTier tier)
{
    switch (tier)
    {
        case DeviceTier::Low:
            return QualityCaps{1024u, 64u, 0u, 0.75f, false, false};
        case DeviceTier::Medium:
            return QualityCaps{2048u, 128u, 1u, 0.90f, true, false};
        case DeviceTier::High:
            return QualityCaps{4096u, 256u, 2u, 1.0f, true, true};
        case DeviceTier::Ultra:
            return QualityCaps{4096u, 512u, 2u, 1.0f, true, true};
    }
    return QualityCaps{};
}

const char* DeviceTierName(DeviceTier tier)
{
    switch (tier)
    {
        case DeviceTier::Low: return "Low";
        case DeviceTier::Medium: return "Medium";
        case DeviceTier::High: return "High";
        case DeviceTier::Ultra: return "Ultra";
    }
    return "High";
}

} // namespace GameEngine::Platform
