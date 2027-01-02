// Adapted from uraimo/NeDO.cpp v0.7.1 (Apache-2.0, commit 9c7ebd77db4813e1cab2c1bc62444a0c8fe61644).
// See Packages/nedo-baker/Licenses/Apache-2.0.txt and NOTICE.
#pragma once
#include "core.hpp"
#include <nlohmann/json.hpp>

namespace GameEngine::NedoBaker::Upstream {

using Json = nlohmann::json;
Scene loadScene(const fs::path &path, Json &metadata);
void readCollider(Collider &c, const string &name, const Json &o, float radius);
U collisionFilter(const Json &object);
void readOptions(Scene &s, const Json &j);
} // namespace GameEngine::NedoBaker::Upstream
