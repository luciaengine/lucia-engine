#pragma once

namespace GameEngine
{

struct InspectorContext;
class GUID;
void AddGeoloResolutionInspector(const InspectorContext& ctx, const GUID& guid);

// Registers the default MeshRenderer component inspector with InspectorRegistry.
void RegisterMeshRendererInspector();

} // namespace GameEngine


