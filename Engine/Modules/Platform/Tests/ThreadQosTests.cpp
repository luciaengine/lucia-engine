#include <gtest/gtest.h>

#include "Platform/ThreadQos.h"

#include <cstddef>
#include <cstdint>
#include <utility>
#include <vector>

using GameEngine::Platform::GetSystemPageSize;
using GameEngine::Platform::IsAlignedForHugePages;
using GameEngine::Platform::QosApplyResult;
using GameEngine::Platform::RequestTransparentHugePages;
using GameEngine::Platform::ScopedThreadQos;
using GameEngine::Platform::ThreadQosOptions;
using GameEngine::Platform::ThreadRole;

namespace
{

unsigned char* AlignPointerUp(std::vector<unsigned char>& storage, std::size_t alignment)
{
    const std::uintptr_t baseAddress = reinterpret_cast<std::uintptr_t>(storage.data());
    const std::size_t misalignment = static_cast<std::size_t>(baseAddress % alignment);
    const std::size_t offset = misalignment == 0u ? 0u : (alignment - misalignment);
    return storage.data() + offset;
}

} // namespace

TEST(ThreadQosTests, PageSizeIsNonZeroPowerOfTwo)
{
    const std::size_t pageSize = GetSystemPageSize();
    EXPECT_GT(pageSize, 0u);
    EXPECT_EQ(pageSize & (pageSize - 1u), 0u);
}

TEST(ThreadQosTests, AlignmentValidationRejectsInvalidPointersSizesAndPageSizes)
{
    constexpr std::size_t kPageSize = 4096u;
    std::vector<unsigned char> storage(kPageSize * 3u, 0u);
    unsigned char* alignedSlab = AlignPointerUp(storage, kPageSize);

    EXPECT_TRUE(IsAlignedForHugePages(alignedSlab, kPageSize, kPageSize));
    EXPECT_TRUE(IsAlignedForHugePages(alignedSlab, kPageSize * 2u, kPageSize));

    EXPECT_FALSE(IsAlignedForHugePages(nullptr, kPageSize, kPageSize));
    EXPECT_FALSE(IsAlignedForHugePages(alignedSlab, 0u, kPageSize));
    EXPECT_FALSE(IsAlignedForHugePages(alignedSlab, kPageSize, 0u));
    EXPECT_FALSE(IsAlignedForHugePages(alignedSlab, kPageSize, 3000u));
    EXPECT_FALSE(IsAlignedForHugePages(alignedSlab + 1u, kPageSize, kPageSize));
    EXPECT_FALSE(IsAlignedForHugePages(alignedSlab, kPageSize - 1u, kPageSize));
}

TEST(ThreadQosTests, RequestTransparentHugePagesRejectsNullZeroAndMisalignedSlabs)
{
    const std::size_t pageSize = GetSystemPageSize();
    std::vector<unsigned char> storage(pageSize * 3u, 0u);
    unsigned char* alignedSlab = AlignPointerUp(storage, pageSize);

    EXPECT_EQ(RequestTransparentHugePages(nullptr, pageSize), QosApplyResult::InvalidArgument);
    EXPECT_EQ(RequestTransparentHugePages(alignedSlab, 0u), QosApplyResult::InvalidArgument);
    EXPECT_EQ(RequestTransparentHugePages(alignedSlab + 1u, pageSize), QosApplyResult::InvalidArgument);
    EXPECT_EQ(RequestTransparentHugePages(alignedSlab, pageSize - 1u), QosApplyResult::InvalidArgument);

    const QosApplyResult alignedResult = RequestTransparentHugePages(alignedSlab, pageSize);
#if defined(__linux__) && !defined(__EMSCRIPTEN__)
    EXPECT_NE(alignedResult, QosApplyResult::InvalidArgument);
#else
    EXPECT_EQ(alignedResult, QosApplyResult::Unsupported);
#endif
}

TEST(ThreadQosTests, ScopedThreadQosApplyMoveAndReleaseAreSafe)
{
    ScopedThreadQos defaultHandle;
    EXPECT_FALSE(defaultHandle.IsActive());
    EXPECT_EQ(defaultHandle.GetResult(), QosApplyResult::Unsupported);
    defaultHandle.Release();

    ThreadQosOptions options;
    ScopedThreadQos applied = ScopedThreadQos::Apply(ThreadRole::Worker, options);
#if defined(__EMSCRIPTEN__)
    EXPECT_EQ(applied.GetResult(), QosApplyResult::Unsupported);
#else
    EXPECT_NE(applied.GetResult(), QosApplyResult::InvalidArgument);
#endif
    EXPECT_EQ(applied.GetRole(), ThreadRole::Worker);

    ScopedThreadQos moved = std::move(applied);
    EXPECT_FALSE(applied.IsActive());
    moved.Release();
    EXPECT_FALSE(moved.IsActive());
}
