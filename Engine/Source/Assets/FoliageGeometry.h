#pragma once

#include "Assets/ModelAsset.h"

namespace GameEngine {

class AssetManager;

namespace Image {
template<typename Sample> struct PixelImage;
}

// Writes new geometry only on success. The input retains its material and source placement.
bool CutFoliageMesh(const Mesh& source, const ImportedMaterialData& material,
                    const Image::PixelImage<uint8>& albedo, Mesh& geometry);

// All primitives using a source material must convert before its alpha test can be removed.
uint32 CutFoliageGeometry(Vector<Mesh>& meshes, Vector<ImportedMaterialData>& materials,
                          const Vector<EmbeddedImage>& images, AssetManager* assets,
                          const std::filesystem::path& path);

} // namespace GameEngine
