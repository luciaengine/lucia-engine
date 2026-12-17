#pragma once

namespace GameEngine
{

void RegisterGaussianSplatRendererInspector();
void RegisterUIDocumentInspector();
void RegisterProceduralWorldInspectors();
void RegisterPhysicsPolishInspectors();
void RegisterThreeppFeatureInspectors();

namespace Editor::SceneTools
{
void RegisterProceduralWorldGizmos();
void RegisterWorldSpaceUIGizmo();
} // namespace Editor::SceneTools

} // namespace GameEngine
