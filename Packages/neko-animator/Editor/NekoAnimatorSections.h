#pragma once

#include "ECS/ECS.h"
#include "NekoAnimatorComponent.h"

#include <functional>
#include <string>

namespace GameEngine
{
class UIElement;
namespace ECS
{
class World;
}
} // namespace GameEngine

namespace GameEngine::NekoAnimator
{

/// Host callbacks bridging NekoAnimatorPanel and NekoAnimatorInspector to the shared upstream UI sections.
struct NekoSectionHost
{
    std::string SectionKeyPrefix;
    std::function<ECS::World*()> ResolveWorld;
    std::function<ECS::EntityHandle(ECS::World*)> ResolveEntity;
    std::function<Components::NekoAnimator()> ReadComponent;
    std::function<void(const std::string& label,
                       const std::function<void(Components::NekoAnimator&)>& mutate,
                       bool commit)> ApplyEdit;
    std::function<void(const std::string& message)> ReportStatus;
    std::function<void(ECS::EntityHandle newRoot)> OnRigReplaced;
};

/// Populates `parent` with all upstream Neko Animator Foldout sections using Lucia's inspector design system.
void BuildNekoAnimatorSections(UIElement* parent, const NekoSectionHost& host);

} // namespace GameEngine::NekoAnimator
