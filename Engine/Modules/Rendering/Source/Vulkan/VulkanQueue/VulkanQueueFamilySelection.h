#pragma once

#include <vulkan/vulkan.h>

#include <cstdint>
#include <span>
#include <string>

namespace GameEngine
{
namespace Rendering
{

// Queue-family indices resolved for one physical device. kInvalidQueueFamily means
// the device exposes no family dedicated to that role; callers substitute the
// graphics family, which always supports transfer operations and in practice also
// supports compute.
struct QueueFamilySelection
{
    static constexpr uint32_t kInvalidQueueFamily = VK_QUEUE_FAMILY_IGNORED;

    uint32_t Graphics = kInvalidQueueFamily;
    uint32_t Compute = kInvalidQueueFamily;
    uint32_t Transfer = kInvalidQueueFamily;
    uint32_t Present = kInvalidQueueFamily;
};

/// Resolves the graphics, async-compute and async-transfer families for a device.
///
/// Mixed graphics command lists prefer the first family with graphics and compute.
/// Presentation keeps the first graphics family. It also serves graphics when no
/// family supports both operations.
///
/// Transfer prefers a copy-only family, which may also support sparse binding and
/// protected operations. Without one it shares the async-compute family. When
/// neither exists, the device uses the graphics queue for copies.
/// Compute excludes graphics and fixed-function media or vision engines. Within
/// each role, fewer capability bits win, then the lowest family index.
///
/// Image copies must respect the selected family's minImageTransferGranularity.
/// Pure and free of Vulkan handles so the policy is unit-testable without a GPU
/// (see VulkanQueueFamilySelectionTests).
QueueFamilySelection SelectQueueFamilies(std::span<const VkQueueFamilyProperties> families);

/// Upload rectangles start at (0, 0) and may address a depth slice of a volume.
bool FitsUploadGranularity(VkExtent3D granularity, VkExtent3D mipExtent, VkExtent3D uploadExtent,
                           uint32_t zOffset, uint32_t blockDimension);

/// Renders one family's capabilities as "GRAPHICS|COMPUTE|TRANSFER|SPARSE", for logs.
/// Bits with no name are appended as hex so an unrecognised capability still shows up.
std::string DescribeQueueFlags(VkQueueFlags flags);

/// Renders a selection as "graphics=0 [GRAPHICS|COMPUTE|TRANSFER|SPARSE], compute=..., transfer=...",
/// so a device reports which engine it actually resolved each role to.
std::string DescribeQueueFamilySelection(const QueueFamilySelection& selection,
                                         std::span<const VkQueueFamilyProperties> families);

} // namespace Rendering
} // namespace GameEngine
