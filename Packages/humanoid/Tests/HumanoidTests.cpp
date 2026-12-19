#include "CharacterDocument.h"
#include "StarterRig.h"

#include "Assets/ModelAsset.h"

#include <gtest/gtest.h>

namespace GameEngine::Humanoid
{
TEST(Humanoid, StarterImportsWithSkinClipAndEditableWeights)
{
    auto source = MakeStarterRig();
    CharacterDocument edited;
    std::string error;
    ASSERT_TRUE(edited.Open(source.Encode(), error)) << error;
    edited.Model["meshes"][0]["weights"][0] = 0.6f;
    edited.Model["materials"][0]["pbrMetallicRoughness"]["baseColorFactor"][0] = 0.25f;
    const auto bytes = edited.Encode();
    CharacterDocument reopened;
    ASSERT_TRUE(reopened.Open(bytes, error)) << error;
    EXPECT_EQ(reopened.Binary, source.Binary);
    EXPECT_EQ(reopened.Model, edited.Model);
    ModelAsset asset(GUID::Generate(), "Character.glb");
    ASSERT_TRUE(asset.LoadFromData({reinterpret_cast<const uint8*>(bytes.data()), bytes.size()})) << asset.GetLoadFailure();
    ASSERT_FALSE(asset.GetMeshes().empty());
    for (const auto& mesh : asset.GetMeshes())
        EXPECT_TRUE(mesh.IsSkinned());
    ASSERT_FALSE(asset.GetMeshes()[0].MorphTargetDefaultWeights.empty());
    EXPECT_FLOAT_EQ(asset.GetMeshes()[0].MorphTargetDefaultWeights[0], 0.6f);
    ASSERT_FALSE(asset.GetAnimationNames().empty());
    EXPECT_EQ(asset.GetAnimationNames()[0], "Idle");
}

TEST(Humanoid, RefusesIncompleteOrExternalAssetsAndKeepsCurrentCharacter)
{
    auto document = MakeStarterRig();
    const auto original = document.Encode();
    std::string error;
    EXPECT_FALSE(document.Open("glTF", error));
    EXPECT_FALSE(document.Open(original.substr(0, original.size() - 1), error));
    auto other = document;
    other.Model["images"] = {{{"uri", "../skin.png"}}};
    EXPECT_FALSE(document.Open(other.Encode(), error));
    EXPECT_EQ(document.Encode(), original);
}
}
