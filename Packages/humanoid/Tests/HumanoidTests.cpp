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

TEST(Humanoid, StarterBakesTheAuthoredShapeAndRestoresControls)
{
    StarterSettings settings;
    settings.Skirt = true;
    auto source = MakeStarterRig(settings);
    auto& meshes = source.Model["meshes"];
    meshes[0]["weights"] = {.6f};
    meshes.back()["weights"] = {.75f, .5f};
    const auto bytes = BakeStarter(source, settings).Encode();
    ModelAsset asset(GUID::Generate(), "Sunset.glb");
    ASSERT_TRUE(asset.LoadFromData({reinterpret_cast<const uint8*>(bytes.data()), bytes.size()}));
    for (const auto& mesh : asset.GetMeshes())
        for (float weight : mesh.MorphTargetDefaultWeights)
            EXPECT_EQ(weight, 0.f);

    ModelAsset original(GUID::Generate(), "Starter.glb");
    const auto raw = source.Encode();
    ASSERT_TRUE(original.LoadFromData({reinterpret_cast<const uint8*>(raw.data()), raw.size()}));
    for (size_t i : {size_t{0}, meshes.size() - 1})
    {
        const auto& base = original.GetMeshes()[i];
        const auto& weights = base.MorphTargetDefaultWeights;
        const Mesh expected = CreateMorphedMesh(base, weights.data(), static_cast<uint32>(weights.size()));
        const auto& baked = asset.GetMeshes()[i];
        ASSERT_EQ(expected.Vertices.size(), baked.Vertices.size());
        for (size_t j = 0; j < baked.Vertices.size(); ++j)
            for (int axis = 0; axis < 3; ++axis)
                EXPECT_NEAR(baked.Vertices[j].Position[axis], expected.Vertices[j].Position[axis], .00001f);
    }
    CharacterDocument reopened;
    std::string error;
    ASSERT_TRUE(reopened.Open(bytes, error));
    ASSERT_TRUE(ReadStarterSettings(reopened, settings));
    EXPECT_EQ(reopened.Model["meshes"], meshes);
    EXPECT_EQ(BakeStarter(reopened, settings).Encode(), bytes);
}

TEST(Humanoid, FringeLengthKeepsRootsFixedAndMovesTips)
{
    const auto bytes = MakeStarterRig().Encode();
    ModelAsset asset(GUID::Generate(), "Starter.glb");
    ASSERT_TRUE(asset.LoadFromData({reinterpret_cast<const uint8*>(bytes.data()), bytes.size()}));
    for (const auto& mesh : asset.GetMeshes())
    {
        if (mesh.Name != "Fringe")
            continue;
        ASSERT_EQ(mesh.MorphTargets.size(), 1u);
        EXPECT_EQ(mesh.MorphTargets.front().Name, "Length");
        const float full = 1.f;
        const Mesh longer = CreateMorphedMesh(mesh, &full, 1);
        ASSERT_FALSE(longer.Vertices.empty());
        EXPECT_FLOAT_EQ(longer.Vertices.front().Position[1], mesh.Vertices.front().Position[1]);
        EXPECT_NEAR(longer.Vertices.back().Position[1], mesh.Vertices.back().Position[1] - .055f, .00001f);
        return;
    }
    FAIL() << "Starter has no fringe mesh";
}

TEST(Humanoid, GarmentAndMotionSettingsRoundTrip)
{
    StarterSettings motion;
    motion.Duration = 4.f;
    motion.Sway = 12.f;
    motion.Skirt = true;
    const auto source = MakeStarterRig(motion);
    CharacterDocument reopened;
    std::string error;
    ASSERT_TRUE(reopened.Open(source.Encode(), error)) << error;
    StarterSettings restored;
    ASSERT_TRUE(ReadStarterSettings(reopened, restored));
    EXPECT_EQ(restored.Duration, motion.Duration);
    EXPECT_EQ(restored.Sway, motion.Sway);
    EXPECT_TRUE(restored.Skirt);
    const auto& skirt = reopened.Model["meshes"].back();
    EXPECT_EQ(skirt["name"], "Skirt");
    EXPECT_EQ(skirt["primitives"][0]["targets"].size(), 2u);
    EXPECT_EQ(reopened.Model["animations"][0]["channels"].size(), 2u);
    reopened.Binary.back() ^= 1;
    EXPECT_FALSE(ReadStarterSettings(reopened, restored));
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
