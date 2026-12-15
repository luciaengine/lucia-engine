#include "Engine/PageResources/PageSkins.h"

#include "Engine/PageResources/PageErrors.h"

#include "ECSModules/Rendering/SkeletonStore.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <numeric>
#include <vector>

namespace GameEngine::PageResources
{

namespace
{

/// A vertex names its joints with 16-bit indices.
constexpr uint32_t kMaxJointCount = std::numeric_limits<uint16_t>::max() + 1u;
constexpr size_t kFloatsPerMatrix = 16;

void WriteIdentities(std::vector<float>& matrices, uint32_t count)
{
    matrices.assign(static_cast<size_t>(count) * kFloatsPerMatrix, 0.0f);
    for (uint32_t i = 0; i < count; ++i)
        for (size_t diagonal = 0; diagonal < 4; ++diagonal)
            matrices[i * kFloatsPerMatrix + diagonal * 5] = 1.0f;
}

} // namespace

uint32_t PageSkins::SkeletonFor(uint32_t jointCount)
{
    if (const uint32_t* skeletonId = m_Skeletons.Find(jointCount))
        return *skeletonId;
    auto& store = Engine::Renderer::SkeletonStore::Instance();
    const uint32_t skeletonId = store.CreateSkeleton(jointCount);
    Animation::SkeletonData* skeleton = store.Get(skeletonId);
    WriteIdentities(skeleton->BindPose, jointCount);
    WriteIdentities(skeleton->InverseBind, jointCount);
    WriteIdentities(skeleton->RestLocalMatrix, jointCount);
    skeleton->RestTranslation.assign(static_cast<size_t>(jointCount) * 3, 0.0f);
    skeleton->RestScale.assign(static_cast<size_t>(jointCount) * 3, 1.0f);
    skeleton->RestRotation.assign(static_cast<size_t>(jointCount) * 4, 0.0f);
    for (uint32_t joint = 0; joint < jointCount; ++joint)
        skeleton->RestRotation[joint * 4 + 3] = 1.0f;
    skeleton->SkinJointCount = jointCount;
    skeleton->JointNodes.resize(jointCount);
    std::iota(skeleton->JointNodes.begin(), skeleton->JointNodes.end(), 0u);
    skeleton->ComputeTopologicalSort();
    store.SkeletonWritten(skeletonId);
    m_Skeletons.InsertOrAssign(jointCount, skeletonId);
    return skeletonId;
}

uint32_t PageSkins::Create(uint32_t jointCount, std::string_view call)
{
    if (jointCount == 0 || jointCount > kMaxJointCount)
    {
        SetLastError("{}: a skin has 1 to {} joints (got {}).", call, kMaxJointCount, jointCount);
        return 0;
    }
    PageSkin skin;
    skin.SkeletonId = SkeletonFor(jointCount);
    skin.RuntimeId = Engine::Renderer::SkeletonStore::Instance().CreateRuntime(skin.SkeletonId);
    skin.JointCount = jointCount;
    if (skin.RuntimeId == 0)
    {
        SetLastError("{}: the skeleton store could not make a runtime for {} joints.", call, jointCount);
        return 0;
    }
    const uint32_t handle = m_NextHandle++;
    m_Skins.InsertOrAssign(handle, skin);
    return handle;
}

bool PageSkins::Destroy(uint32_t handle, std::string_view call)
{
    const PageSkin* skin = Find(handle, call);
    if (!skin)
        return false;
    Engine::Renderer::SkeletonStore::Instance().ReleaseRuntime(skin->RuntimeId);
    m_Skins.Erase(handle);
    return true;
}

bool PageSkins::SetPose(uint32_t handle, const float* matrices, uint32_t jointCount, std::string_view call)
{
    const PageSkin* skin = Find(handle, call);
    if (!skin)
        return false;
    if (!matrices || jointCount != skin->JointCount)
    {
        SetLastError("{}: skin {} needs the matrices of its {} joints (got {}).", call, handle, skin->JointCount,
                     matrices ? jointCount : 0u);
        return false;
    }
    const size_t valueCount = static_cast<size_t>(jointCount) * kFloatsPerMatrix;
    if (!std::all_of(matrices, matrices + valueCount, [](float value) { return std::isfinite(value); }))
    {
        SetLastError("{}: a skin matrix value is not finite.", call);
        return false;
    }
    auto* runtime = Engine::Renderer::SkeletonStore::Instance().GetRuntime(skin->RuntimeId);
    if (!runtime)
    {
        SetLastError("{}: the skeleton store no longer holds the runtime of skin {}.", call, handle);
        return false;
    }
    runtime->CompactSkinMatrices.assign(matrices, matrices + valueCount);
    runtime->ExternalPoseActive = true;
    return true;
}

const PageSkin* PageSkins::Find(uint32_t handle, std::string_view call) const
{
    if (const PageSkin* skin = m_Skins.Find(handle))
        return skin;
    SetLastError("{}: {} is not a live skin handle.", call, handle);
    return nullptr;
}

void PageSkins::Clear()
{
    auto& store = Engine::Renderer::SkeletonStore::Instance();
    for (const auto& [handle, skin] : m_Skins)
        store.ReleaseRuntime(skin.RuntimeId);
    m_Skins.Clear();
}

} // namespace GameEngine::PageResources
