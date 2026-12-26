#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace GameEngine::SpecialtyShowcase
{

enum class ShowcaseCategory : std::uint8_t
{
    All = 0,
    OpticalAndSpectral = 1,
    MediaAndSprites = 2,
    PhysicsCameraAndGeometry = 3,
    GameplaySystemsAndTools = 4
};

const char* ShowcaseCategoryLabel(ShowcaseCategory category);

struct ShowcaseCheckResult
{
    bool Passed = false;
    std::string Summary;
};

struct ShowcaseModuleDescriptor
{
    int Index = 0;
    ShowcaseCategory Category = ShowcaseCategory::OpticalAndSpectral;
    const char* Slug = "";
    const char* DisplayName = "";
    const char* Description = "";
    ShowcaseCheckResult (*RunDemo)() = nullptr;
};

const std::vector<ShowcaseModuleDescriptor>& GetShowcaseCatalog();
std::vector<ShowcaseCheckResult> RunAllShowcaseChecks();

} // namespace GameEngine::SpecialtyShowcase
