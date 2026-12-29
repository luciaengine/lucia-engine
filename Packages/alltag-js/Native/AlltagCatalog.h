#pragma once

#include "AlltagCatalogData.h"
#include "AlltagTypes.h"

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace GameEngine::AlltagJs
{

std::size_t GetCatalogCount() noexcept;
const AlltagCatalogEntry& GetCatalogEntry(std::size_t index) noexcept;
bool FindCatalogIndex(std::string_view kind, std::size_t& outIndex) noexcept;
const AlltagCatalogEntry* FindCatalogEntry(std::string_view kind) noexcept;

std::vector<std::size_t> GetCoreKindIndices();
std::vector<std::size_t> GetKindIndicesByFamily(AlltagFamily family);
std::vector<std::size_t> GetKindIndicesByCollection(std::string_view collection);
std::vector<std::size_t> GetAvailableKindIndices(const AlltagStyle& style = AlltagStyle{});

AlltagPlan PlanObject(std::string_view kind,
                      uint32_t seed = 1981u,
                      std::string_view id = {},
                      const AlltagStyle* styleOverride = nullptr);
AlltagPlan PlanObjectByIndex(std::size_t kindIndex,
                             uint32_t seed = 1981u,
                             std::string_view id = {},
                             const AlltagStyle* styleOverride = nullptr);

bool CheckPlan(const AlltagPlan& plan, std::string* outError = nullptr);

// Computes the soil/cargo heap profile for the wheelbarrow tray (0..75 L).
AlltagCargoLevel ComputeCargoLevel(float liters) noexcept;

// Intersects a free liquid surface with a cylindrical or tapered vessel.
AlltagWaterPlane ComputeWaterPlane(float bottomRadius,
                                   float topRadius,
                                   float baseY,
                                   float lipY,
                                   float capacityLiters,
                                   float fill,
                                   const Mathematics::Vector3& localUp) noexcept;

// Evaluates exact articulated rig frames, contacts, anchors, surfaces, and clearance boxes
// for all 41 core kinds and catalog-accurate descriptors for all 419 collection kinds.
AlltagObjectPose DescribeObject(const AlltagPlan& plan,
                                const AlltagRigidFrame& frame = AlltagRigidFrame::Identity());

} // namespace GameEngine::AlltagJs
