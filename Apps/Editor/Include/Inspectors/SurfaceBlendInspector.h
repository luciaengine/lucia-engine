#pragma once

namespace GameEngine
{

/// Registers the custom Inspector for Components::SurfaceBlend.
void RegisterSurfaceBlendInspector();

/// Registers the custom Inspector for Components::SurfaceBlendEffect (PostProcessVolume).
void RegisterSurfaceBlendEffectInspector();

/// Registers the custom Inspector for Components::SurfaceBlendBridge (procedural blend-zone geometry).
void RegisterSurfaceBlendBridgeInspector();

} // namespace GameEngine
