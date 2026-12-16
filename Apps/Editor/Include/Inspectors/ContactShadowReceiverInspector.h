#pragma once

#include <cstdint>

namespace GameEngine::Components
{
struct ContactShadowReceiver;
}

namespace GameEngine
{

enum class ContactShadowPreset : uint8_t
{
    Custom = 0,
    InteriorRoom,
    CourtyardPlaza,
    TabletopCloseUp,
};

/// Applies a curated footprint and texel density profile to a ContactShadowReceiver.
void ApplyContactShadowPreset(Components::ContactShadowReceiver& receiver, ContactShadowPreset preset);

/// Registers the Editor inspector with curated footprint presets and quick actions
/// for Components::ContactShadowReceiver.
void RegisterContactShadowReceiverInspector();

} // namespace GameEngine
