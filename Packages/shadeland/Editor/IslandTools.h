#pragma once

#include "Island.h"
#include "InspectorRegistry.h"

namespace GameEngine::Shadeland
{
inline constexpr const char* kToolId = "shadeland";
inline constexpr const char* kIcon = "shadeland:Icons/island.svg";

void BuildInspector(const InspectorContext& context);
void BuildOceanInspector(const InspectorContext& context);
void BuildSkyInspector(const InspectorContext& context);
void RegisterTools();
void CommitStroke(const InspectorContext& context, uint64_t revision);
void AddBrushControls(UIElement* parent);
}
