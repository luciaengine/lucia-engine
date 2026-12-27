#include "DialogueSceneBuilder.h"

#include "AssetCore/AssetTypes.h"
#include "Assets/AssetRegistry.h"
#include "Assets/MaterialAsset.h"
#include "Components/Hierarchy.h"
#include "Components/Name.h"
#include "Components/Rendering/Camera.h"
#include "Components/Rendering/Light.h"
#include "Components/Rendering/LocalBounds.h"
#include "Components/Rendering/MeshRenderer.h"
#include "DialogueComponent.h"
#include "ECS/ECSTemplates.h"
#include "ECS/Entity.h"
#include "ECS/World.h"
#include "ECS/WorldTemplateImplementations.inl"
#include "Mathematics/Quaternion.h"
#include "Rendering/Materials/MaterialDocument.h"
#include "Scene/PrefabAuthoring.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <fstream>
#include <iomanip>
#include <limits>
#include <sstream>

namespace GameEngine::DialogueAndCutscenes
{
namespace
{

Components::Name MakeName(const std::string& text)
{
    Components::Name name{};
    std::strncpy(name.value, text.c_str(), sizeof(name.value) - 1u);
    return name;
}

bool WriteTextFile(const std::filesystem::path& path, const std::string& text)
{
    std::error_code ec;
    std::filesystem::create_directories(path.parent_path(), ec);
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    if (!out.is_open())
        return false;
    out.write(text.data(), static_cast<std::streamsize>(text.size()));
    return out.good();
}

std::string MakePbrMaterialJson(const std::string& name, float r, float g, float b, float roughness, float metallic)
{
    MaterialDocument doc = MaterialDocument::CreateDefaultPBR(name);
    doc.properties["baseColor"] = std::vector<float>{r, g, b, 1.0f};
    doc.properties["roughness"] = roughness;
    doc.properties["metallic"] = metallic;
    return SerializeMaterialDocument(doc).dump(2) + "\n";
}

GUID ResolveOrDeriveGuid(AssetRegistry* registry, const std::filesystem::path& path)
{
    if (registry)
    {
        const GUID existing = registry->GetAssetGUID(path);
        if (!existing.IsNull())
            return existing;
    }
    return GUID::Derive(GUID::Null(), "dialogue-and-cutscenes:" + path.generic_string());
}

void ExpandBounds(Mathematics::Vector3& minPt, Mathematics::Vector3& maxPt, const Mathematics::Vector3& p)
{
    minPt.x = std::min(minPt.x, p.x);
    minPt.y = std::min(minPt.y, p.y);
    minPt.z = std::min(minPt.z, p.z);
    maxPt.x = std::max(maxPt.x, p.x);
    maxPt.y = std::max(maxPt.y, p.y);
    maxPt.z = std::max(maxPt.z, p.z);
}

Components::LocalBounds MakeBounds(const Mathematics::Vector3& minPt, const Mathematics::Vector3& maxPt)
{
    Components::LocalBounds bounds{};
    if (minPt.x <= maxPt.x)
    {
        bounds.Box.center = (minPt + maxPt) * 0.5f;
        bounds.Box.halfExtents = (maxPt - minPt) * 0.5f;
    }
    else
    {
        bounds.Box.halfExtents = Mathematics::Vector3(0.5f, 0.5f, 0.5f);
    }
    return bounds;
}

std::string BuildBoxObj(const std::string& objName, const std::string& matName,
                        float hx, float hy, float hz, float yOffset,
                        Components::LocalBounds& outBounds)
{
    std::ostringstream v, vt, vn, f;
    v << std::fixed << std::setprecision(4);
    std::uint32_t vc = 0;
    Mathematics::Vector3 minPt(std::numeric_limits<float>::max(),
                               std::numeric_limits<float>::max(),
                               std::numeric_limits<float>::max());
    Mathematics::Vector3 maxPt(std::numeric_limits<float>::lowest(),
                               std::numeric_limits<float>::lowest(),
                               std::numeric_limits<float>::lowest());

    auto addQuad = [&](const Mathematics::Vector3& p0, const Mathematics::Vector3& p1,
                       const Mathematics::Vector3& p2, const Mathematics::Vector3& p3,
                       const Mathematics::Vector3& n) {
        const std::uint32_t base = vc + 1u;
        const Mathematics::Vector3 pts[4] = {p0, p1, p2, p3};
        const float us[4] = {0.0f, 1.0f, 1.0f, 0.0f};
        const float vs[4] = {0.0f, 0.0f, 1.0f, 1.0f};
        for (int i = 0; i < 4; ++i)
        {
            ExpandBounds(minPt, maxPt, pts[i]);
            v << "v " << pts[i].x << " " << pts[i].y << " " << -pts[i].z << "\n";
            vt << "vt " << us[i] << " " << (1.0f - vs[i]) << "\n";
            vn << "vn " << n.x << " " << n.y << " " << -n.z << "\n";
        }
        f << "f " << base << "/" << base << "/" << base << " "
          << (base + 2u) << "/" << (base + 2u) << "/" << (base + 2u) << " "
          << (base + 1u) << "/" << (base + 1u) << "/" << (base + 1u) << "\n";
        f << "f " << base << "/" << base << "/" << base << " "
          << (base + 3u) << "/" << (base + 3u) << "/" << (base + 3u) << " "
          << (base + 2u) << "/" << (base + 2u) << "/" << (base + 2u) << "\n";
        vc += 4u;
    };

    const float y0 = yOffset - hy;
    const float y1 = yOffset + hy;
    addQuad({-hx, y1, -hz}, {hx, y1, -hz}, {hx, y1, hz}, {-hx, y1, hz}, {0.0f, 1.0f, 0.0f});
    addQuad({-hx, y0, hz}, {hx, y0, hz}, {hx, y0, -hz}, {-hx, y0, -hz}, {0.0f, -1.0f, 0.0f});
    addQuad({-hx, y0, hz}, {-hx, y1, hz}, {-hx, y1, -hz}, {-hx, y0, -hz}, {-1.0f, 0.0f, 0.0f});
    addQuad({hx, y0, -hz}, {hx, y1, -hz}, {hx, y1, hz}, {hx, y0, hz}, {1.0f, 0.0f, 0.0f});
    addQuad({-hx, y0, -hz}, {-hx, y1, -hz}, {hx, y1, -hz}, {hx, y0, -hz}, {0.0f, 0.0f, -1.0f});
    addQuad({hx, y0, hz}, {hx, y1, hz}, {-hx, y1, hz}, {-hx, y0, hz}, {0.0f, 0.0f, 1.0f});

    outBounds = MakeBounds(minPt, maxPt);
    return "o " + objName + "\nusemtl " + matName + "\n" + v.str() + vt.str() + vn.str() + f.str();
}

ECS::EntityHandle CreateGroupEntity(ECS::World& world,
                                    ECS::EntityHandle parent,
                                    const std::string& label,
                                    int32_t order,
                                    const Components::Transform& transform = {})
{
    const ECS::EntityHandle entity = world.CreateEntity();
    world.AddComponentImmediate<Components::Name>(entity, MakeName(label));
    world.AddComponentImmediate<Components::Transform>(entity, transform);
    world.AddComponentImmediate<Components::HierarchyOrder>(entity, Components::HierarchyOrder{order});
    if (parent.IsValid() && world.IsValid(parent))
        world.AddComponentImmediate<Components::Parent>(entity, Components::Parent{parent});
    return entity;
}

bool IsPrefabAsset(AssetRegistry* registry, const GUID& guid)
{
    if (!registry || guid.IsNull())
        return false;
    AssetMetadata meta{};
    return registry->TryGetAssetMetadata(guid, meta) && meta.Type == AssetType::Prefab;
}

ECS::EntityHandle SpawnModelOrPrefab(ECS::World& world,
                                     AssetRegistry* registry,
                                     ECS::EntityHandle parent,
                                     const std::string& label,
                                     int32_t order,
                                     const GUID& assetGuid,
                                     const GUID& materialOverride,
                                     const Components::Transform& transform,
                                     const Components::LocalBounds& fallbackBounds)
{
    if (IsPrefabAsset(registry, assetGuid))
    {
        const ECS::EntityHandle placed = Scene::PlacePrefab(world, assetGuid, transform, parent);
        if (placed.IsValid() && world.IsValid(placed))
        {
            world.AddComponentImmediate(placed, MakeName(label));
            world.AddComponentImmediate(placed, Components::HierarchyOrder{order});
            return placed;
        }
    }

    const ECS::EntityHandle entity = CreateGroupEntity(world, parent, label, order, transform);
    Components::MeshRenderer mr{};
    mr.modelAssetGuid.Set(assetGuid);
    if (!materialOverride.IsNull())
        mr.materialAssetGuid.Set(materialOverride);
    world.AddComponentImmediate<Components::MeshRenderer>(entity, mr);
    world.AddComponentImmediate<Components::LocalBounds>(entity, fallbackBounds);
    return entity;
}

} // namespace

void DialogueStageOverrides::Sanitize()
{
    if (!std::isfinite(StageScale))
        StageScale = 1.0f;
    StageScale = std::clamp(StageScale, 0.25f, 4.0f);
}

std::vector<std::filesystem::path> ExportDialogueAssets(
    std::string_view scriptSource,
    std::span<const CueDefinition> cues,
    std::span<const SalientCandidate> salient,
    const std::string& assetStem,
    const std::filesystem::path& outputAssetDir,
    const RegisterAssetsFn& registerAssets)
{
    std::error_code ec;
    std::filesystem::create_directories(outputAssetDir, ec);
    const std::string stem = assetStem.empty() ? "dialogue_scene" : assetStem;
    std::vector<std::filesystem::path> written;

    const std::filesystem::path scriptPath = outputAssetDir / (stem + ".dialogue.txt");
    if (WriteTextFile(scriptPath, std::string(scriptSource)))
        written.push_back(scriptPath);

    nlohmann::json cuesJson = nlohmann::json::array();
    for (const CueDefinition& cue : cues)
    {
        cuesJson.push_back({
            {"cueType", cue.CueType},
            {"payload", cue.Payload},
            {"delaySeconds", cue.DelaySeconds},
            {"waitForMessage", cue.WaitForMessage},
            {"durationSeconds", cue.DurationSeconds},
        });
    }
    const std::filesystem::path cuesPath = outputAssetDir / (stem + ".cues.json");
    if (WriteTextFile(cuesPath, cuesJson.dump(2) + "\n"))
        written.push_back(cuesPath);

    nlohmann::json salientJson = nlohmann::json::array();
    for (const SalientCandidate& cand : salient)
    {
        salientJson.push_back({
            {"id", cand.Id},
            {"label", cand.Label},
            {"text", cand.Text},
            {"complexityScore", cand.ComplexityScore},
            {"conditions", cand.Conditions},
        });
    }
    const std::filesystem::path salientPath = outputAssetDir / (stem + ".salient.json");
    if (WriteTextFile(salientPath, salientJson.dump(2) + "\n"))
        written.push_back(salientPath);

    if (registerAssets && !written.empty())
        registerAssets(written);
    return written;
}

bool LoadDialogueScriptFromFile(const std::filesystem::path& scriptPath, std::string& outScriptSource)
{
    std::ifstream in(scriptPath, std::ios::binary);
    if (!in.is_open())
        return false;
    std::ostringstream ss;
    ss << in.rdbuf();
    outScriptSource = ss.str();
    return !outScriptSource.empty();
}

DialogueStageSpawnReport SpawnDialogueStageInWorld(
    ECS::World& world,
    std::string_view scriptSource,
    const std::string& entryNode,
    const std::string& speakerName,
    std::span<const CueDefinition> cues,
    std::span<const SalientCandidate> salient,
    const DialogueStageOverrides& rawOverrides,
    const std::filesystem::path& outputAssetDir,
    const RegisterAssetsFn& registerAssets,
    AssetRegistry* registry,
    const Components::Transform& rootTransform)
{
    DialogueStageOverrides overrides = rawOverrides;
    overrides.Sanitize();

    DialogueStageSpawnReport report;
    const std::string stem = "relay_four";
    std::vector<std::filesystem::path> filesToRegister = ExportDialogueAssets(
        scriptSource, cues, salient, stem, outputAssetDir, {});

    report.ScriptPath = outputAssetDir / (stem + ".dialogue.txt");
    report.CuesPath = outputAssetDir / (stem + ".cues.json");
    report.SalientPath = outputAssetDir / (stem + ".salient.json");

    const float s = overrides.StageScale;
    const ECS::EntityHandle root = CreateGroupEntity(world, {}, "DialogueStage_" + stem, 0, rootTransform);
    report.RootEntity = root;

    // 1. Stage Platform
    Components::LocalBounds platBounds{};
    const std::filesystem::path platObj = outputAssetDir / "dialogue_stage_platform.obj";
    const std::filesystem::path platMat = outputAssetDir / "dialogue_stage_platform.mat";
    if (WriteTextFile(platObj, BuildBoxObj("StagePlatform", "StagePlatformMat", 3.5f * s, 0.12f * s, 2.2f * s, -0.12f * s, platBounds)))
        filesToRegister.push_back(platObj);
    if (overrides.StageMaterialAsset.IsNull() &&
        WriteTextFile(platMat, MakePbrMaterialJson("StagePlatformMat", 0.24f, 0.27f, 0.32f, 0.72f, 0.08f)))
        filesToRegister.push_back(platMat);
    const GUID platMatGuid = !overrides.StageMaterialAsset.IsNull()
        ? overrides.StageMaterialAsset
        : ResolveOrDeriveGuid(registry, platMat);
    SpawnModelOrPrefab(world, registry, root, "StagePlatform", 0,
                       ResolveOrDeriveGuid(registry, platObj), platMatGuid, {}, platBounds);

    // 2. Speaker entity with DialogueActor component
    Components::LocalBounds actorBounds{};
    const std::filesystem::path speakerObj = outputAssetDir / "dialogue_speaker.obj";
    const std::filesystem::path speakerMat = outputAssetDir / "dialogue_speaker.mat";
    if (overrides.SpeakerAsset.IsNull())
    {
        if (WriteTextFile(speakerObj, BuildBoxObj("SpeakerStandIn", "SpeakerMat", 0.35f * s, 0.9f * s, 0.35f * s, 0.9f * s, actorBounds)))
            filesToRegister.push_back(speakerObj);
        if (WriteTextFile(speakerMat, MakePbrMaterialJson("SpeakerMat", 0.28f, 0.62f, 0.88f, 0.55f, 0.1f)))
            filesToRegister.push_back(speakerMat);
    }
    const Components::Transform speakerXf = Components::Transform::FromTRS(
        Mathematics::WorldPosition::FromVector3(Mathematics::Vector3(-1.3f * s, 0.0f, 0.0f)),
        Mathematics::Quaternion::FromAxisAngle(Mathematics::Vector3(0.0f, 1.0f, 0.0f), 1.5707963f),
        Mathematics::Vector3(1.0f, 1.0f, 1.0f));
    const GUID speakerModelGuid = !overrides.SpeakerAsset.IsNull()
        ? overrides.SpeakerAsset
        : ResolveOrDeriveGuid(registry, speakerObj);
    const GUID speakerMatGuid = overrides.SpeakerAsset.IsNull()
        ? ResolveOrDeriveGuid(registry, speakerMat)
        : GUID::Null();
    const ECS::EntityHandle speakerEntity = SpawnModelOrPrefab(
        world, registry, root, "Speaker_" + (speakerName.empty() ? "Actor" : speakerName), 1,
        speakerModelGuid, speakerMatGuid, speakerXf, actorBounds);

    Components::DialogueActor actor{};
    CopyFixedString(actor.ScriptAssetPath, report.ScriptPath.generic_string());
    CopyFixedString(actor.CuesAssetPath, report.CuesPath.generic_string());
    CopyFixedString(actor.EntryNode, entryNode.empty() ? "arrival" : entryNode);
    CopyFixedString(actor.SpeakerName, speakerName.empty() ? "Dispatch" : speakerName);
    actor.InteractionRadius = 4.0f * s;
    actor.TriggerCutsceneCues = true;
    world.AddComponentImmediate<Components::DialogueActor>(speakerEntity, actor);
    report.SpeakerEntity = speakerEntity;

    // 3. Listener stand-in
    Components::LocalBounds listenerBounds{};
    const std::filesystem::path listenerObj = outputAssetDir / "dialogue_listener.obj";
    const std::filesystem::path listenerMat = outputAssetDir / "dialogue_listener.mat";
    if (overrides.ListenerAsset.IsNull())
    {
        if (WriteTextFile(listenerObj, BuildBoxObj("ListenerStandIn", "ListenerMat", 0.35f * s, 0.85f * s, 0.35f * s, 0.85f * s, listenerBounds)))
            filesToRegister.push_back(listenerObj);
        if (WriteTextFile(listenerMat, MakePbrMaterialJson("ListenerMat", 0.86f, 0.62f, 0.34f, 0.60f, 0.05f)))
            filesToRegister.push_back(listenerMat);
    }
    const Components::Transform listenerXf = Components::Transform::FromTRS(
        Mathematics::WorldPosition::FromVector3(Mathematics::Vector3(1.3f * s, 0.0f, 0.0f)),
        Mathematics::Quaternion::FromAxisAngle(Mathematics::Vector3(0.0f, 1.0f, 0.0f), -1.5707963f),
        Mathematics::Vector3(1.0f, 1.0f, 1.0f));
    const GUID listenerModelGuid = !overrides.ListenerAsset.IsNull()
        ? overrides.ListenerAsset
        : ResolveOrDeriveGuid(registry, listenerObj);
    const GUID listenerMatGuid = overrides.ListenerAsset.IsNull()
        ? ResolveOrDeriveGuid(registry, listenerMat)
        : GUID::Null();
    report.ListenerEntity = SpawnModelOrPrefab(
        world, registry, root, "Listener", 2, listenerModelGuid, listenerMatGuid, listenerXf, listenerBounds);

    // 4. Cutscene camera
    const Components::Transform camXf = Components::Transform::FromTRS(
        Mathematics::WorldPosition::FromVector3(Mathematics::Vector3(0.0f, 1.7f * s, -4.6f * s)),
        Mathematics::Quaternion::Identity(),
        Mathematics::Vector3(1.0f, 1.0f, 1.0f));
    const ECS::EntityHandle camEntity = CreateGroupEntity(world, root, "CutsceneCamera", 3, camXf);
    Components::Camera cam{};
    cam.FovY = 48.0f;
    world.AddComponentImmediate<Components::Camera>(camEntity, cam);
    report.CameraEntity = camEntity;

    // 5. Key light
    const Components::Transform lightXf = Components::Transform::FromTRS(
        Mathematics::WorldPosition::FromVector3(Mathematics::Vector3(0.0f, 3.2f * s, -1.6f * s)),
        Mathematics::Quaternion::Identity(),
        Mathematics::Vector3(1.0f, 1.0f, 1.0f));
    const ECS::EntityHandle lightEntity = CreateGroupEntity(world, root, "StageKeyLight", 4, lightXf);
    Components::Light light{};
    light.Type = Components::LightType::Point;
    light.Color[0] = 1.0f;
    light.Color[1] = 0.88f;
    light.Color[2] = 0.72f;
    light.Intensity = 12.0f * s;
    light.Range = 12.0f * s;
    world.AddComponentImmediate<Components::Light>(lightEntity, light);
    report.KeyLightEntity = lightEntity;

    if (!filesToRegister.empty())
    {
        if (registerAssets)
            registerAssets(filesToRegister);
        report.WrittenFiles = std::move(filesToRegister);
    }

    report.Summary = "Spawned dialogue stage & saved " + report.ScriptPath.filename().string() +
                     ", " + report.CuesPath.filename().string() +
                     ", " + report.SalientPath.filename().string();
    return report;
}

bool ApplyDialogueCueToStage(
    ECS::World& world,
    ECS::EntityHandle cameraEntity,
    ECS::EntityHandle lightEntity,
    std::string_view cueType,
    std::string_view payload)
{
    bool changed = false;

    if ((cueType == "camera" || cueType == "camera_frame") &&
        cameraEntity.IsValid() && world.IsValid(cameraEntity))
    {
        Mathematics::Vector3 pos(0.0f, 1.7f, -4.6f);
        float fov = 48.0f;
        if (payload.find("console") != std::string_view::npos)
        {
            pos = Mathematics::Vector3(-0.7f, 1.55f, -2.8f);
            fov = 38.0f;
        }
        else if (payload.find("wide") != std::string_view::npos)
        {
            pos = Mathematics::Vector3(0.0f, 2.2f, -5.8f);
            fov = 56.0f;
        }
        world.AddComponentImmediate<Components::Transform>(
            cameraEntity,
            Components::Transform::FromTRS(Mathematics::WorldPosition::FromVector3(pos),
                                           Mathematics::Quaternion::Identity(),
                                           Mathematics::Vector3(1.0f, 1.0f, 1.0f)));
        if (const auto* cam = world.GetComponent<Components::Camera>(cameraEntity))
        {
            Components::Camera updated = *cam;
            updated.FovY = fov;
            world.AddComponentImmediate<Components::Camera>(cameraEntity, updated);
        }
        changed = true;
    }

    if ((cueType == "vfx" || cueType == "vfx_pulse" || cueType == "door_unlock") &&
        lightEntity.IsValid() && world.IsValid(lightEntity))
    {
        if (const auto* light = world.GetComponent<Components::Light>(lightEntity))
        {
            Components::Light updated = *light;
            if (payload.find("amber") != std::string_view::npos)
            {
                updated.Color[0] = 1.0f;
                updated.Color[1] = 0.52f;
                updated.Color[2] = 0.14f;
                updated.Intensity = 20.0f;
            }
            else if (payload.find("unlock") != std::string_view::npos || cueType == "door_unlock")
            {
                updated.Color[0] = 0.32f;
                updated.Color[1] = 0.96f;
                updated.Color[2] = 0.68f;
                updated.Intensity = 18.0f;
            }
            else
            {
                updated.Color[0] = 0.65f;
                updated.Color[1] = 0.85f;
                updated.Color[2] = 1.0f;
                updated.Intensity = 15.0f;
            }
            world.AddComponentImmediate<Components::Light>(lightEntity, updated);
            changed = true;
        }
    }

    return changed;
}

} // namespace GameEngine::DialogueAndCutscenes
