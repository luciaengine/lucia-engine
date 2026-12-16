#pragma once

#include "Assets/ParserRegistry.h"

namespace GameEngine
{

/// Asset parser for HTML and ES module scripts (.html, .htm, .js, .mjs) that extracts local
/// script, importmap, ES import/export, fetch(), and worker/URL asset dependencies for export.
class WebScriptAssetParser final : public AssetParser
{
  public:
    AssetType GetAssetType() const override { return AssetType::Script; }

    std::vector<std::string> GetSupportedExtensions() const override;

    AssetParseResult Parse(const AssetMetadata& metadata, AssetManager& assetManager) override;

    std::string GetName() const override { return "WebScriptAssetParser"; }

    int GetPriority() const override { return 100; }

    bool ExtractDependencies(const GUID& referrer,
                             const AssetMetadata& metadata,
                             DepEdgeSink& sink) const override;
};

} // namespace GameEngine
