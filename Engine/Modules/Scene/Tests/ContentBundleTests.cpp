#include "AssetRuntime/ContentBundle.h"

#include <gtest/gtest.h>

using namespace GameEngine;
using namespace GameEngine::Assets;

TEST(ContentBundleTests, PackUnpackTamperRejectPrecedenceAndCrashGuard)
{
    BundleManifest m1{"dlc_arena", 1, {"base"}, {}};
    std::vector<uint8> v1Archive;
    ASSERT_TRUE(ContentBundleCodec::Pack(m1, {{"levels/arena.scene", {'v', '1'}}}, v1Archive));

    BundleManifest m2{"dlc_arena", 2, {"base"}, {}};
    std::vector<uint8> v2Archive;
    ASSERT_TRUE(ContentBundleCodec::Pack(m2, {{"levels/arena.scene", {'v', '2'}}}, v2Archive));

    // Tamper check must fail.
    std::vector<uint8> tampered = v2Archive;
    tampered.back() ^= 0xFFu;
    MountedBundle bad{};
    EXPECT_FALSE(ContentBundleCodec::Unpack(tampered, bad));

    MountedBundle b1{}, b2{};
    ASSERT_TRUE(ContentBundleCodec::Unpack(v1Archive, b1));
    ASSERT_TRUE(ContentBundleCodec::Unpack(v2Archive, b2));

    ContentBundleRegistry reg;
    BundleCrashGuard guard;
    // Mount newer first, then older — newer must still win.
    ASSERT_TRUE(reg.Mount(std::move(b2), &guard));
    ASSERT_TRUE(reg.Mount(std::move(b1), &guard));
    const auto* resolved = reg.ResolveAsset("levels/arena.scene");
    ASSERT_NE(resolved, nullptr);
    ASSERT_EQ(resolved->size(), 2u);
    EXPECT_EQ((*resolved)[1], '2');
    EXPECT_FALSE(reg.AreDependenciesSatisfied("dlc_arena"));

    // Two consecutive startup failures quarantine the bundle.
    guard.BeginStartup("dlc_arena");
    EXPECT_FALSE(guard.IsQuarantined("dlc_arena"));
    guard.BeginStartup("dlc_arena");
    EXPECT_TRUE(guard.IsQuarantined("dlc_arena"));
    MountedBundle b3{};
    ASSERT_TRUE(ContentBundleCodec::Unpack(v2Archive, b3));
    EXPECT_FALSE(reg.Mount(std::move(b3), &guard));
}
