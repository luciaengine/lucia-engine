#pragma once

namespace GameEngine::Components
{

// Marks an entity whose mesh draws in the OutlineEffect of every view whose volumes give one. Disable the component
// to remove the outline.
struct Outlined
{
    // @ge-tooltip Also outline the meshes of the entity's descendants, as one shape.
    bool IncludeDescendants = true;
};

} // namespace GameEngine::Components
