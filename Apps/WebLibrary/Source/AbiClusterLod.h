#pragma once

namespace GameEngine::WebLibrary
{

/// Releases every ClusterLOD streaming asset handle and its resident pages (at shutdown).
void DropPageClusterLod();

} // namespace GameEngine::WebLibrary
