#include "CreatorSession/CreatorPins.h"
#include "CreatorSession/CreatorReferences.h"
#include "CreatorSession/CreatorSessionState.h"
#include "Assets/MaterialAsset.h"
#include "Components/Name.h"
#include "Components/Rendering/MeshRenderer.h"
#include "Components/Rendering/Sprite2D.h"
#include "Components/SceneEntityTag.h"
#include "Components/Transform.h"
#include "ECS/ECSTemplates.h"
#include "GameView/GameImage.h"
#include "GameView/GamePicture.h"

#include "TestTempDir.h"

#include <fstream>
#include <limits>
#include <gtest/gtest.h>

namespace GameEngine::CreatorSession
{
namespace
{
TEST(CreatorPins, PlacingAnImageIsOneReversibleStepAndKeepingItRecreatesOnlyAuthoredData)
{
    ECS::World world;
    Editor::UndoRedoService undo;
    auto events = std::make_shared<Editor::GameFieldEdit::Replays>();
    Editor::GameImage image;
    image.Name = "South pier";
    image.Identity = GUID::Generate();
    image.Texture = GUID::Generate();
    image.TextureWidth = 800;
    image.Frame = {{1123456.789012, 3.75, -5}, {}, 4.0f, 3.0f, true};
    const auto entity = image.Place(world, undo, nullptr, events);
    ASSERT_TRUE(world.IsValid(entity));
    EXPECT_EQ(undo.GetUndoCount(), 1u);
    EXPECT_TRUE(events->Events.empty());
    const auto* sprite = world.GetComponent<Components::Sprite2D>(entity);
    ASSERT_NE(sprite, nullptr);
    EXPECT_EQ(sprite->Texture.ToGuid(), image.Texture);
    EXPECT_FLOAT_EQ(sprite->PixelsPerUnit, 200.0f);
    undo.Undo();
    EXPECT_FALSE(world.IsValid(entity));
    ASSERT_EQ(events->Events.size(), 1u);
    EXPECT_TRUE(events->Events.front().Undo);
    undo.Redo();
    ASSERT_TRUE(world.IsValid(entity));
    EXPECT_EQ(world.GetComponent<Components::Name>(entity)->View(), "South pier");
    EXPECT_EQ(world.GetComponent<Components::Transform>(entity)->Position.X, image.Frame.Center.X);
    ASSERT_EQ(events->Events.size(), 2u);
    EXPECT_FALSE(events->Events.back().Undo);
    EXPECT_EQ(events->Events.back().Gesture, image.Identity.ToCompactString());

    auto changes = undo.DetachHistory().Graph.TakeActiveCommands();
    ASSERT_EQ(changes.size(), 1u);
    world.DestroyEntityImmediate(entity);
    const auto other = world.CreateHandle(Components::Name{"Other"});
    events->Events.clear();
    events->Reviewing = true;
    undo.Execute(std::move(changes[0]));
    ASSERT_EQ(events->Events.size(), 1u);
    const auto kept = events->Events.front().Entity;
    ASSERT_TRUE(world.IsValid(kept));
    EXPECT_EQ(world.GetComponent<Components::SceneEntityTag>(kept)->View(), image.Identity.ToCompactString());
    EXPECT_FLOAT_EQ(world.GetComponent<Components::Sprite2D>(kept)->PixelsPerUnit, 200.0f);
    undo.Undo();
    EXPECT_FALSE(world.IsValid(kept));
    EXPECT_EQ(world.GetComponent<Components::Name>(other)->View(), "Other");
    image.Frame.Sprite = false;
    EXPECT_FALSE(image.Place(world, undo, nullptr, events).IsValid());
    image.Material = GUID::Generate();
    image.Identity = GUID::Generate();
    const auto card = image.Place(world, undo, nullptr, events);
    ASSERT_TRUE(world.IsValid(card));
    const auto* mesh = world.GetComponent<Components::MeshRenderer>(card);
    ASSERT_NE(mesh, nullptr);
    EXPECT_EQ(mesh->materialAssetGuid.ToGuid(), image.Material);
    EXPECT_FLOAT_EQ(world.GetComponent<Components::Transform>(card)->GetScale().z, image.Frame.Height);
    world.GetComponentForWrite<Components::SceneEntityTag>(card)->value[0] = '!';
    undo.Undo();
    EXPECT_TRUE(world.IsValid(card));
}

TEST(CreatorPins, GameImageStandsOnThePickedPointWithItsTopRowUp)
{
    Editor::GamePicture picture;
    picture.Rotation = Mathematics::Quaternion::FromAxisAngle({1, 0, 0}, 0.6f);
    Mathematics::WorldPosition base{1391289.82, 6.498227, -2223999.33};
    auto frame = picture.FitImage(base, 2.4f, 1600, 900);
    ASSERT_TRUE(frame);
    const auto bottom = frame->Center + frame->Rotation.Rotate({0, 0, -frame->Height * 0.5f});
    EXPECT_NEAR(bottom.X, base.X, 1e-6);
    EXPECT_NEAR(bottom.Y, base.Y, 1e-6);
    EXPECT_NEAR(bottom.Z, base.Z, 1e-6);
    const auto local = picture.Rotation.Conjugated() * frame->Rotation;
    EXPECT_GT(local.Rotate({0, 0, 1}).y, 0.999f);
    EXPECT_GT(local.Rotate({1, 0, 0}).x, 0.999f);
    EXPECT_LT(local.Rotate({0, 1, 0}).z, -0.999f);
    EXPECT_FLOAT_EQ(frame->Width, 2.4f);
    EXPECT_FLOAT_EQ(frame->Height, 1.35f);
    picture.Orthographic = true;
    frame = picture.FitImage(base, 3.2f, 800, 1200);
    ASSERT_TRUE(frame);
    EXPECT_EQ(frame->Center.Y, base.Y);
    EXPECT_EQ(frame->Center.Z, base.Z);
    EXPECT_FLOAT_EQ(frame->Height, 4.8f);
    EXPECT_GT(frame->Rotation.Rotate({0, 1, 0}).y, 0.999f);
    EXPECT_FALSE(picture.FitImage(base, 0, 20, 20));
    EXPECT_FALSE(picture.FitImage(base, 1, 0, 20));
    EXPECT_FALSE(picture.FitImage(base, 1, 20, 0));
    EXPECT_FALSE(picture.FitImage(base, std::numeric_limits<float>::infinity(), 10, 10));
}

TEST(CreatorPins, AnImagePreviewKeepsItsSizeAcrossThePictureEdgeAndSitsOnItsAnchor)
{
    Editor::GamePicture picture;
    picture.Orthographic = true;
    picture.EyeToClip = Mathematics::Matrix4x4(glm::orthoLH_ZO(-5.0f, 5.0f, -3.0f, 3.0f, 50.0f, 0.0f));
    picture.Offset = {0.25f, 0};
    picture.Extent = {0.5f, 1};
    auto image = picture.FitImage({-4.9, 0, 5}, 2, 200, 300);
    ASSERT_TRUE(image);
    auto bounds = picture.ProjectImage(*image);
    ASSERT_TRUE(bounds);
    EXPECT_NEAR(bounds->X, 0.205f, 0.00001f);
    EXPECT_NEAR(bounds->Y, 0.25f, 0.00001f);
    EXPECT_NEAR(bounds->Width, 0.1f, 0.00001f);
    EXPECT_NEAR(bounds->Height, 0.5f, 0.00001f);
    image->Center.Z = -1;
    EXPECT_FALSE(picture.ProjectImage(*image));

    picture.Orthographic = false;
    picture.EyeToClip = Mathematics::Matrix4x4::PerspectiveReverseZ(1.0f, 1.8f, 0.1f, 500.0f);
    const Mathematics::WorldPosition anchor{1, -2, 10};
    image = picture.FitImage(anchor, 3, 300, 240);
    const auto base = picture.Project(anchor);
    ASSERT_TRUE(image && base);
    bounds = picture.ProjectImage(*image);
    ASSERT_TRUE(bounds);
    EXPECT_NEAR(bounds->X + bounds->Width * 0.5f, base->x, 0.00001f);
    EXPECT_NEAR(bounds->Y + bounds->Height, base->y, 0.00001f);
}

TEST(CreatorPins, OnlyExplicitGamePlacementPublishesAnImageAndNeverOverwritesAnEdit)
{
    namespace fs = std::filesystem;
    TestUtils::ScopedTempDir temp(TestUtils::MakeUniqueTempDirectory("StudioGameImages"));
    const auto& root = temp.Path();
    const auto digest = References::SaveBytes(root, "first");
    ASSERT_FALSE(digest.empty());
    EXPECT_FALSE(fs::exists(root / "Assets"));
    EXPECT_FALSE(References::StoreImage(root, "report.pdf", "first"));
    EXPECT_FALSE(References::StoreImage(root, "../away.png", "first"));
    EXPECT_FALSE(References::StoreImage(root, "pier.png", ""));
    const auto image = References::StoreImage(root, "pier.PNG", "first");
    ASSERT_TRUE(image);
    EXPECT_EQ(image->Digest, digest);
    EXPECT_EQ(image->Path, root / "Assets" / "Studio" / (digest + ".png"));
    const auto copy = References::StoreImage(root, "other.png", "first");
    ASSERT_TRUE(copy);
    EXPECT_EQ(copy->Path, image->Path);
    std::ofstream(image->Path) << "edits";
    EXPECT_FALSE(References::StoreImage(root, "pier.PNG", "first"));
    std::string read;
    std::ifstream(image->Path) >> read;
    EXPECT_EQ(read, "edits");
    const auto used = References::StoreImage(root, "pier.png", "edits", image->Path);
    ASSERT_TRUE(used);
    EXPECT_EQ(used->Path, image->Path);
    EXPECT_NE(used->Digest, digest);
    const auto newer = References::StoreImage(root, "pier.png", "edited picture", image->Path);
    ASSERT_TRUE(newer);
    EXPECT_NE(newer->Path, image->Path);
    std::error_code ec;
    fs::create_directory_symlink(root / "Assets", root / "Link", ec);
    if (!ec)
    {
        fs::create_directory(root / "Other");
        fs::create_directory_symlink(root / "Assets", root / "Other" / "Assets");
        EXPECT_FALSE(References::StoreImage(root / "Other", "pier.png", "other data"));
    }
}

TEST(CreatorPins, ImportedGameImageMaterialsKeepTheSourcePathAndTheRegisteredTexture)
{
    TestUtils::ScopedTempDir temp(TestUtils::MakeUniqueTempDirectory("StudioGameMaterial"));
    const auto texture = GUID::Generate();
    const auto material = References::StoreImageMaterial(temp.Path(), texture, "Studio/Pier.png", true);
    ASSERT_TRUE(material);
    MaterialAsset asset(GUID::Generate(), material->Path);
    ASSERT_TRUE(asset.Load());
    const auto& document = asset.GetDocument();
    EXPECT_EQ(document.textures.at("albedoMap"), texture.ToString());
    EXPECT_EQ(document.texturePaths.at("albedoMap"), "Studio/Pier.png");
    EXPECT_EQ(document.alphaMode, MaterialAlphaMode::Blend);
    ASSERT_TRUE(document.textures.contains("emissiveMap"));
    EXPECT_EQ(document.textures.at("emissiveMap"), texture.ToString());
    EXPECT_EQ(document.texturePaths.at("emissiveMap"), "Studio/Pier.png");
    EXPECT_FLOAT_EQ(std::get<float>(document.properties.at("emissiveExposureWeight")), 0.0f);
    EXPECT_GT(std::get<float>(document.properties.at("emissionLuminance")), 0.0f);
    EXPECT_FALSE(References::StoreImageMaterial(temp.Path(), {}, "Studio/Pier.png", false));
    const auto solid = References::StoreImageMaterial(temp.Path(), texture, "Studio/Pier.png", false);
    ASSERT_TRUE(solid);
    EXPECT_NE(solid->Path, material->Path);
}

TEST(CreatorPins, PlacementIgnoresBarsAndReprojectsAtTheOriginalGamePosition)
{
    Editor::GamePicture picture;
    picture.Eye = {1567890.12, -752214.35, 1229517.44};
    picture.EyeToClip = Mathematics::Matrix4x4::PerspectiveReverseZ(1.0f, 1.8f, 0.1f, 500.0f);
    picture.Offset = {0, 0.125f};
    picture.Extent = {1, 0.75f};
    EXPECT_FALSE(picture.ToRay({0.5f, 0.1f}));
    EXPECT_FALSE(picture.ToRay({0.5f, 0.875f}));
    EXPECT_FALSE(picture.ToRay({-0.1f, 0.8f}));
    EXPECT_FALSE(picture.ToRay({0.5f, std::numeric_limits<float>::quiet_NaN()}));
    const auto ray = picture.ToRay({0.74f, 0.28f});
    ASSERT_TRUE(ray);
    const auto location = ray->Origin + ray->Direction * 5.0f;
    const auto point = picture.Project(location);
    ASSERT_TRUE(point);
    EXPECT_NEAR(point->x, 0.74f, 0.00001f);
    EXPECT_NEAR(point->y, 0.28f, 0.00001f);
    picture.Eye.X += 1.0;
    const auto moved = picture.Project(location);
    ASSERT_TRUE(moved);
    EXPECT_LT(moved->x, point->x);
    EXPECT_FALSE(picture.Project({picture.Eye.X, picture.Eye.Y, picture.Eye.Z - 2}));
    EXPECT_FALSE(picture.Project({picture.Eye.X, picture.Eye.Y, picture.Eye.Z + 510}));
}

TEST(CreatorPins, OrthographicPinsUseTheVisiblePictureAndExcludeClippedPoints)
{
    Editor::GamePicture picture;
    picture.EyeToClip = Mathematics::Matrix4x4(glm::orthoLH_ZO(-5.0f, 5.0f, -3.0f, 3.0f, 50.0f, 0.0f));
    picture.Offset = {0.25f, 0};
    picture.Extent = {0.5f, 1};
    auto ray = picture.ToRay({0.375f, 0.75f});
    ASSERT_TRUE(ray);
    EXPECT_NEAR(ray->Origin.X, -2.5, 0.00001);
    EXPECT_NEAR(ray->Origin.Y, -1.5, 0.00001);
    EXPECT_GT(ray->Direction.z, 0.99f);
    EXPECT_FALSE(picture.Project({5.2, 0, 15}));
    EXPECT_FALSE(picture.Project({0, 0, -1}));
    auto point = picture.Project({-2.5, -1.5, 4});
    ASSERT_TRUE(point);
    EXPECT_NEAR(point->x, 0.375f, 0.00001f);
    EXPECT_NEAR(point->y, 0.75f, 0.00001f);
}

TEST(CreatorPins, PixelPerfectCropSkipsTheGuardTexelsAndTracksTheCameraRemainder)
{
    Editor::GamePicture picture;
    picture.EyeToClip = Mathematics::Matrix4x4(glm::orthoLH_ZO(-51.0f, 51.0f, -21.0f, 21.0f, 50.0f, 0.0f));
    picture.Crop(102, 42, {1.25f, 0.8f}, 100, 40);
    const auto center = picture.ToRay({0.5f, 0.5f});
    ASSERT_TRUE(center);
    EXPECT_NEAR(center->Origin.X, 0.25, 0.00001);
    EXPECT_NEAR(center->Origin.Y, 0.20, 0.00001);
    EXPECT_FALSE(picture.Project({-50, 0, 3}));
}

TEST(CreatorPins, PinChangesSurvivePlayAndRestartWithoutAlteringTheGame)
{
    TestUtils::ScopedTempDir temp(TestUtils::MakeUniqueTempDirectory("StudioPinJournal"));
    const auto path = temp.Path() / "session.jsonl";
    CreatorSession session;
    session.AttachJournalPath(path);
    session.BeginSession(1);
    ReviewPin draft;
    draft.Scene = "Assets/Scenes/Harbor.scene";
    draft.Position = {1214233.04, 42.6, -2900084.03};
    draft.Frame = 810;
    draft.Author = "Lin";
    draft.Text = "Use the third diagram for the top window.";
    draft.File = "Lantern study.pdf";
    draft.Page = 7;
    draft.Digest = References::SaveBytes(temp.Path(), "%PDF-1.6 original");
    ASSERT_EQ(draft.Digest.size(), 64u);
    draft.Task = true;
    const auto original = Pins::Place(session, draft, "Game View");
    ASSERT_FALSE(original.empty());
    EXPECT_TRUE(Pins::ForScene(session.Timeline(), "Assets/Scenes/Cave.scene").empty());
    auto pins = Pins::ForScene(session.Timeline(), draft.Scene);
    ASSERT_EQ(pins.size(), 1u);
    EXPECT_EQ(pins[0].Position, draft.Position);
    EXPECT_EQ(pins[0].File, draft.File);
    EXPECT_EQ(pins[0].Page, 7);
    EXPECT_TRUE(pins[0].Task);
    const auto answer = Pins::Change(session, pins[0], Pins::Action::Reply, "Al", "I moved it up.");
    ASSERT_FALSE(answer.empty());
    EXPECT_TRUE(Pins::Change(session, pins[0], Pins::Action::Remove, "Lin").empty());
    const Mathematics::WorldPosition higher{draft.Position.X, 44.06, draft.Position.Z};
    auto change = [&](Pins::Action action) {
        const auto current = Pins::ForScene(session.Timeline(), draft.Scene);
        ASSERT_EQ(current.size(), 1u);
        EXPECT_FALSE(Pins::Change(session, current[0], action, "Lin", {}, higher, 822).empty());
    };
    change(Pins::Action::Move);
    change(Pins::Action::Resolve);
    change(Pins::Action::Remove);
    ASSERT_TRUE(Pins::ForScene(session.Timeline(), draft.Scene).front().Removed);
    change(Pins::Action::Restore);

    CreatorSession reopened;
    reopened.AttachJournalPath(path);
    reopened.BeginSession(2);
    pins = Pins::ForScene(reopened.Timeline(), draft.Scene);
    ASSERT_EQ(pins.size(), 1u);
    EXPECT_EQ(pins[0].Id, original);
    EXPECT_EQ(pins[0].Position, higher);
    EXPECT_EQ(pins[0].Author, "Lin");
    EXPECT_EQ(pins[0].Frame, 822u);
    EXPECT_TRUE(pins[0].Resolved);
    EXPECT_FALSE(pins[0].Removed);
    EXPECT_EQ(pins[0].Replies, std::vector<std::string>{answer});
    ASSERT_NE(reopened.Timeline().Find(answer), nullptr);
    EXPECT_EQ(reopened.Timeline().Find(answer)->Author, "Al");
    EXPECT_EQ(reopened.Timeline().Find(answer)->Parent, original);
    EXPECT_EQ(reopened.Pointers().DocumentRevision, 0u);
}

TEST(CreatorPins, VideoFramesAndTheirTimesStayWithTheOriginalAfterAReopen)
{
    TestUtils::ScopedTempDir temp(TestUtils::MakeUniqueTempDirectory("StudioVideo"));
    const auto path = temp.Path() / "session.jsonl";
    CreatorSession session;
    session.AttachJournalPath(path);
    session.BeginSession(1);
    ReviewPin draft;
    draft.Scene = "Assets/Scenes/Beach.scene";
    draft.Author = "Rosa";
    draft.File = "Arrival.mp4";
    draft.Digest = References::SaveBytes(temp.Path(), "clip");
    draft.Preview = References::SaveBytes(temp.Path(), "contact sheet");
    draft.FrameTimesMs = {20, 200, 580, 820, 940, 1130};
    ASSERT_FALSE(Pins::Place(session, draft, "Game View").empty());
    CreatorSession reopened;
    reopened.AttachJournalPath(path);
    reopened.BeginSession(2);
    const auto pins = Pins::ForScene(reopened.Timeline(), draft.Scene);
    ASSERT_EQ(pins.size(), 1u);
    EXPECT_EQ(pins[0].Digest, draft.Digest);
    EXPECT_EQ(pins[0].Preview, draft.Preview);
    EXPECT_EQ(pins[0].FrameTimesMs, draft.FrameTimesMs);
    draft.FrameTimesMs[0] = 900;
    EXPECT_TRUE(Pins::Place(session, draft, "Game View").empty());
    draft.FrameTimesMs = {};
    draft.Preview = "unknown";
    EXPECT_TRUE(Pins::Place(session, draft, "Game View").empty());
}

TEST(CreatorPins, AttachmentBytesAreImmutableAndVerifiedBeforeDisplay)
{
    TestUtils::ScopedTempDir temp(TestUtils::MakeUniqueTempDirectory("StudioPins"));
    const std::string contents("video\0contents", 14);
    const auto reference = References::SaveBytes(temp.Path(), contents);
    ASSERT_EQ(reference.size(), 64u);
    std::string loaded;
    ASSERT_TRUE(References::ReadBytes(temp.Path(), reference, loaded));
    EXPECT_EQ(loaded, contents);
    EXPECT_FALSE(References::ReadBytes(temp.Path(), reference, loaded, contents.size() - 1));
    EXPECT_TRUE(loaded.empty());
    const auto file = temp.Path() / ".lucia/creator-session/references" / (reference + ".blob");
    std::ofstream(file, std::ios::binary) << "wrong content";
    EXPECT_FALSE(References::ReadBytes(temp.Path(), reference, loaded));
    EXPECT_TRUE(loaded.empty());
    EXPECT_FALSE(References::ReadBytes(temp.Path(), "../other", loaded));
}

TEST(CreatorPins, RefusesIncompleteOrUnsafePins)
{
    CreatorSession session;
    session.BeginSession(1);
    ReviewPin draft;
    draft.Scene = "Assets/Main.scene";
    draft.Author = "Lin";
    auto place = [&] { return Pins::Place(session, draft, "Studio"); };
    EXPECT_TRUE(place().empty());
    draft.Link = "file:///private.txt";
    EXPECT_TRUE(place().empty());
    draft.Link = "https://example.org/study";
    EXPECT_FALSE(place().empty());
    draft.File = "../study.png";
    draft.Digest.assign(64, 'b');
    EXPECT_TRUE(place().empty());
    draft.File = "study.png";
    draft.Page = 8;
    EXPECT_TRUE(place().empty());
    draft.Page = 0;
    draft.Position.Z = std::numeric_limits<double>::infinity();
    EXPECT_TRUE(place().empty());
}
} // namespace
} // namespace GameEngine::CreatorSession
