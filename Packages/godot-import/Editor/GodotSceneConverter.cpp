#include "GodotSceneConverter.h"

#include "GodotCoordinateConvert.h"
#include "GodotMaterialConverter.h"
#include "GodotProjectParser.h"
#include "GodotSceneParser.h"
#include "Mathematics/Angle.h"
#include "Mathematics/Matrix3x3.h"
#include "Mathematics/Quaternion.h"
#include "Mathematics/Vector3.h"
#include "Types/Color.h"
#include "Types/FlatMap.h"
#include "Types/Fnv1a.h"
#include "Types/FormatNumber.h"
#include "Types/PathUtils.h"
#include "Types/StringUtils.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <memory>
#include <sstream>
#include <system_error>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace GameEngine::GodotImport
{
namespace
{

constexpr float kDefaultDirectionalLux = 80000.0f;
constexpr float kDefaultOmniLumen = 800.0f;
constexpr float kDefaultSpotLumen = 1200.0f;
constexpr float kDefaultGradientSkyNits = 4000.0f;
constexpr float kDefaultAmbientNits = 60.0f;
constexpr int32_t kHierarchyOrderStep = 10;

std::string SanitizeId(std::string_view raw, std::string_view fallback)
{
    std::string out;
    out.reserve(raw.size());
    for (const char ch : raw)
    {
        const unsigned char u = static_cast<unsigned char>(ch);
        if (std::isalnum(u) || ch == '_')
            out.push_back(static_cast<char>(std::tolower(u)));
        else
            out.push_back('_');
    }
    while (!out.empty() && out.front() == '_')
        out.erase(out.begin());
    while (!out.empty() && out.back() == '_')
        out.pop_back();
    if (out.empty())
        out.assign(fallback);
    return out;
}

std::string EscapeQuoted(std::string_view text)
{
    std::string out;
    out.reserve(text.size() + 2);
    out.push_back('"');
    for (const char ch : text)
    {
        if (ch == '"' || ch == '\\')
            out.push_back('\\');
        if (ch == '\n')
        {
            out.append("\\n");
            continue;
        }
        if (ch == '\r')
            continue;
        out.push_back(ch);
    }
    out.push_back('"');
    return out;
}

std::string FormatFloatStr(float v)
{
    if (!std::isfinite(v))
        return "0";
    if (std::abs(v) < 1.0e-7f)
        return "0";
    std::ostringstream ss;
    ss.precision(6);
    ss << v;
    return ss.str();
}

std::string FormatVec3(float x, float y, float z)
{
    return "(" + FormatFloatStr(x) + ", " + FormatFloatStr(y) + ", " + FormatFloatStr(z) + ")";
}

std::string FormatVec4(float x, float y, float z, float w)
{
    return "(" + FormatFloatStr(x) + ", " + FormatFloatStr(y) + ", " +
           FormatFloatStr(z) + ", " + FormatFloatStr(w) + ")";
}

std::string FormatBasis9(const Mathematics::Matrix3x3& m)
{
    const float* d = m.Data();
    std::string out = "(";
    for (int i = 0; i < 9; ++i)
    {
        if (i > 0)
            out.append(", ");
        out.append(FormatFloatStr(d[i]));
    }
    out.push_back(')');
    return out;
}

std::string MakeGenericRelativePath(const std::string& baseRel, std::string_view subDir, std::string_view fileName)
{
    std::string out = baseRel;
    while (!out.empty() && out.back() == '/')
        out.pop_back();
    if (!out.empty())
        out.push_back('/');
    if (!subDir.empty())
    {
        out.append(subDir);
        out.push_back('/');
    }
    out.append(fileName);
    return out;
}

const GodotExtResource* FindExtResource(const std::vector<GodotExtResource>& list, std::string_view id)
{
    for (const GodotExtResource& ext : list)
    {
        if (ext.Id == id)
            return &ext;
    }
    return nullptr;
}

const GodotSubResource* FindSubResource(const std::vector<GodotSubResource>& list, std::string_view id)
{
    for (const GodotSubResource& sub : list)
    {
        if (sub.Id == id)
            return &sub;
    }
    return nullptr;
}

struct OwnedProperty
{
    GodotValue Value;
    const GodotSceneDocument* OwnerDoc = nullptr;
};

struct ExpandedNode
{
    std::string Name;
    std::string Type;
    std::string ExternalModelResPath; // set when instanced directly from .glb/.gltf/.obj
    const GodotSceneDocument* OwnerDoc = nullptr;
    std::vector<std::pair<std::string, OwnedProperty>> Properties;
    std::vector<std::unique_ptr<ExpandedNode>> Children;

    // Filled during entity emission.
    std::string EntityId;
    std::string ParentEntityId;
    bool EmitMeshChild = false;
    bool TargetedByAnimationPlayer = false;
    const ExpandedNode* ParentNode = nullptr;

    const OwnedProperty* FindProp(std::string_view key) const
    {
        for (const auto& [k, v] : Properties)
        {
            if (k == key)
                return &v;
        }
        return nullptr;
    }

    void SetProp(const std::string& key, const GodotValue& value, const GodotSceneDocument* owner)
    {
        for (auto& [k, v] : Properties)
        {
            if (k == key)
            {
                v = OwnedProperty{value, owner};
                return;
            }
        }
        Properties.emplace_back(key, OwnedProperty{value, owner});
    }

    ExpandedNode* FindChildByName(std::string_view name)
    {
        for (auto& child : Children)
        {
            if (child && child->Name == name)
                return child.get();
        }
        return nullptr;
    }

    ExpandedNode* FindDescendant(std::string_view relPath)
    {
        if (relPath.empty() || relPath == ".")
            return this;
        ExpandedNode* cur = this;
        size_t pos = 0;
        while (cur && pos < relPath.size())
        {
            const size_t slash = relPath.find('/', pos);
            const std::string_view seg = slash == std::string_view::npos
                                             ? relPath.substr(pos)
                                             : relPath.substr(pos, slash - pos);
            if (!seg.empty() && seg != ".")
                cur = cur->FindChildByName(seg);
            if (slash == std::string_view::npos)
                break;
            pos = slash + 1;
        }
        return cur;
    }

    GodotPropertyMap RawProperties() const
    {
        GodotPropertyMap out;
        for (const auto& [k, v] : Properties)
            out.InsertOrAssign(k, v.Value);
        return out;
    }
};

bool IsExternalMeshExtension(const std::string& ext)
{
    return ext == ".glb" || ext == ".gltf" || ext == ".obj";
}

struct ResolvedResource
{
    std::string Type;
    std::string NameHint;
    const GodotPropertyMap* Props = nullptr;
    const std::vector<GodotExtResource>* ExtResources = nullptr;
    const std::vector<GodotSubResource>* SubResources = nullptr;
    std::unique_ptr<GodotResourceDocument> LoadedExternal;
};

struct ConvertState
{
    const GodotProjectInfo* Project = nullptr;
    GodotImportOptions Options;
    GodotImportReport* Report = nullptr;
    GodotMaterialEmitContext MaterialCtx;

    std::vector<std::shared_ptr<GodotSceneDocument>> OwnedSceneDocs;
    std::unordered_map<std::string, std::shared_ptr<GodotSceneDocument>> SceneDocCache;
    FlatMap<std::string, std::string> StagedModels; // src canonical path -> project-assets-relative path
    FlatMap<std::string, std::string> StagedAudio; // src canonical path -> project-assets-relative path
    FlatMap<std::string, std::string> EmittedPrimitives; // cache key -> project-assets-relative path
    FlatMap<std::string, std::string> EmittedAnimations; // cache key -> project-assets-relative path
    FlatMap<std::string, std::string> EmittedParticleStacks; // cache key -> project-assets-relative path
    FlatMap<std::string, std::vector<std::string>> GltfAnimationNames; // src canonical path -> clip names
    std::unordered_map<std::string, uint32_t> UsedEntityIds;
    std::vector<std::string> VisitedSceneStack;

    size_t SubScenesExpanded = 0;
    size_t EntityCount = 0;
    size_t MeshEntities = 0;
    size_t LightEntities = 0;
    size_t CameraEntities = 0;
    size_t ColliderEntities = 0;
    size_t AnimatorEntities = 0;
    size_t AudioEntities = 0;
    size_t ParticleEntities = 0;
    int32_t NextHierarchyOrder = kHierarchyOrderStep;

    std::string PrimaryDirectionalLightId;
    bool HasEnvironment = false;
    float TonemapExposure = 1.0f;

    std::shared_ptr<GodotSceneDocument> LoadSceneCached(const std::filesystem::path& absPath)
    {
        const std::string key = PathToUtf8(absPath.lexically_normal());
        if (auto it = SceneDocCache.find(key); it != SceneDocCache.end())
            return it->second;

        auto doc = std::make_shared<GodotSceneDocument>();
        std::string err;
        if (!ParseGodotSceneFile(absPath, *doc, &err))
        {
            if (Report)
                Report->Warnings.push_back(err);
            return nullptr;
        }
        SceneDocCache.emplace(key, doc);
        OwnedSceneDocs.push_back(doc);
        return doc;
    }

    std::string AllocateEntityId(std::string_view hint)
    {
        const std::string base = SanitizeId(hint, "entity");
        auto it = UsedEntityIds.find(base);
        if (it == UsedEntityIds.end())
        {
            UsedEntityIds.emplace(base, 1u);
            return base;
        }
        ++it->second;
        return base + "_" + std::to_string(it->second);
    }

    bool ResolveResource(const OwnedProperty& prop, ResolvedResource& out)
    {
        if (!prop.OwnerDoc)
            return false;
        if (const GodotSubResourceRef* subRef = prop.Value.TrySubRef())
        {
            const GodotSubResource* sub = FindSubResource(prop.OwnerDoc->SubResources, subRef->Id);
            if (!sub)
                return false;
            out.Type = sub->Type;
            out.NameHint = sub->Id;
            out.Props = &sub->Properties;
            out.ExtResources = &prop.OwnerDoc->ExtResources;
            out.SubResources = &prop.OwnerDoc->SubResources;
            return true;
        }
        if (const GodotExtResourceRef* extRef = prop.Value.TryExtRef())
        {
            const GodotExtResource* ext = FindExtResource(prop.OwnerDoc->ExtResources, extRef->Id);
            if (!ext || !Project)
                return false;
            const std::filesystem::path absPath = ResolveGodotResourcePath(*Project, ext->Path);
            if (absPath.empty())
                return false;
            const std::string fileExt = ToLowerAscii(absPath.extension().string());
            if (fileExt != ".tres")
                return false;
            auto tres = std::make_unique<GodotResourceDocument>();
            std::string err;
            if (!ParseGodotResourceFile(absPath, *tres, &err))
            {
                if (Report)
                    Report->Warnings.push_back(err);
                return false;
            }
            out.Type = tres->Type;
            out.NameHint = absPath.stem().string();
            out.Props = &tres->Properties;
            out.ExtResources = &tres->ExtResources;
            out.SubResources = &tres->SubResources;
            out.LoadedExternal = std::move(tres);
            return true;
        }
        return false;
    }

    std::string ResolveNestedResourceMaterial(const GodotValue& matVal,
                                              const std::vector<GodotExtResource>& extResources,
                                              const std::vector<GodotSubResource>& subResources,
                                              std::string_view nameHint)
    {
        if (const GodotSubResourceRef* subRef = matVal.TrySubRef())
        {
            const GodotSubResource* sub = FindSubResource(subResources, subRef->Id);
            if (!sub)
                return {};
            return EmitGodotMaterial(sub->Type, sub->Properties, extResources, subResources,
                                     nameHint.empty() ? std::string_view(sub->Id) : nameHint, MaterialCtx);
        }
        if (const GodotExtResourceRef* extRef = matVal.TryExtRef())
        {
            const GodotExtResource* ext = FindExtResource(extResources, extRef->Id);
            if (!ext || !Project)
                return {};
            const std::filesystem::path absPath = ResolveGodotResourcePath(*Project, ext->Path);
            if (absPath.empty())
                return {};
            GodotResourceDocument tres;
            std::string err;
            if (!ParseGodotResourceFile(absPath, tres, &err))
            {
                if (Report)
                    Report->Warnings.push_back(err);
                return {};
            }
            return EmitGodotMaterial(tres.Type, tres.Properties, tres.ExtResources, tres.SubResources,
                                     absPath.stem().string(), MaterialCtx);
        }
        return {};
    }

    std::string StageExternalModel(const std::filesystem::path& sourcePath, bool& outIsGltf)
    {
        outIsGltf = false;
        if (sourcePath.empty())
            return {};
        std::error_code ec;
        if (!std::filesystem::is_regular_file(sourcePath, ec))
        {
            if (Report)
                Report->Warnings.push_back("Missing Godot model: " + PathToUtf8(sourcePath));
            return {};
        }

        const std::string ext = ToLowerAscii(sourcePath.extension().string());
        outIsGltf = (ext == ".glb" || ext == ".gltf");

        const std::string key = PathToUtf8(sourcePath.lexically_normal());
        if (const std::string* existing = StagedModels.Find(key))
            return *existing;

        const std::string stem = SanitizeId(sourcePath.stem().string(), "model");
        const uint64_t hash = Hashing::Fnv1a64(key);
        const std::string fileName = stem + "_" + std::to_string(hash & 0xFFFFu) + ext;
        const std::string relPath = MakeGenericRelativePath(Options.RelativeDestination, "Models", fileName);
        const std::filesystem::path dstPath = Options.StageAssetsRoot / PathFromUtf8(relPath);

        std::filesystem::create_directories(dstPath.parent_path(), ec);
        if (ext == ".obj")
        {
            std::string err;
            if (!ConvertObjFileRightToLeft(sourcePath, dstPath, &err))
            {
                if (Report)
                    Report->Warnings.push_back(err);
                return {};
            }
        }
        else
        {
            std::filesystem::copy_file(sourcePath, dstPath, std::filesystem::copy_options::overwrite_existing, ec);
            if (ec)
            {
                if (Report)
                    Report->Warnings.push_back("Failed to copy model '" + key + "': " + ec.message());
                return {};
            }
            // Copy companion .bin and image files for .gltf scenes.
            if (ext == ".gltf")
            {
                const std::filesystem::path srcDir = sourcePath.parent_path();
                const std::filesystem::path dstDir = dstPath.parent_path();
                for (const auto& entry : std::filesystem::directory_iterator(srcDir, ec))
                {
                    if (!entry.is_regular_file(ec))
                        continue;
                    const std::string eExt = ToLowerAscii(entry.path().extension().string());
                    if (eExt == ".bin" || eExt == ".png" || eExt == ".jpg" || eExt == ".jpeg" || eExt == ".tga")
                    {
                        std::filesystem::copy_file(entry.path(), dstDir / entry.path().filename(),
                                                   std::filesystem::copy_options::overwrite_existing, ec);
                    }
                }
            }
        }

        StagedModels.InsertOrAssign(key, relPath);
        if (Report)
        {
            Report->EmittedFiles.push_back(dstPath);
            ++Report->ModelsEmitted;
        }
        return relPath;
    }

    std::string GetOrWriteCylinderObj(float topRadius, float bottomRadius, float height,
                                      uint32_t radialSegments, bool capTop, bool capBottom)
    {
        std::ostringstream keySs;
        keySs << "cyl_" << topRadius << "_" << bottomRadius << "_" << height
              << "_" << radialSegments << "_" << (capTop ? 1 : 0) << (capBottom ? 1 : 0);
        const std::string key = keySs.str();
        if (const std::string* existing = EmittedPrimitives.Find(key))
            return *existing;

        const uint64_t hash = Hashing::Fnv1a64(key);
        const std::string fileName = "cylinder_" + std::to_string(hash & 0xFFFFFu) + ".obj";
        const std::string relPath = MakeGenericRelativePath(Options.RelativeDestination, "Models/Primitives", fileName);
        const std::filesystem::path dstPath = Options.StageAssetsRoot / PathFromUtf8(relPath);

        std::string err;
        if (!WriteCylinderObj(dstPath, topRadius, bottomRadius, height, radialSegments, capTop, capBottom, &err))
        {
            if (Report)
                Report->Warnings.push_back(err);
            return {};
        }
        EmittedPrimitives.InsertOrAssign(key, relPath);
        if (Report)
        {
            Report->EmittedFiles.push_back(dstPath);
            ++Report->ModelsEmitted;
        }
        return relPath;
    }

    std::string GetOrWriteCapsuleObj(float radius, float totalHeight, uint32_t radialSegments, uint32_t rings)
    {
        std::ostringstream keySs;
        keySs << "cap_" << radius << "_" << totalHeight << "_" << radialSegments << "_" << rings;
        const std::string key = keySs.str();
        if (const std::string* existing = EmittedPrimitives.Find(key))
            return *existing;

        const uint64_t hash = Hashing::Fnv1a64(key);
        const std::string fileName = "capsule_" + std::to_string(hash & 0xFFFFFu) + ".obj";
        const std::string relPath = MakeGenericRelativePath(Options.RelativeDestination, "Models/Primitives", fileName);
        const std::filesystem::path dstPath = Options.StageAssetsRoot / PathFromUtf8(relPath);

        std::string err;
        if (!WriteCapsuleObj(dstPath, radius, totalHeight, radialSegments, rings, &err))
        {
            if (Report)
                Report->Warnings.push_back(err);
            return {};
        }
        EmittedPrimitives.InsertOrAssign(key, relPath);
        if (Report)
        {
            Report->EmittedFiles.push_back(dstPath);
            ++Report->ModelsEmitted;
        }
        return relPath;
    }

    std::string StageAudioFile(const std::filesystem::path& sourcePath)
    {
        if (sourcePath.empty())
            return {};
        std::error_code ec;
        if (!std::filesystem::is_regular_file(sourcePath, ec))
        {
            if (Report)
                Report->Warnings.push_back("Missing Godot audio file: " + PathToUtf8(sourcePath));
            return {};
        }

        const std::string ext = ToLowerAscii(sourcePath.extension().string());
        if (ext != ".wav" && ext != ".ogg" && ext != ".mp3")
        {
            if (Report)
                Report->Warnings.push_back("Unsupported Godot audio extension '" + ext + "' on '" +
                                            PathToUtf8(sourcePath) + "'");
            return {};
        }

        const std::string key = PathToUtf8(sourcePath.lexically_normal());
        if (const std::string* existing = StagedAudio.Find(key))
            return *existing;

        const std::string stem = SanitizeId(sourcePath.stem().string(), "audio");
        const uint64_t hash = Hashing::Fnv1a64(key);
        const std::string fileName = stem + "_" + std::to_string(hash & 0xFFFFu) + ext;
        const std::string relPath = MakeGenericRelativePath(Options.RelativeDestination, "Audio_Godot", fileName);
        const std::filesystem::path dstPath = Options.StageAssetsRoot / PathFromUtf8(relPath);

        std::filesystem::create_directories(dstPath.parent_path(), ec);
        std::filesystem::copy_file(sourcePath, dstPath, std::filesystem::copy_options::overwrite_existing, ec);
        if (ec)
        {
            if (Report)
                Report->Warnings.push_back("Failed to copy audio '" + key + "': " + ec.message());
            return {};
        }

        StagedAudio.InsertOrAssign(key, relPath);
        if (Report)
        {
            Report->EmittedFiles.push_back(dstPath);
            ++Report->AudioFilesEmitted;
        }
        return relPath;
    }

    const std::vector<std::string>& GetGltfAnimationNames(const std::filesystem::path& sourcePath)
    {
        static const std::vector<std::string> kEmpty;
        if (sourcePath.empty())
            return kEmpty;
        const std::string key = PathToUtf8(sourcePath.lexically_normal());
        if (const auto* cached = GltfAnimationNames.Find(key))
            return *cached;

        std::vector<std::string> names;
        const std::string ext = ToLowerAscii(sourcePath.extension().string());
        std::ifstream file(sourcePath, std::ios::binary);
        if (file.is_open() && (ext == ".glb" || ext == ".gltf"))
        {
            std::string jsonText;
            if (ext == ".gltf")
            {
                std::ostringstream ss;
                ss << file.rdbuf();
                jsonText = ss.str();
            }
            else
            {
                uint32_t header[3] = {};
                file.read(reinterpret_cast<char*>(header), sizeof(header));
                // glTF binary header: magic="glTF" (0x46546C67), version=2, totalLength
                if (file.gcount() == sizeof(header) && header[0] == 0x46546C67u && header[1] == 2u)
                {
                    uint32_t chunkHeader[2] = {};
                    file.read(reinterpret_cast<char*>(chunkHeader), sizeof(chunkHeader));
                    // Chunk 0 must be JSON (0x4E4F534A), capped at 32 MiB.
                    if (file.gcount() == sizeof(chunkHeader) && chunkHeader[1] == 0x4E4F534Au &&
                        chunkHeader[0] > 0u && chunkHeader[0] <= 32u * 1024u * 1024u)
                    {
                        jsonText.resize(chunkHeader[0]);
                        file.read(jsonText.data(), static_cast<std::streamsize>(chunkHeader[0]));
                        if (static_cast<uint32_t>(file.gcount()) != chunkHeader[0])
                            jsonText.clear();
                    }
                }
            }
            if (!jsonText.empty())
            {
                const nlohmann::json doc = nlohmann::json::parse(jsonText, nullptr, false);
                if (doc.is_object() && doc.contains("animations") && doc["animations"].is_array())
                {
                    size_t idx = 0;
                    for (const auto& anim : doc["animations"])
                    {
                        std::string clipName;
                        if (anim.is_object() && anim.contains("name") && anim["name"].is_string())
                            clipName = anim["name"].get<std::string>();
                        if (clipName.empty())
                            clipName = "Animation_" + std::to_string(idx);
                        names.push_back(std::move(clipName));
                        ++idx;
                    }
                }
            }
        }
        GltfAnimationNames.InsertOrAssign(key, std::move(names));
        const auto* stored = GltfAnimationNames.Find(key);
        return stored ? *stored : kEmpty;
    }
};

std::unique_ptr<ExpandedNode> ExpandSceneDoc(const GodotSceneDocument& doc, ConvertState& state)
{
    const std::string canonicalPath = PathToUtf8(doc.SourcePath.lexically_normal());
    if (std::find(state.VisitedSceneStack.begin(), state.VisitedSceneStack.end(), canonicalPath) !=
        state.VisitedSceneStack.end())
    {
        if (state.Report)
            state.Report->Warnings.push_back("Detected recursive sub-scene cycle at: " + canonicalPath);
        return nullptr;
    }
    state.VisitedSceneStack.push_back(canonicalPath);

    std::unique_ptr<ExpandedNode> root;
    for (const GodotNode& src : doc.Nodes)
    {
        ExpandedNode* targetParent = nullptr;
        if (src.HasParent)
        {
            if (!root)
                continue;
            targetParent = root->FindDescendant(src.Parent);
            if (!targetParent)
            {
                if (state.Report)
                    state.Report->Warnings.push_back("Orphan Godot node '" + src.Name +
                                                      "' under missing parent '" + src.Parent + "'");
                continue;
            }
        }

        // Editable child override inside an already-instanced sub-scene.
        if (src.HasParent && src.Type.empty() && src.InstanceExtId.empty())
        {
            ExpandedNode* existing = targetParent->FindChildByName(src.Name);
            if (existing)
            {
                src.Properties.ForEach([&](const std::string& k, const GodotValue& v) {
                    existing->SetProp(k, v, &doc);
                });
                continue;
            }
        }

        std::unique_ptr<ExpandedNode> created;
        if (!src.InstanceExtId.empty())
        {
            const GodotExtResource* ext = FindExtResource(doc.ExtResources, src.InstanceExtId);
            if (ext && state.Project)
            {
                const std::filesystem::path absTarget = ResolveGodotResourcePath(*state.Project, ext->Path);
                const std::string targetExt = ToLowerAscii(absTarget.extension().string());
                if (targetExt == ".tscn")
                {
                    if (auto subDoc = state.LoadSceneCached(absTarget))
                    {
                        created = ExpandSceneDoc(*subDoc, state);
                        if (created)
                        {
                            ++state.SubScenesExpanded;
                            created->Name = src.Name;
                        }
                    }
                }
                else if (IsExternalMeshExtension(targetExt))
                {
                    created = std::make_unique<ExpandedNode>();
                    created->Name = src.Name;
                    created->Type = "MeshInstance3D";
                    created->OwnerDoc = &doc;
                    created->ExternalModelResPath = ext->Path;
                }
            }
        }

        if (!created)
        {
            created = std::make_unique<ExpandedNode>();
            created->Name = src.Name;
            created->Type = src.Type;
            created->OwnerDoc = &doc;
        }

        // Apply instance/node local properties (overriding sub-scene root defaults when instanced).
        src.Properties.ForEach([&](const std::string& k, const GodotValue& v) {
            created->SetProp(k, v, &doc);
        });

        if (!src.HasParent)
        {
            root = std::move(created);
        }
        else if (targetParent)
        {
            targetParent->Children.push_back(std::move(created));
        }
    }

    state.VisitedSceneStack.pop_back();
    return root;
}

void EmitTransformLines(std::ostringstream& out, const ConvertedTransform& xf)
{
    out << "Transform.position = " << FormatVec3(xf.Position.x, xf.Position.y, xf.Position.z) << "\n";
    if (!xf.IsDecomposable())
    {
        out << "Transform.basis = " << FormatBasis9(xf.Basis) << "\n";
        return;
    }
    Mathematics::Quaternion rot;
    Mathematics::Vector3 scale;
    xf.Decompose(rot, scale);
    const auto& q = rot.GetGLM();
    out << "Transform.rotation = " << FormatVec4(q.x, q.y, q.z, q.w) << "\n";
    out << "Transform.scale = " << FormatVec3(scale.x, scale.y, scale.z) << "\n";
}

Mathematics::Matrix3x3 MakeDiag(float x, float y, float z)
{
    return Mathematics::Matrix3x3::FromRows({x, 0.0f, 0.0f}, {0.0f, y, 0.0f}, {0.0f, 0.0f, z});
}

Mathematics::Matrix3x3 MakeRotX90()
{
    return Mathematics::Matrix3x3::FromRows({1.0f, 0.0f, 0.0f}, {0.0f, 0.0f, -1.0f}, {0.0f, 1.0f, 0.0f});
}

Mathematics::Matrix3x3 MakeRotZ90()
{
    return Mathematics::Matrix3x3::FromRows({0.0f, -1.0f, 0.0f}, {1.0f, 0.0f, 0.0f}, {0.0f, 0.0f, 1.0f});
}

std::string ResolveNodeMaterial(const ExpandedNode& node, const ResolvedResource* meshRes, ConvertState& state)
{
    const char* overrideKeys[] = {"material_override", "surface_material_override/0"};
    for (const char* key : overrideKeys)
    {
        if (const OwnedProperty* prop = node.FindProp(key))
        {
            ResolvedResource matRes;
            if (state.ResolveResource(*prop, matRes))
            {
                return EmitGodotMaterial(matRes.Type, *matRes.Props, *matRes.ExtResources,
                                         *matRes.SubResources, matRes.NameHint, state.MaterialCtx);
            }
        }
    }

    if (meshRes && meshRes->Props)
    {
        if (const GodotValue* matVal = meshRes->Props->Find("material"))
        {
            return state.ResolveNestedResourceMaterial(*matVal, *meshRes->ExtResources,
                                                       *meshRes->SubResources, meshRes->NameHint);
        }
    }
    return {};
}

struct MeshEmission
{
    bool HasMesh = false;
    std::string PrimitiveName; // e.g. "Cube", "Sphere", "Plane", "Capsule"
    std::string ModelRelPath;  // project-assets-relative path for external/procedural meshes
    std::string MaterialRelPath;
    Mathematics::Matrix3x3 LocalAdjustment = Mathematics::Matrix3x3::Identity();
    bool NeedsLocalAdjustment = false;
    std::string ShadowCasting = "On";
};

MeshEmission ResolveMeshEmission(const ExpandedNode& node, ConvertState& state)
{
    MeshEmission info;

    if (const OwnedProperty* cs = node.FindProp("cast_shadow"))
    {
        const int64_t mode = cs->Value.AsInt(1);
        if (mode == 0) info.ShadowCasting = "Off";
        else if (mode == 3) info.ShadowCasting = "ShadowsOnly";
    }

    if (!node.ExternalModelResPath.empty() && state.Project)
    {
        bool isGltf = false;
        const std::filesystem::path absPath = ResolveGodotResourcePath(*state.Project, node.ExternalModelResPath);
        info.ModelRelPath = state.StageExternalModel(absPath, isGltf);
        if (!info.ModelRelPath.empty())
        {
            info.HasMesh = true;
            if (isGltf)
            {
                info.LocalAdjustment = ApplyGltfAlignment(Mathematics::Matrix3x3::Identity());
                info.NeedsLocalAdjustment = true;
            }
            info.MaterialRelPath = ResolveNodeMaterial(node, nullptr, state);
        }
        return info;
    }

    const OwnedProperty* meshProp = node.FindProp("mesh");
    if (!meshProp)
        return info;

    // External mesh file referenced directly via ExtResource (.obj / .glb / .gltf).
    if (const GodotExtResourceRef* extRef = meshProp->Value.TryExtRef(); extRef && meshProp->OwnerDoc && state.Project)
    {
        if (const GodotExtResource* ext = FindExtResource(meshProp->OwnerDoc->ExtResources, extRef->Id))
        {
            const std::filesystem::path absPath = ResolveGodotResourcePath(*state.Project, ext->Path);
            const std::string extLower = ToLowerAscii(absPath.extension().string());
            if (IsExternalMeshExtension(extLower))
            {
                bool isGltf = false;
                info.ModelRelPath = state.StageExternalModel(absPath, isGltf);
                if (!info.ModelRelPath.empty())
                {
                    info.HasMesh = true;
                    if (isGltf)
                    {
                        info.LocalAdjustment = ApplyGltfAlignment(Mathematics::Matrix3x3::Identity());
                        info.NeedsLocalAdjustment = true;
                    }
                    info.MaterialRelPath = ResolveNodeMaterial(node, nullptr, state);
                }
                return info;
            }
        }
    }

    ResolvedResource meshRes;
    if (!state.ResolveResource(*meshProp, meshRes) || !meshRes.Props)
        return info;

    info.MaterialRelPath = ResolveNodeMaterial(node, &meshRes, state);

    const std::string& type = meshRes.Type;
    if (type == "BoxMesh")
    {
        Mathematics::Vector3 size{1.0f, 1.0f, 1.0f};
        if (const GodotValue* v = meshRes.Props->Find("size"))
        {
            if (const auto* s = v->TryVec3())
                size = *s;
        }
        info.HasMesh = true;
        info.PrimitiveName = "Cube";
        if (std::abs(size.x - 1.0f) > 1.0e-4f || std::abs(size.y - 1.0f) > 1.0e-4f || std::abs(size.z - 1.0f) > 1.0e-4f)
        {
            info.LocalAdjustment = MakeDiag(size.x, size.y, size.z);
            info.NeedsLocalAdjustment = true;
        }
    }
    else if (type == "SphereMesh")
    {
        const float radius = meshRes.Props->Find("radius") ? meshRes.Props->Find("radius")->AsFloat(0.5f) : 0.5f;
        const float height = meshRes.Props->Find("height") ? meshRes.Props->Find("height")->AsFloat(radius * 2.0f) : radius * 2.0f;
        info.HasMesh = true;
        info.PrimitiveName = "Sphere";
        const float d = radius * 2.0f;
        if (std::abs(d - 1.0f) > 1.0e-4f || std::abs(height - 1.0f) > 1.0e-4f)
        {
            info.LocalAdjustment = MakeDiag(d, height, d);
            info.NeedsLocalAdjustment = true;
        }
    }
    else if (type == "PlaneMesh")
    {
        Mathematics::Vector2 size{2.0f, 2.0f};
        if (const GodotValue* v = meshRes.Props->Find("size"))
        {
            if (const auto* s = v->TryVec2())
                size = *s;
        }
        const int64_t orientation = meshRes.Props->Find("orientation")
                                        ? meshRes.Props->Find("orientation")->AsInt(1)
                                        : 1; // 0=X, 1=Y (default), 2=Z
        info.HasMesh = true;
        info.PrimitiveName = "Plane";
        Mathematics::Matrix3x3 adj = MakeDiag(size.x, 1.0f, size.y);
        if (orientation == 0)
            adj = MakeRotZ90() * adj;
        else if (orientation == 2)
            adj = MakeRotX90() * adj;
        info.LocalAdjustment = adj;
        info.NeedsLocalAdjustment = true;
    }
    else if (type == "QuadMesh")
    {
        Mathematics::Vector2 size{1.0f, 1.0f};
        if (const GodotValue* v = meshRes.Props->Find("size"))
        {
            if (const auto* s = v->TryVec2())
                size = *s;
        }
        info.HasMesh = true;
        info.PrimitiveName = "Plane";
        info.LocalAdjustment = MakeRotX90() * MakeDiag(size.x, 1.0f, size.y);
        info.NeedsLocalAdjustment = true;
    }
    else if (type == "CylinderMesh")
    {
        const float topR = meshRes.Props->Find("top_radius") ? meshRes.Props->Find("top_radius")->AsFloat(0.5f) : 0.5f;
        const float botR = meshRes.Props->Find("bottom_radius") ? meshRes.Props->Find("bottom_radius")->AsFloat(0.5f) : 0.5f;
        const float height = meshRes.Props->Find("height") ? meshRes.Props->Find("height")->AsFloat(2.0f) : 2.0f;
        const uint32_t segs = static_cast<uint32_t>(
            meshRes.Props->Find("radial_segments") ? std::max<int64_t>(3, meshRes.Props->Find("radial_segments")->AsInt(32)) : 32);
        const bool capTop = meshRes.Props->Find("cap_top") ? meshRes.Props->Find("cap_top")->AsBool(true) : true;
        const bool capBot = meshRes.Props->Find("cap_bottom") ? meshRes.Props->Find("cap_bottom")->AsBool(true) : true;
        info.ModelRelPath = state.GetOrWriteCylinderObj(topR, botR, height, segs, capTop, capBot);
        info.HasMesh = !info.ModelRelPath.empty();
    }
    else if (type == "CapsuleMesh")
    {
        const float radius = meshRes.Props->Find("radius") ? meshRes.Props->Find("radius")->AsFloat(0.5f) : 0.5f;
        const float height = meshRes.Props->Find("height") ? meshRes.Props->Find("height")->AsFloat(2.0f) : 2.0f;
        // Built-in Capsule has radius=0.5, totalHeight=2.0 (aspect 4:1).
        if (std::abs(height - 4.0f * radius) < 1.0e-3f)
        {
            info.HasMesh = true;
            info.PrimitiveName = "Capsule";
            const float s = radius * 2.0f;
            if (std::abs(s - 1.0f) > 1.0e-4f)
            {
                info.LocalAdjustment = MakeDiag(s, s, s);
                info.NeedsLocalAdjustment = true;
            }
        }
        else
        {
            const uint32_t segs = static_cast<uint32_t>(
                meshRes.Props->Find("radial_segments") ? std::max<int64_t>(6, meshRes.Props->Find("radial_segments")->AsInt(32)) : 32);
            const uint32_t rings = static_cast<uint32_t>(
                meshRes.Props->Find("rings") ? std::max<int64_t>(2, meshRes.Props->Find("rings")->AsInt(8)) : 8);
            info.ModelRelPath = state.GetOrWriteCapsuleObj(radius, height, segs, rings);
            info.HasMesh = !info.ModelRelPath.empty();
        }
    }
    else if (state.Report)
    {
        state.Report->Warnings.push_back("Unsupported Godot mesh type '" + type + "' on node '" + node.Name + "'");
    }
    return info;
}

void EmitMeshRendererLines(std::ostringstream& out, const MeshEmission& info)
{
    if (!info.PrimitiveName.empty())
        out << "MeshRenderer.meshPrimitive = " << info.PrimitiveName << "\n";
    else if (!info.ModelRelPath.empty())
        out << "MeshRenderer.meshAsset = [path=" << EscapeQuoted(info.ModelRelPath) << "]\n";

    if (!info.MaterialRelPath.empty())
        out << "MeshRenderer.material = [path=" << EscapeQuoted(info.MaterialRelPath) << "]\n";
    out << "MeshRenderer.renderLayers = [0]\n";
    out << "MeshRenderer.shadowCasting = " << info.ShadowCasting << "\n";
    out << "MeshRenderer.receiveShadows = true\n";
    out << "MeshRenderer.motionVectors = true\n";
}

void EmitWorldEnvironmentLines(std::ostringstream& out, const ExpandedNode& node, ConvertState& state)
{
    const OwnedProperty* envProp = node.FindProp("environment");
    if (!envProp)
        return;

    ResolvedResource envRes;
    if (!state.ResolveResource(*envProp, envRes) || !envRes.Props)
        return;

    const auto& ep = *envRes.Props;
    const int64_t bgMode = ep.Find("background_mode") ? ep.Find("background_mode")->AsInt(0) : 0;
    const float bgEnergy = ep.Find("background_energy_multiplier")
                               ? ep.Find("background_energy_multiplier")->AsFloat(1.0f)
                               : 1.0f;
    const float ambientEnergy = ep.Find("ambient_light_energy")
                                    ? ep.Find("ambient_light_energy")->AsFloat(1.0f)
                                    : 1.0f;
    const int64_t ambientSource = ep.Find("ambient_light_source")
                                      ? ep.Find("ambient_light_source")->AsInt(0)
                                      : 0;
    const float tonemapExposure = ep.Find("tonemap_exposure")
                                      ? ep.Find("tonemap_exposure")->AsFloat(1.0f)
                                      : 1.0f;
    state.TonemapExposure = std::max(0.01f, tonemapExposure);
    state.HasEnvironment = true;

    bool wroteSky = false;
    if (bgMode == 1) // Solid color
    {
        ColorLinear c{0.2f, 0.25f, 0.35f, 1.0f};
        if (const GodotValue* cv = ep.Find("background_color"))
        {
            if (const ColorSRGB* s = cv->TryColor())
                c = s->ToLinear();
        }
        out << "SkyEnvironment.Mode = 1\n";
        out << "SkyEnvironment.GradientSkyTopColor = " << FormatVec3(c.r, c.g, c.b) << "\n";
        out << "SkyEnvironment.GradientSkyHorizonColor = " << FormatVec3(c.r, c.g, c.b) << "\n";
        out << "SkyEnvironment.GradientSkyBottomColor = " << FormatVec3(c.r, c.g, c.b) << "\n";
        out << "SkyEnvironment.GradientSkyIntensity = " << FormatFloatStr(kDefaultGradientSkyNits * bgEnergy) << "\n";
        wroteSky = true;
    }
    else if (bgMode == 2) // Sky
    {
        if (const GodotValue* skyVal = ep.Find("sky"))
        {
            ResolvedResource skyRes;
            if (const GodotSubResourceRef* sRef = skyVal->TrySubRef())
            {
                if (const GodotSubResource* sr = FindSubResource(*envRes.SubResources, sRef->Id))
                {
                    skyRes.Type = sr->Type;
                    skyRes.Props = &sr->Properties;
                    skyRes.ExtResources = envRes.ExtResources;
                    skyRes.SubResources = envRes.SubResources;
                }
            }
            else if (const GodotExtResourceRef* eRef = skyVal->TryExtRef())
            {
                if (const GodotExtResource* er = FindExtResource(*envRes.ExtResources, eRef->Id); er && state.Project)
                {
                    const std::filesystem::path skyPath = ResolveGodotResourcePath(*state.Project, er->Path);
                    auto tres = std::make_unique<GodotResourceDocument>();
                    if (ParseGodotResourceFile(skyPath, *tres))
                    {
                        skyRes.Type = tres->Type;
                        skyRes.Props = &tres->Properties;
                        skyRes.ExtResources = &tres->ExtResources;
                        skyRes.SubResources = &tres->SubResources;
                        skyRes.LoadedExternal = std::move(tres);
                    }
                }
            }

            if (skyRes.Props)
            {
                if (const GodotValue* matVal = skyRes.Props->Find("sky_material"))
                {
                    std::string matType;
                    const GodotPropertyMap* matProps = nullptr;
                    std::unique_ptr<GodotResourceDocument> matTres;
                    if (const GodotSubResourceRef* msRef = matVal->TrySubRef())
                    {
                        if (const GodotSubResource* msr = FindSubResource(*skyRes.SubResources, msRef->Id))
                        {
                            matType = msr->Type;
                            matProps = &msr->Properties;
                        }
                    }
                    else if (const GodotExtResourceRef* meRef = matVal->TryExtRef())
                    {
                        if (const GodotExtResource* mer = FindExtResource(*skyRes.ExtResources, meRef->Id); mer && state.Project)
                        {
                            matTres = std::make_unique<GodotResourceDocument>();
                            if (ParseGodotResourceFile(ResolveGodotResourcePath(*state.Project, mer->Path), *matTres))
                            {
                                matType = matTres->Type;
                                matProps = &matTres->Properties;
                            }
                        }
                    }

                    if (matProps && matType == "ProceduralSkyMaterial")
                    {
                        auto linColor = [&](const char* key, ColorLinear def) -> ColorLinear {
                            if (const GodotValue* cv = matProps->Find(key))
                                if (const ColorSRGB* s = cv->TryColor())
                                    return s->ToLinear();
                            return def;
                        };
                        const ColorLinear top = linColor("sky_top_color", ColorSRGB(0.385f, 0.454f, 0.55f).ToLinear());
                        const ColorLinear hor = linColor("sky_horizon_color", ColorSRGB(0.646f, 0.656f, 0.67f).ToLinear());
                        const ColorLinear bot = linColor("ground_bottom_color", ColorSRGB(0.2f, 0.169f, 0.133f).ToLinear());
                        out << "SkyEnvironment.Mode = 1\n";
                        out << "SkyEnvironment.GradientSkyTopColor = " << FormatVec3(top.r, top.g, top.b) << "\n";
                        out << "SkyEnvironment.GradientSkyHorizonColor = " << FormatVec3(hor.r, hor.g, hor.b) << "\n";
                        out << "SkyEnvironment.GradientSkyBottomColor = " << FormatVec3(bot.r, bot.g, bot.b) << "\n";
                        out << "SkyEnvironment.GradientSkyIntensity = " << FormatFloatStr(kDefaultGradientSkyNits * bgEnergy) << "\n";
                        wroteSky = true;
                    }
                    else if (matProps && matType == "PhysicalSkyMaterial")
                    {
                        out << "SkyEnvironment.Mode = 0\n";
                        wroteSky = true;
                    }
                }
            }
        }
    }

    if (!wroteSky)
        out << "SkyEnvironment.Mode = 0\n";

    out << "SkyEnvironment.AutoSunMoon = false\n";
    out << "SkyEnvironment.TimeOfDayDrivesSunLight = false\n";
    out << "SkyEnvironment.ShowSun = " << (state.PrimaryDirectionalLightId.empty() ? "false" : "true") << "\n";
    out << "SkyEnvironment.ShowMoon = false\n";
    if (!state.PrimaryDirectionalLightId.empty())
        out << "SkyEnvironment.SunLight = " << EscapeQuoted(state.PrimaryDirectionalLightId) << "\n";
    out << "SkyEnvironment.IblIntensity = " << FormatFloatStr(std::clamp(ambientEnergy, 0.0f, 8.0f)) << "\n";

    if (ambientSource == 2 || ambientSource == 3)
    {
        ColorLinear amb{0.1f, 0.1f, 0.1f, 1.0f};
        if (const GodotValue* av = ep.Find("ambient_light_color"))
            if (const ColorSRGB* s = av->TryColor())
                amb = s->ToLinear();
        out << "AmbientLight.Mode = 0\n";
        out << "AmbientLight.Color = " << FormatVec3(amb.r, amb.g, amb.b) << "\n";
        out << "AmbientLight.Intensity = " << FormatFloatStr(kDefaultAmbientNits * ambientEnergy) << "\n";
        out << "AmbientLight.AffectSpecular = false\n";
    }

    const bool fogEnabled = ep.Find("fog_enabled") && ep.Find("fog_enabled")->AsBool(false);
    const bool glowEnabled = ep.Find("glow_enabled") && ep.Find("glow_enabled")->AsBool(false);
    const bool exposureAdjusted = std::abs(tonemapExposure - 1.0f) > 1.0e-3f;
    if (fogEnabled || glowEnabled || exposureAdjusted)
    {
        const int64_t tonemapMode = ep.Find("tonemap_mode") ? ep.Find("tonemap_mode")->AsInt(0) : 0;
        out << "PostProcessVolume.weight = 1\n";
        out << "PostProcessVolume.priority = 0\n";
        out << "PostProcessVolume.volumeLayers = all\n";
        out << "PostProcessVolume.look = " << (tonemapMode == 0 ? "Neutral" : "Filmic") << "\n";
        out << "PostProcessVolume.isGlobal = true\n";
        out << "PostProcessVolume.shape = 0\n";
        out << "PostProcessVolume.blendDistance = 1\n";

        if (fogEnabled)
        {
            ColorLinear fogColor = ColorSRGB(0.518f, 0.553f, 0.608f).ToLinear();
            if (const GodotValue* fv = ep.Find("fog_light_color"))
                if (const ColorSRGB* s = fv->TryColor())
                    fogColor = s->ToLinear();
            const float fogEnergy = ep.Find("fog_light_energy") ? ep.Find("fog_light_energy")->AsFloat(1.0f) : 1.0f;
            const float fogDensity = ep.Find("fog_density") ? ep.Find("fog_density")->AsFloat(0.01f) : 0.01f;
            const float fogBegin = ep.Find("fog_depth_begin") ? ep.Find("fog_depth_begin")->AsFloat(10.0f) : 10.0f;
            const float fogEnd = ep.Find("fog_depth_end") ? ep.Find("fog_depth_end")->AsFloat(0.0f) : 0.0f;
            const float maxDist = fogEnd > fogBegin + 1.0f
                                      ? fogEnd
                                      : std::clamp(3.0f / std::max(fogDensity, 0.0005f), 25.0f, 3000.0f);
            const float heightDensity = ep.Find("fog_height_density") ? ep.Find("fog_height_density")->AsFloat(0.0f) : 0.0f;
            const float fogHeight = ep.Find("fog_height") ? ep.Find("fog_height")->AsFloat(0.0f) : 0.0f;

            out << "HeightFogEffect.enabled = true\n";
            out << "HeightFogEffect.intensity = 1\n";
            out << "HeightFogEffect.density = " << FormatFloatStr(std::clamp(fogDensity * 25.0f, 0.05f, 1.0f)) << "\n";
            out << "HeightFogEffect.maxOpacity = 0.85\n";
            out << "HeightFogEffect.distanceFogEnabled = true\n";
            out << "HeightFogEffect.minDistance = " << FormatFloatStr(std::max(0.0f, fogBegin)) << "\n";
            out << "HeightFogEffect.smoothLength = " << FormatFloatStr(std::max(10.0f, maxDist * 0.15f)) << "\n";
            out << "HeightFogEffect.maxDistance = " << FormatFloatStr(maxDist) << "\n";
            out << "HeightFogEffect.colorMode = 0\n";
            out << "HeightFogEffect.emissive = "
                << FormatVec3(fogColor.r * fogEnergy, fogColor.g * fogEnergy, fogColor.b * fogEnergy) << "\n";
            out << "HeightFogEffect.skyEnabled = true\n";
            if (std::abs(heightDensity) > 1.0e-4f)
            {
                out << "HeightFogEffect.heightFogEnabled = true\n";
                out << "HeightFogEffect.baseHeight = " << FormatFloatStr(fogHeight) << "\n";
                out << "HeightFogEffect.transitionLength = "
                    << FormatFloatStr(std::clamp(1.0f / std::max(std::abs(heightDensity), 0.01f), 2.0f, 200.0f)) << "\n";
            }
        }
        if (glowEnabled)
        {
            const float intensity = ep.Find("glow_intensity") ? ep.Find("glow_intensity")->AsFloat(0.8f) : 0.8f;
            const float threshold = ep.Find("glow_hdr_threshold") ? ep.Find("glow_hdr_threshold")->AsFloat(1.0f) : 1.0f;
            out << "BloomEffect.enabled = true\n";
            out << "BloomEffect.intensity = " << FormatFloatStr(std::clamp(intensity * 0.5f, 0.0f, 2.0f)) << "\n";
            out << "BloomEffect.threshold = " << FormatFloatStr(std::max(0.0f, threshold)) << "\n";
        }
        if (exposureAdjusted)
        {
            out << "ExposureAdjustmentEffect.enabled = true\n";
            out << "ExposureAdjustmentEffect.compensation = " << FormatFloatStr(std::log2(state.TonemapExposure)) << "\n";
        }
    }
}

void EmitColliderLines(std::ostringstream& out, const ExpandedNode& node, const ExpandedNode* parentNode,
                       ConvertState& state)
{
    if (!state.Options.ImportColliders)
        return;

    const OwnedProperty* shapeProp = node.FindProp("shape");
    if (!shapeProp)
        return;
    ResolvedResource shapeRes;
    if (!state.ResolveResource(*shapeProp, shapeRes) || !shapeRes.Props)
        return;

    const bool isTrigger = parentNode && parentNode->Type == "Area3D";
    const uint32_t layer = isTrigger ? 3u : (parentNode && parentNode->Type == "StaticBody3D" ? 0u : 1u);

    const std::string& type = shapeRes.Type;
    if (type == "BoxShape3D")
    {
        Mathematics::Vector3 size{1.0f, 1.0f, 1.0f};
        if (const GodotValue* v = shapeRes.Props->Find("size"))
            if (const auto* s = v->TryVec3())
                size = *s;
        out << "PhysicsCollider.layer = " << layer << "\n";
        out << "PhysicsCollider.isTrigger = " << (isTrigger ? "true" : "false") << "\n";
        out << "BoxColliderShape.halfExtents = " << FormatVec3(size.x * 0.5f, size.y * 0.5f, size.z * 0.5f) << "\n";
        ++state.ColliderEntities;
    }
    else if (type == "SphereShape3D")
    {
        const float r = shapeRes.Props->Find("radius") ? shapeRes.Props->Find("radius")->AsFloat(0.5f) : 0.5f;
        out << "PhysicsCollider.layer = " << layer << "\n";
        out << "PhysicsCollider.isTrigger = " << (isTrigger ? "true" : "false") << "\n";
        out << "SphereColliderShape.radius = " << FormatFloatStr(std::max(0.01f, r)) << "\n";
        ++state.ColliderEntities;
    }
    else if (type == "CapsuleShape3D")
    {
        const float r = shapeRes.Props->Find("radius") ? shapeRes.Props->Find("radius")->AsFloat(0.5f) : 0.5f;
        const float h = shapeRes.Props->Find("height") ? shapeRes.Props->Find("height")->AsFloat(2.0f) : 2.0f;
        out << "PhysicsCollider.layer = " << layer << "\n";
        out << "PhysicsCollider.isTrigger = " << (isTrigger ? "true" : "false") << "\n";
        out << "CapsuleColliderShape.radius = " << FormatFloatStr(std::max(0.01f, r)) << "\n";
        out << "CapsuleColliderShape.halfHeight = " << FormatFloatStr(std::max(0.01f, h * 0.5f - r)) << "\n";
        out << "CapsuleColliderShape.axis = 1\n";
        ++state.ColliderEntities;
    }
    else if (type == "CylinderShape3D")
    {
        const float r = shapeRes.Props->Find("radius") ? shapeRes.Props->Find("radius")->AsFloat(0.5f) : 0.5f;
        const float h = shapeRes.Props->Find("height") ? shapeRes.Props->Find("height")->AsFloat(2.0f) : 2.0f;
        out << "PhysicsCollider.layer = " << layer << "\n";
        out << "PhysicsCollider.isTrigger = " << (isTrigger ? "true" : "false") << "\n";
        out << "BoxColliderShape.halfExtents = " << FormatVec3(r, h * 0.5f, r) << "\n";
        if (state.Report)
            state.Report->Warnings.push_back("Approximated CylinderShape3D with BoxColliderShape on '" + node.Name + "'");
        ++state.ColliderEntities;
    }
    else if (type == "WorldBoundaryShape3D")
    {
        out << "PhysicsCollider.layer = " << layer << "\n";
        out << "PhysicsCollider.isTrigger = " << (isTrigger ? "true" : "false") << "\n";
        out << "PlaneColliderShape.normal = (0, 1, 0)\n";
        out << "PlaneColliderShape.d = 0\n";
        out << "PlaneColliderShape.halfExtent = 1000\n";
        ++state.ColliderEntities;
    }
}

bool WriteTextFile(const std::filesystem::path& path, const std::string& content);

const GodotValue* FindDictEntry(const GodotValue::DictStorage& dict, std::string_view key)
{
    for (const auto& [k, v] : dict)
    {
        if (k == key)
            return &v;
    }
    return nullptr;
}

bool IsAudioFileExtension(std::string_view ext)
{
    return ext == ".wav" || ext == ".ogg" || ext == ".mp3";
}

bool ReadLoopFlagFromImportSidecar(const std::filesystem::path& sourcePath)
{
    std::filesystem::path importPath = sourcePath;
    importPath += ".import";
    std::ifstream in(importPath, std::ios::binary);
    if (!in.is_open())
        return false;
    std::string line;
    while (std::getline(in, line))
    {
        const std::string_view trimmed = TrimWhitespaceView(line);
        if (trimmed.starts_with("edit/loop=") || trimmed.starts_with("loop="))
        {
            const std::string_view val = TrimWhitespaceView(trimmed.substr(trimmed.find('=') + 1));
            if (val == "true" || val == "1")
                return true;
        }
        else if (trimmed.starts_with("edit/loop_mode="))
        {
            const std::string_view val = TrimWhitespaceView(trimmed.substr(trimmed.find('=') + 1));
            if (val != "0" && !val.empty())
                return true;
        }
    }
    return false;
}

uint16_t MapGodotAudioBus(std::string_view busName)
{
    const std::string lower = ToLowerAscii(std::string(busName));
    if (lower == "master") return 0u;
    if (lower == "music") return 1u;
    if (lower == "ui") return 3u;
    if (lower == "vo" || lower == "voice") return 4u;
    if (lower == "aux" || lower == "reverb") return 5u;
    return 2u; // SFX default
}

void EmitAudioEmitterLines(std::ostringstream& out, const ExpandedNode& node, ConvertState& state)
{
    const bool is3D = (node.Type == "AudioStreamPlayer3D");
    const OwnedProperty* streamProp = node.FindProp("stream");
    if (!streamProp || !streamProp->OwnerDoc || !state.Project)
    {
        if (state.Report)
            state.Report->Warnings.push_back("Audio node '" + node.Name + "' has no stream attached; skipped AudioEmitter");
        return;
    }

    std::filesystem::path audioSrcPath;
    bool streamLoop = false;
    if (const GodotExtResourceRef* extRef = streamProp->Value.TryExtRef())
    {
        const GodotExtResource* ext = FindExtResource(streamProp->OwnerDoc->ExtResources, extRef->Id);
        if (ext)
        {
            const std::filesystem::path absPath = ResolveGodotResourcePath(*state.Project, ext->Path);
            const std::string extLower = ToLowerAscii(absPath.extension().string());
            if (IsAudioFileExtension(extLower))
            {
                audioSrcPath = absPath;
                streamLoop = ReadLoopFlagFromImportSidecar(absPath);
            }
            else if (extLower == ".tres")
            {
                GodotResourceDocument tres;
                if (ParseGodotResourceFile(absPath, tres))
                {
                    if (const GodotValue* lv = tres.Properties.Find("loop"))
                        streamLoop = lv->AsBool(false);
                    else if (const GodotValue* lm = tres.Properties.Find("loop_mode"))
                        streamLoop = lm->AsInt(0) != 0;
                    for (const GodotExtResource& nested : tres.ExtResources)
                    {
                        const std::filesystem::path nestedPath = ResolveGodotResourcePath(*state.Project, nested.Path);
                        if (IsAudioFileExtension(ToLowerAscii(nestedPath.extension().string())))
                        {
                            audioSrcPath = nestedPath;
                            break;
                        }
                    }
                }
                if (audioSrcPath.empty() && state.Report)
                {
                    state.Report->Warnings.push_back("Audio node '" + node.Name + "' references embedded .tres stream '" +
                                                    ext->Path + "' without a standalone audio file; skipped AudioEmitter");
                }
            }
            else if (state.Report)
            {
                state.Report->Warnings.push_back("Audio node '" + node.Name + "' uses unsupported stream resource '" +
                                                ext->Path + "'");
            }
        }
    }
    else if (streamProp->Value.TrySubRef())
    {
        if (state.Report)
            state.Report->Warnings.push_back("Audio node '" + node.Name +
                                            "' uses inline sub-resource audio stream; skipped AudioEmitter");
        return;
    }

    if (audioSrcPath.empty())
        return;

    const std::string relAudioPath = state.StageAudioFile(audioSrcPath);
    if (relAudioPath.empty())
        return;

    const float volumeDb = node.FindProp("volume_db") ? node.FindProp("volume_db")->Value.AsFloat(0.0f) : 0.0f;
    const float linearVolume = (volumeDb <= -80.0f) ? 0.0f : std::pow(10.0f, volumeDb / 20.0f);
    const float pitchScale = node.FindProp("pitch_scale") ? node.FindProp("pitch_scale")->Value.AsFloat(1.0f) : 1.0f;
    const bool autoplay = node.FindProp("autoplay") ? node.FindProp("autoplay")->Value.AsBool(false) : false;
    bool loop = streamLoop;
    if (const OwnedProperty* lp = node.FindProp("loop"))
        loop = lp->Value.AsBool(streamLoop);

    uint16_t bus = 2u;
    if (const OwnedProperty* busProp = node.FindProp("bus"))
    {
        if (const std::string* busName = busProp->Value.TryString())
            bus = MapGodotAudioBus(*busName);
    }

    out << "AudioEmitter.clipGuid = [path=" << EscapeQuoted(relAudioPath) << "]\n";
    out << "AudioEmitter.spatialized = " << (is3D ? "true" : "false") << "\n";
    out << "AudioEmitter.loop = " << (loop ? "true" : "false") << "\n";
    out << "AudioEmitter.playOnStart = " << (autoplay ? "true" : "false") << "\n";
    out << "AudioEmitter.bus = " << bus << "\n";
    out << "AudioEmitter.volume = " << FormatFloatStr(std::max(0.0f, linearVolume)) << "\n";
    out << "AudioEmitter.pitch = " << FormatFloatStr(std::max(0.01f, pitchScale)) << "\n";

    if (is3D)
    {
        const float unitSize = node.FindProp("unit_size") ? node.FindProp("unit_size")->Value.AsFloat(1.0f) : 1.0f;
        const float maxDistance = node.FindProp("max_distance") ? node.FindProp("max_distance")->Value.AsFloat(0.0f) : 0.0f;
        const int64_t attenModel = node.FindProp("attenuation_model")
                                       ? node.FindProp("attenuation_model")->Value.AsInt(0)
                                       : 0;
        const char* attenName = "Inverse";
        if (attenModel == 1) attenName = "Exponential";
        else if (attenModel == 2) attenName = "Linear";
        else if (attenModel == 3) attenName = "None";

        out << "AudioEmitter.attenuation = " << attenName << "\n";
        out << "AudioEmitter.minDistance = " << FormatFloatStr(std::max(0.01f, unitSize)) << "\n";
        out << "AudioEmitter.maxDistance = " << FormatFloatStr(maxDistance > 0.0f ? maxDistance : 10000.0f) << "\n";
    }
    ++state.AudioEntities;
}

struct EmittedAnimClipInfo
{
    std::string ClipName;
    std::string RelPath;
    bool Loop = false;
    float Duration = 0.0f;
};

struct AnimKeyData
{
    float Time = 0.0f;
    float Translation[3] = {0.0f, 0.0f, 0.0f};
    float Rotation[4] = {0.0f, 0.0f, 0.0f, 1.0f};
    float Scale[3] = {1.0f, 1.0f, 1.0f};
};

struct AnimChannelData
{
    uint32_t BoneIndex = 0;
    std::string TargetName;
    std::string Path; // "Translation" | "Rotation" | "Scale" | "MorphWeight"
    std::string Interpolation = "Linear"; // "Linear" | "Step"
    std::vector<AnimKeyData> Keys;
};

void EnsureQuatSignContinuity(std::vector<AnimKeyData>& keys)
{
    for (size_t i = 1; i < keys.size(); ++i)
    {
        const float* p = keys[i - 1].Rotation;
        float* c = keys[i].Rotation;
        const float dot = p[0] * c[0] + p[1] * c[1] + p[2] * c[2] + p[3] * c[3];
        if (dot < 0.0f)
        {
            c[0] = -c[0];
            c[1] = -c[1];
            c[2] = -c[2];
            c[3] = -c[3];
        }
    }
}

std::string ExtractTrackLeafTarget(std::string_view trackPath, std::string_view fallbackRoot,
                                   std::string_view& outSubProp)
{
    const size_t colon = trackPath.find(':');
    std::string_view nodePart = trackPath;
    outSubProp = {};
    if (colon != std::string_view::npos)
    {
        nodePart = trackPath.substr(0, colon);
        outSubProp = trackPath.substr(colon + 1);
    }
    if (nodePart.empty() || nodePart == ".")
        return std::string(fallbackRoot);
    const size_t slash = nodePart.rfind('/');
    if (slash != std::string_view::npos)
        return std::string(nodePart.substr(slash + 1));
    return std::string(nodePart);
}

bool EmitGodotAnimationResource(const std::string& clipName,
                                const GodotPropertyMap& animProps,
                                std::string_view rootNodeName,
                                ConvertState& state,
                                EmittedAnimClipInfo& outInfo)
{
    const float authoredLength = animProps.Find("length") ? animProps.Find("length")->AsFloat(0.0f) : 0.0f;
    const int64_t loopMode = animProps.Find("loop_mode") ? animProps.Find("loop_mode")->AsInt(0) : 0;

    std::vector<int32_t> trackIndices;
    animProps.ForEach([&](const std::string& key, const GodotValue&) {
        if (!key.starts_with("tracks/"))
            return;
        const size_t secondSlash = key.find('/', 7);
        if (secondSlash == std::string::npos)
            return;
        const std::string idxStr = key.substr(7, secondSlash - 7);
        int32_t idx = 0;
        if (idxStr.empty() || !std::all_of(idxStr.begin(), idxStr.end(), [](unsigned char c) { return std::isdigit(c); }))
            return;
        idx = std::stoi(idxStr);
        if (std::find(trackIndices.begin(), trackIndices.end(), idx) == trackIndices.end())
            trackIndices.push_back(idx);
    });
    std::sort(trackIndices.begin(), trackIndices.end());

    std::vector<AnimChannelData> channels;
    float maxTime = std::max(0.0f, authoredLength);
    uint32_t nextBoneIdx = 0;

    for (const int32_t idx : trackIndices)
    {
        const std::string prefix = "tracks/" + std::to_string(idx) + "/";
        if (const GodotValue* en = animProps.Find(prefix + "enabled"); en && !en->AsBool(true))
            continue;
        const GodotValue* typeVal = animProps.Find(prefix + "type");
        const GodotValue* pathVal = animProps.Find(prefix + "path");
        const GodotValue* keysVal = animProps.Find(prefix + "keys");
        if (!typeVal || !pathVal || !keysVal)
            continue;
        const std::string* trackType = typeVal->TryString();
        const std::string* trackPath = pathVal->TryString();
        if (!trackType || !trackPath)
            continue;

        int64_t interpMode = 1; // LINEAR
        if (const GodotValue* iv = animProps.Find(prefix + "interp"))
            interpMode = iv->AsInt(1);
        else if (const GodotValue* iv2 = animProps.Find(prefix + "interpolation"))
            interpMode = iv2->AsInt(1);

        std::string_view subProp;
        const std::string nodeTarget = ExtractTrackLeafTarget(*trackPath, rootNodeName, subProp);

        AnimChannelData ch;
        ch.BoneIndex = nextBoneIdx++;
        ch.TargetName = nodeTarget;
        ch.Interpolation = (interpMode == 0) ? "Step" : "Linear";

        auto appendVec3FromDict = [&](const GodotValue::DictStorage& dict, bool convertPos) {
            const GodotValue* timesV = FindDictEntry(dict, "times");
            const GodotValue* valsV = FindDictEntry(dict, "values");
            const auto* times = timesV ? timesV->TryArray() : nullptr;
            const auto* vals = valsV ? valsV->TryArray() : nullptr;
            if (!times || !vals)
                return;
            const size_t n = std::min(times->size(), vals->size());
            for (size_t k = 0; k < n; ++k)
            {
                const auto* v = (*vals)[k].TryVec3();
                if (!v)
                    continue;
                AnimKeyData key;
                key.Time = (*times)[k].AsFloat(0.0f);
                if (convertPos)
                {
                    const Mathematics::Vector3 p = ConvertGodotPosition(*v);
                    key.Translation[0] = p.x;
                    key.Translation[1] = p.y;
                    key.Translation[2] = p.z;
                }
                else
                {
                    key.Scale[0] = v->x;
                    key.Scale[1] = v->y;
                    key.Scale[2] = v->z;
                }
                ch.Keys.push_back(key);
            }
        };

        if (*trackType == "position_3d")
        {
            ch.Path = "Translation";
            if (const auto* arr = keysVal->TryArray())
            {
                for (size_t i = 0; i + 4 < arr->size(); i += 5)
                {
                    AnimKeyData key;
                    key.Time = (*arr)[i].AsFloat(0.0f);
                    const Mathematics::Vector3 p = ConvertGodotPosition(
                        {(*arr)[i + 2].AsFloat(0.0f), (*arr)[i + 3].AsFloat(0.0f), (*arr)[i + 4].AsFloat(0.0f)});
                    key.Translation[0] = p.x;
                    key.Translation[1] = p.y;
                    key.Translation[2] = p.z;
                    ch.Keys.push_back(key);
                }
            }
            else if (const auto* dict = keysVal->TryDict())
            {
                appendVec3FromDict(*dict, true);
            }
        }
        else if (*trackType == "rotation_3d")
        {
            ch.Path = "Rotation";
            if (const auto* arr = keysVal->TryArray())
            {
                for (size_t i = 0; i + 5 < arr->size(); i += 6)
                {
                    AnimKeyData key;
                    key.Time = (*arr)[i].AsFloat(0.0f);
                    const Mathematics::Quaternion q = ConvertGodotQuaternion(Mathematics::Quaternion(
                        (*arr)[i + 5].AsFloat(1.0f), (*arr)[i + 2].AsFloat(0.0f),
                        (*arr)[i + 3].AsFloat(0.0f), (*arr)[i + 4].AsFloat(0.0f)));
                    const auto& g = q.GetGLM();
                    key.Rotation[0] = g.x;
                    key.Rotation[1] = g.y;
                    key.Rotation[2] = g.z;
                    key.Rotation[3] = g.w;
                    ch.Keys.push_back(key);
                }
            }
            else if (const auto* dict = keysVal->TryDict())
            {
                const GodotValue* timesV = FindDictEntry(*dict, "times");
                const GodotValue* valsV = FindDictEntry(*dict, "values");
                const auto* times = timesV ? timesV->TryArray() : nullptr;
                const auto* vals = valsV ? valsV->TryArray() : nullptr;
                if (times && vals)
                {
                    const size_t n = std::min(times->size(), vals->size());
                    for (size_t k = 0; k < n; ++k)
                    {
                        const auto* qv = (*vals)[k].TryQuat();
                        if (!qv)
                            continue;
                        AnimKeyData key;
                        key.Time = (*times)[k].AsFloat(0.0f);
                        const Mathematics::Quaternion q = ConvertGodotQuaternion(*qv);
                        const auto& g = q.GetGLM();
                        key.Rotation[0] = g.x;
                        key.Rotation[1] = g.y;
                        key.Rotation[2] = g.z;
                        key.Rotation[3] = g.w;
                        ch.Keys.push_back(key);
                    }
                }
            }
        }
        else if (*trackType == "scale_3d")
        {
            ch.Path = "Scale";
            if (const auto* arr = keysVal->TryArray())
            {
                for (size_t i = 0; i + 4 < arr->size(); i += 5)
                {
                    AnimKeyData key;
                    key.Time = (*arr)[i].AsFloat(0.0f);
                    key.Scale[0] = (*arr)[i + 2].AsFloat(1.0f);
                    key.Scale[1] = (*arr)[i + 3].AsFloat(1.0f);
                    key.Scale[2] = (*arr)[i + 4].AsFloat(1.0f);
                    ch.Keys.push_back(key);
                }
            }
            else if (const auto* dict = keysVal->TryDict())
            {
                appendVec3FromDict(*dict, false);
            }
        }
        else if (*trackType == "blend_shape")
        {
            ch.Path = "MorphWeight";
            std::string morphName(subProp);
            if (morphName.starts_with("blend_shapes/"))
                morphName.erase(0, 13);
            if (!morphName.empty())
                ch.TargetName = morphName;
            if (const auto* arr = keysVal->TryArray())
            {
                for (size_t i = 0; i + 2 < arr->size(); i += 3)
                {
                    AnimKeyData key;
                    key.Time = (*arr)[i].AsFloat(0.0f);
                    key.Translation[0] = (*arr)[i + 2].AsFloat(0.0f);
                    ch.Keys.push_back(key);
                }
            }
            else if (const auto* dict = keysVal->TryDict())
            {
                const GodotValue* timesV = FindDictEntry(*dict, "times");
                const GodotValue* valsV = FindDictEntry(*dict, "values");
                const auto* times = timesV ? timesV->TryArray() : nullptr;
                const auto* vals = valsV ? valsV->TryArray() : nullptr;
                if (times && vals)
                {
                    const size_t n = std::min(times->size(), vals->size());
                    for (size_t k = 0; k < n; ++k)
                    {
                        AnimKeyData key;
                        key.Time = (*times)[k].AsFloat(0.0f);
                        key.Translation[0] = (*vals)[k].AsFloat(0.0f);
                        ch.Keys.push_back(key);
                    }
                }
            }
        }
        else if (*trackType == "value")
        {
            const auto* dict = keysVal->TryDict();
            if (!dict)
                continue;
            if (const GodotValue* upd = FindDictEntry(*dict, "update"); upd && upd->AsInt(0) == 1)
                ch.Interpolation = "Step";
            if (subProp == "position")
            {
                ch.Path = "Translation";
                appendVec3FromDict(*dict, true);
            }
            else if (subProp == "scale")
            {
                ch.Path = "Scale";
                appendVec3FromDict(*dict, false);
            }
            else if (subProp == "rotation" || subProp == "quaternion")
            {
                ch.Path = "Rotation";
                const GodotValue* timesV = FindDictEntry(*dict, "times");
                const GodotValue* valsV = FindDictEntry(*dict, "values");
                const auto* times = timesV ? timesV->TryArray() : nullptr;
                const auto* vals = valsV ? valsV->TryArray() : nullptr;
                if (times && vals)
                {
                    const size_t n = std::min(times->size(), vals->size());
                    for (size_t k = 0; k < n; ++k)
                    {
                        Mathematics::Quaternion q = Mathematics::Quaternion::Identity();
                        if (const auto* qv = (*vals)[k].TryQuat())
                            q = ConvertGodotQuaternion(*qv);
                        else if (const auto* ev = (*vals)[k].TryVec3())
                            q = GodotEulerToLuciaQuaternion(*ev);
                        else
                            continue;
                        AnimKeyData key;
                        key.Time = (*times)[k].AsFloat(0.0f);
                        const auto& g = q.GetGLM();
                        key.Rotation[0] = g.x;
                        key.Rotation[1] = g.y;
                        key.Rotation[2] = g.z;
                        key.Rotation[3] = g.w;
                        ch.Keys.push_back(key);
                    }
                }
            }
            else if (subProp.starts_with("blend_shapes/"))
            {
                ch.Path = "MorphWeight";
                ch.TargetName = std::string(subProp.substr(13));
                const GodotValue* timesV = FindDictEntry(*dict, "times");
                const GodotValue* valsV = FindDictEntry(*dict, "values");
                const auto* times = timesV ? timesV->TryArray() : nullptr;
                const auto* vals = valsV ? valsV->TryArray() : nullptr;
                if (times && vals)
                {
                    const size_t n = std::min(times->size(), vals->size());
                    for (size_t k = 0; k < n; ++k)
                    {
                        AnimKeyData key;
                        key.Time = (*times)[k].AsFloat(0.0f);
                        key.Translation[0] = (*vals)[k].AsFloat(0.0f);
                        ch.Keys.push_back(key);
                    }
                }
            }
            else
            {
                if (state.Report)
                {
                    state.Report->Warnings.push_back("Unsupported animation value track '" + *trackPath +
                                                    "' in clip '" + clipName + "'");
                }
                continue;
            }
        }
        else
        {
            if (state.Report)
            {
                state.Report->Warnings.push_back("Unsupported animation track type '" + *trackType +
                                                "' in clip '" + clipName + "'");
            }
            continue;
        }

        if (ch.Keys.empty())
            continue;

        std::sort(ch.Keys.begin(), ch.Keys.end(),
                  [](const AnimKeyData& a, const AnimKeyData& b) { return a.Time < b.Time; });
        if (ch.Path == "Rotation")
            EnsureQuatSignContinuity(ch.Keys);
        maxTime = std::max(maxTime, ch.Keys.back().Time);
        channels.push_back(std::move(ch));
    }

    if (channels.empty())
        return false;

    nlohmann::json root;
    root["version"] = 1;
    root["duration"] = maxTime;
    root["selectedAnimationIndex"] = 0;
    nlohmann::json channelsJson = nlohmann::json::array();
    for (const AnimChannelData& ch : channels)
    {
        nlohmann::json keysJson = nlohmann::json::array();
        for (const AnimKeyData& k : ch.Keys)
        {
            keysJson.push_back({
                {"time", k.Time},
                {"translation", {k.Translation[0], k.Translation[1], k.Translation[2]}},
                {"rotation", {k.Rotation[0], k.Rotation[1], k.Rotation[2], k.Rotation[3]}},
                {"scale", {k.Scale[0], k.Scale[1], k.Scale[2]}},
                {"inTangent", {0.0f, 0.0f, 0.0f, 0.0f}},
                {"outTangent", {0.0f, 0.0f, 0.0f, 0.0f}},
                {"inWeight", {0.33333334f, 0.33333334f, 0.33333334f, 0.33333334f}},
                {"outWeight", {0.33333334f, 0.33333334f, 0.33333334f, 0.33333334f}},
            });
        }
        channelsJson.push_back({
            {"boneIndex", ch.BoneIndex},
            {"targetName", ch.TargetName},
            {"path", ch.Path},
            {"interpolation", ch.Interpolation},
            {"keys", std::move(keysJson)},
        });
    }
    root["channels"] = std::move(channelsJson);

    const std::string text = root.dump(2);
    const std::string key = clipName + ":" + std::to_string(Hashing::Fnv1a64(text));
    if (const std::string* cached = state.EmittedAnimations.Find(key))
    {
        outInfo = {clipName, *cached, loopMode != 0, maxTime};
        return true;
    }

    const std::string stem = SanitizeId(clipName, "clip");
    const uint64_t hash = Hashing::Fnv1a64(key);
    const std::string fileName = stem + "_" + std::to_string(hash & 0xFFFFu) + ".anim";
    const std::string relPath = MakeGenericRelativePath(state.Options.RelativeDestination, "Animations_Godot", fileName);
    const std::filesystem::path dstPath = state.Options.StageAssetsRoot / PathFromUtf8(relPath);

    if (!WriteTextFile(dstPath, text))
    {
        if (state.Report)
            state.Report->Warnings.push_back("Failed to write animation clip: " + PathToUtf8(dstPath));
        return false;
    }
    state.EmittedAnimations.InsertOrAssign(key, relPath);
    if (state.Report)
    {
        state.Report->EmittedFiles.push_back(dstPath);
        ++state.Report->AnimationsEmitted;
    }
    outInfo = {clipName, relPath, loopMode != 0, maxTime};
    return true;
}

const ExpandedNode* ResolveRelativeNode(const ExpandedNode& from, std::string_view relPath)
{
    if (relPath.empty() || relPath == ".")
        return &from;
    const ExpandedNode* cur = &from;
    size_t pos = 0;
    while (cur && pos < relPath.size())
    {
        const size_t slash = relPath.find('/', pos);
        const std::string_view seg = (slash == std::string_view::npos)
                                         ? relPath.substr(pos)
                                         : relPath.substr(pos, slash - pos);
        if (seg == "..")
            cur = cur->ParentNode;
        else if (!seg.empty() && seg != ".")
            cur = const_cast<ExpandedNode*>(cur)->FindChildByName(seg);
        if (slash == std::string_view::npos)
            break;
        pos = slash + 1;
    }
    return cur;
}

bool TryFindGltfModelInSubtree(const ExpandedNode& node, ConvertState& state,
                               std::string& outModelRelPath, std::filesystem::path& outAbsPath)
{
    auto tryResPath = [&](const std::string& resPath) -> bool {
        if (resPath.empty() || !state.Project)
            return false;
        const std::filesystem::path absPath = ResolveGodotResourcePath(*state.Project, resPath);
        const std::string ext = ToLowerAscii(absPath.extension().string());
        if (ext != ".glb" && ext != ".gltf")
            return false;
        if (state.GetGltfAnimationNames(absPath).empty())
            return false;
        bool isGltf = false;
        const std::string rel = state.StageExternalModel(absPath, isGltf);
        if (rel.empty())
            return false;
        outModelRelPath = rel;
        outAbsPath = absPath;
        return true;
    };

    if (!node.ExternalModelResPath.empty() && tryResPath(node.ExternalModelResPath))
        return true;
    if (const OwnedProperty* mp = node.FindProp("mesh"); mp && mp->OwnerDoc)
    {
        if (const GodotExtResourceRef* er = mp->Value.TryExtRef())
        {
            if (const GodotExtResource* ext = FindExtResource(mp->OwnerDoc->ExtResources, er->Id))
            {
                if (tryResPath(ext->Path))
                    return true;
            }
        }
    }
    for (const auto& child : node.Children)
    {
        if (child && TryFindGltfModelInSubtree(*child, state, outModelRelPath, outAbsPath))
            return true;
    }
    return false;
}

void EmitAnimationPlayerLines(std::ostringstream& out, const ExpandedNode& node, ConvertState& state)
{
    std::string autoplay;
    if (const OwnedProperty* ap = node.FindProp("autoplay"))
        if (const std::string* s = ap->Value.TryString())
            autoplay = *s;
    const float speedScale = node.FindProp("speed_scale") ? node.FindProp("speed_scale")->Value.AsFloat(1.0f) : 1.0f;

    std::string rootPathStr = "..";
    if (const OwnedProperty* rp = node.FindProp("root_node"))
        if (const std::string* s = rp->Value.TryString(); s && !s->empty())
            rootPathStr = *s;
    const ExpandedNode* targetNode = ResolveRelativeNode(node, rootPathStr);
    const std::string targetName = targetNode ? targetNode->Name : std::string{};

    std::vector<EmittedAnimClipInfo> emittedClips;
    if (const OwnedProperty* libsProp = node.FindProp("libraries"); libsProp && libsProp->OwnerDoc)
    {
        if (const auto* libsDict = libsProp->Value.TryDict())
        {
            for (const auto& [libName, libRefVal] : *libsDict)
            {
                OwnedProperty libOwned{libRefVal, libsProp->OwnerDoc};
                ResolvedResource libRes;
                if (!state.ResolveResource(libOwned, libRes) || !libRes.Props)
                    continue;
                const GodotValue* dataVal = libRes.Props->Find("_data");
                const auto* dataDict = dataVal ? dataVal->TryDict() : nullptr;
                if (!dataDict)
                    continue;
                for (const auto& [animName, animRefVal] : *dataDict)
                {
                    const std::string fullName = libName.empty() ? animName : (libName + "/" + animName);
                    GodotPropertyMap const* animProps = nullptr;
                    std::unique_ptr<GodotResourceDocument> extAnimDoc;
                    if (const GodotSubResourceRef* sRef = animRefVal.TrySubRef())
                    {
                        if (const GodotSubResource* sub = FindSubResource(*libRes.SubResources, sRef->Id))
                            animProps = &sub->Properties;
                    }
                    else if (const GodotExtResourceRef* eRef = animRefVal.TryExtRef(); eRef && state.Project)
                    {
                        if (const GodotExtResource* ext = FindExtResource(*libRes.ExtResources, eRef->Id))
                        {
                            const std::filesystem::path absPath = ResolveGodotResourcePath(*state.Project, ext->Path);
                            if (ToLowerAscii(absPath.extension().string()) == ".tres")
                            {
                                extAnimDoc = std::make_unique<GodotResourceDocument>();
                                std::string err;
                                if (ParseGodotResourceFile(absPath, *extAnimDoc, &err))
                                    animProps = &extAnimDoc->Properties;
                                else if (state.Report)
                                    state.Report->Warnings.push_back(err);
                            }
                        }
                    }
                    if (!animProps)
                        continue;

                    EmittedAnimClipInfo info;
                    if (EmitGodotAnimationResource(fullName, *animProps, targetName, state, info))
                        emittedClips.push_back(std::move(info));
                }
            }
        }
    }

    if (!emittedClips.empty())
    {
        const EmittedAnimClipInfo* selected = nullptr;
        bool matchedAutoplay = false;
        if (!autoplay.empty())
        {
            for (const auto& clip : emittedClips)
            {
                if (clip.ClipName == autoplay ||
                    clip.ClipName.ends_with("/" + autoplay))
                {
                    selected = &clip;
                    matchedAutoplay = true;
                    break;
                }
            }
        }
        if (!selected)
        {
            for (const auto& clip : emittedClips)
            {
                if (clip.ClipName != "RESET" && !clip.ClipName.ends_with("/RESET"))
                {
                    selected = &clip;
                    break;
                }
            }
        }
        if (!selected)
            selected = &emittedClips.front();

        out << "Animator.active = true\n";
        out << "Animator.autoPlayOnEnterPlayMode = " << (matchedAutoplay ? "true" : "false") << "\n";
        out << "Animator.source = Clip\n";
        out << "Animator.clipGuid = [path=" << EscapeQuoted(selected->RelPath) << "]\n";
        out << "Animator.assignedAnimation = " << EscapeQuoted(selected->ClipName) << "\n";
        if (!targetName.empty())
            out << "Animator.rootNode = " << EscapeQuoted(targetName) << "\n";
        out << "Animator.speedScale = " << FormatFloatStr(speedScale) << "\n";
        out << "Animator.loop = " << (selected->Loop ? "true" : "false") << "\n";
        ++state.AnimatorEntities;
        return;
    }

    // Fallback: preserve embedded .glb/.gltf animation reference on the targeted subtree.
    if (targetNode)
    {
        std::string modelRel;
        std::filesystem::path modelAbs;
        if (TryFindGltfModelInSubtree(*targetNode, state, modelRel, modelAbs))
        {
            const auto& names = state.GetGltfAnimationNames(modelAbs);
            uint32_t animIdx = 0;
            bool matchedAutoplay = false;
            if (!autoplay.empty())
            {
                for (size_t i = 0; i < names.size(); ++i)
                {
                    if (names[i] == autoplay)
                    {
                        animIdx = static_cast<uint32_t>(i);
                        matchedAutoplay = true;
                        break;
                    }
                }
            }
            const std::string chosenName = animIdx < names.size() ? names[animIdx] : std::string{};
            out << "Animator.active = true\n";
            out << "Animator.autoPlayOnEnterPlayMode = " << (matchedAutoplay ? "true" : "false") << "\n";
            out << "Animator.source = Clip\n";
            out << "Animator.clipSourceModelGuid = [path=" << EscapeQuoted(modelRel) << "]\n";
            out << "Animator.clipSourceAnimationIndex = " << animIdx << "\n";
            if (!chosenName.empty())
                out << "Animator.assignedAnimation = " << EscapeQuoted(chosenName) << "\n";
            if (!targetName.empty())
                out << "Animator.rootNode = " << EscapeQuoted(targetName) << "\n";
            out << "Animator.speedScale = " << FormatFloatStr(speedScale) << "\n";
            out << "Animator.loop = true\n";
            ++state.AnimatorEntities;
            return;
        }
    }

    if (state.Report)
        state.Report->Warnings.push_back("AnimationPlayer '" + node.Name + "' contained no convertible animation tracks");
}

void EmitParticleEmitterLines(std::ostringstream& out, const ExpandedNode& node, ConvertState& state)
{
    const uint32_t amount = static_cast<uint32_t>(std::clamp<int64_t>(
        node.FindProp("amount") ? node.FindProp("amount")->Value.AsInt(8) : 8, 0, 4096));
    const float lifetime = std::max(0.05f, node.FindProp("lifetime") ? node.FindProp("lifetime")->Value.AsFloat(1.0f) : 1.0f);
    const bool oneShot = node.FindProp("one_shot") ? node.FindProp("one_shot")->Value.AsBool(false) : false;
    const bool emitting = node.FindProp("emitting") ? node.FindProp("emitting")->Value.AsBool(true) : true;
    const float speedScale = std::max(0.0f, node.FindProp("speed_scale") ? node.FindProp("speed_scale")->Value.AsFloat(1.0f) : 1.0f);
    const float preprocess = std::clamp(node.FindProp("preprocess") ? node.FindProp("preprocess")->Value.AsFloat(0.0f) : 0.0f, 0.0f, 60.0f);
    const bool localCoords = node.FindProp("local_coords") ? node.FindProp("local_coords")->Value.AsBool(false) : false;

    if (node.Type == "GPUParticles3D")
    {
        if (const OwnedProperty* procProp = node.FindProp("process_material"))
        {
            ResolvedResource procRes;
            if (state.ResolveResource(*procProp, procRes) && procRes.Type == "ShaderMaterial" && state.Report)
            {
                state.Report->Warnings.push_back(
                    "GPUParticles3D '" + node.Name +
                    "' uses ShaderMaterial process_material; shader-driven particle behavior is not converted");
            }
        }
    }

    nlohmann::json processor;
    if (oneShot)
    {
        processor = {
            {"type", "emitBurst"},
            {"id", 2},
            {"label", "Burst"},
            {"stage", "emission"},
            {"parameters", {{"time", 0.0f}, {"count", amount}, {"repeatInterval", 0.0f}}},
        };
    }
    else
    {
        const float rate = static_cast<float>(amount) / lifetime;
        processor = {
            {"type", "emitRate"},
            {"id", 2},
            {"label", "Continuous Emission"},
            {"stage", "emission"},
            {"parameters", {{"rate", {{"mode", "constant"}, {"value", rate}}}}},
        };
    }

    const nlohmann::json stack = {
        {"version", 1},
        {"entryPhase", 1},
        {"lifetime", lifetime},
        {"phases", nlohmann::json::array({{
            {"id", 1},
            {"label", "Spawn"},
            {"processors", nlohmann::json::array({processor})},
        }})},
    };
    const std::string stackText = stack.dump(2);
    const std::string stackKey = std::to_string(Hashing::Fnv1a64(stackText));
    std::string relStackPath;
    if (const std::string* cached = state.EmittedParticleStacks.Find(stackKey))
    {
        relStackPath = *cached;
    }
    else
    {
        const std::string stem = SanitizeId(node.Name, "particles");
        const std::string fileName = stem + "_" + std::to_string(Hashing::Fnv1a64(stackKey) & 0xFFFFu) + ".particlestack";
        relStackPath = MakeGenericRelativePath(state.Options.RelativeDestination, "Particles_Godot", fileName);
        const std::filesystem::path dstPath = state.Options.StageAssetsRoot / PathFromUtf8(relStackPath);
        if (WriteTextFile(dstPath, stackText))
        {
            state.EmittedParticleStacks.InsertOrAssign(stackKey, relStackPath);
            if (state.Report)
            {
                state.Report->EmittedFiles.push_back(dstPath);
                ++state.Report->ParticleStacksEmitted;
            }
        }
        else
        {
            relStackPath.clear();
            if (state.Report)
                state.Report->Warnings.push_back("Failed to write particle stack: " + PathToUtf8(dstPath));
        }
    }

    if (!relStackPath.empty())
        out << "ParticleEmitter3D.Stack = [path=" << EscapeQuoted(relStackPath) << "]\n";
    out << "ParticleEmitter3D.Emitting = " << (emitting ? "true" : "false") << "\n";
    out << "ParticleEmitter3D.Amount = " << amount << "\n";
    out << "ParticleEmitter3D.PrewarmSeconds = " << FormatFloatStr(preprocess) << "\n";
    out << "ParticleEmitter3D.SimulationSpeed = " << FormatFloatStr(speedScale) << "\n";
    out << "ParticleEmitter3D.Dimension = World3D\n";
    out << "ParticleEmitter3D.LocalSpace = " << (localCoords ? "true" : "false") << "\n";
    ++state.ParticleEntities;
}

bool IsKnownPassthroughNodeType(std::string_view type)
{
    return type.empty() || type == "Node" || type == "Node3D" || type == "Node2D" ||
           type == "Marker3D" || type == "CanvasLayer" || type == "Control" ||
           type == "Area3D" || type == "StaticBody3D" || type == "RigidBody3D" ||
           type == "CharacterBody3D" || type == "AnimatableBody3D" ||
           type == "Skeleton3D" || type == "BoneAttachment3D" || type == "MeshInstance3D";
}

void AssignEntityIdsAndFindPrimarySun(ExpandedNode& node, const ExpandedNode* parentNode,
                                      const std::string& parentId, ConvertState& state)
{
    node.ParentNode = parentNode;
    node.ParentEntityId = parentId;
    node.EntityId = state.AllocateEntityId(parentId.empty() ? node.Name : (parentId + "_" + node.Name));
    if (state.PrimaryDirectionalLightId.empty() && node.Type == "DirectionalLight3D")
        state.PrimaryDirectionalLightId = node.EntityId;
    for (auto& child : node.Children)
    {
        if (child)
            AssignEntityIdsAndFindPrimarySun(*child, &node, node.EntityId, state);
    }
}

void MarkAnimationPlayerTargets(ExpandedNode& node)
{
    if (node.Type == "AnimationPlayer")
    {
        std::string rootPathStr = "..";
        if (const OwnedProperty* rp = node.FindProp("root_node"))
            if (const std::string* s = rp->Value.TryString(); s && !s->empty())
                rootPathStr = *s;
        if (const ExpandedNode* target = ResolveRelativeNode(node, rootPathStr))
        {
            const_cast<ExpandedNode*>(target)->TargetedByAnimationPlayer = true;
            for (const auto& child : target->Children)
            {
                if (child)
                    child->TargetedByAnimationPlayer = true;
            }
        }
    }
    for (auto& child : node.Children)
    {
        if (child)
            MarkAnimationPlayerTargets(*child);
    }
}

void MaybeEmitEmbeddedGltfAnimator(std::ostringstream& out, const ExpandedNode& node,
                                   const MeshEmission& meshInfo, ConvertState& state)
{
    if (node.TargetedByAnimationPlayer || meshInfo.ModelRelPath.empty() || !state.Project)
        return;

    std::filesystem::path absPath;
    if (!node.ExternalModelResPath.empty())
        absPath = ResolveGodotResourcePath(*state.Project, node.ExternalModelResPath);
    else if (const OwnedProperty* mp = node.FindProp("mesh"); mp && mp->OwnerDoc)
    {
        if (const GodotExtResourceRef* er = mp->Value.TryExtRef())
            if (const GodotExtResource* ext = FindExtResource(mp->OwnerDoc->ExtResources, er->Id))
                absPath = ResolveGodotResourcePath(*state.Project, ext->Path);
    }
    const std::string ext = ToLowerAscii(absPath.extension().string());
    if (ext != ".glb" && ext != ".gltf")
        return;
    const auto& names = state.GetGltfAnimationNames(absPath);
    if (names.empty())
        return;

    out << "Animator.active = true\n";
    out << "Animator.autoPlayOnEnterPlayMode = false\n";
    out << "Animator.source = Clip\n";
    out << "Animator.clipSourceModelGuid = [path=" << EscapeQuoted(meshInfo.ModelRelPath) << "]\n";
    out << "Animator.clipSourceAnimationIndex = 0\n";
    out << "Animator.assignedAnimation = " << EscapeQuoted(names.front()) << "\n";
    out << "Animator.speedScale = 1\n";
    out << "Animator.loop = true\n";
    ++state.AnimatorEntities;
}

void EmitNodeEntities(std::ostringstream& out, const ExpandedNode& node, const ExpandedNode* parentNode,
                      ConvertState& state)
{
    ConvertedTransform xf = ConvertGodotTransform(ExtractGodotNodeTransform(node.RawProperties()));
    MeshEmission meshInfo;
    const bool isMeshNode = (node.Type == "MeshInstance3D" || !node.ExternalModelResPath.empty());
    if (isMeshNode)
        meshInfo = ResolveMeshEmission(node, state);

    const bool hasChildren = !node.Children.empty();
    const bool splitMeshChild = meshInfo.HasMesh && meshInfo.NeedsLocalAdjustment && hasChildren;
    if (meshInfo.HasMesh && meshInfo.NeedsLocalAdjustment && !hasChildren)
        xf.Basis = xf.Basis * meshInfo.LocalAdjustment;

    out << "[entity id=" << EscapeQuoted(node.EntityId);
    if (!node.ParentEntityId.empty())
        out << " parent=" << EscapeQuoted(node.ParentEntityId);
    out << "]\n";
    out << "HierarchyOrder.order = " << state.NextHierarchyOrder << "\n";
    state.NextHierarchyOrder += kHierarchyOrderStep;
    out << "Name.value = " << EscapeQuoted(node.Name) << "\n";
    if (const OwnedProperty* vis = node.FindProp("visible"); vis && !vis->Value.AsBool(true))
        out << "Disabled\n";
    EmitTransformLines(out, xf);

    if (meshInfo.HasMesh && !splitMeshChild)
    {
        EmitMeshRendererLines(out, meshInfo);
        MaybeEmitEmbeddedGltfAnimator(out, node, meshInfo, state);
        ++state.MeshEntities;
    }

    if (node.Type == "Camera3D")
    {
        const int64_t projection = node.FindProp("projection") ? node.FindProp("projection")->Value.AsInt(0) : 0;
        const bool perspective = (projection != 1);
        const float fov = node.FindProp("fov") ? node.FindProp("fov")->Value.AsFloat(75.0f) : 75.0f;
        const float orthoSize = node.FindProp("size") ? node.FindProp("size")->Value.AsFloat(10.0f) : 10.0f;
        const float nearZ = node.FindProp("near") ? node.FindProp("near")->Value.AsFloat(0.05f) : 0.05f;
        const float farZ = node.FindProp("far") ? node.FindProp("far")->Value.AsFloat(4000.0f) : 4000.0f;
        out << "Camera.perspective = " << (perspective ? "true" : "false") << "\n";
        out << "Camera.fovY = " << FormatFloatStr(std::clamp(fov, 1.0f, 179.0f)) << "\n";
        out << "Camera.orthographicSize = " << FormatFloatStr(std::max(0.01f, orthoSize)) << "\n";
        out << "Camera.nearZ = " << FormatFloatStr(std::max(0.001f, nearZ)) << "\n";
        out << "Camera.farZ = " << FormatFloatStr(std::max(nearZ + 0.1f, farZ)) << "\n";
        out << "Camera.exposureControl = 1\n";
        out << "Camera.manualExposureEV = 14\n";
        ++state.CameraEntities;
    }
    else if (node.Type == "DirectionalLight3D")
    {
        ColorLinear c{1.0f, 1.0f, 1.0f, 1.0f};
        if (const OwnedProperty* cv = node.FindProp("light_color"))
            if (const ColorSRGB* s = cv->Value.TryColor())
                c = s->ToLinear();
        const float energy = node.FindProp("light_energy") ? node.FindProp("light_energy")->Value.AsFloat(1.0f) : 1.0f;
        const bool shadows = node.FindProp("shadow_enabled") ? node.FindProp("shadow_enabled")->Value.AsBool(false) : false;
        out << "Light.type = 0\n";
        out << "Light.color = " << FormatVec3(c.r, c.g, c.b) << "\n";
        out << "Light.intensity = " << FormatFloatStr(std::max(0.0f, energy) * kDefaultDirectionalLux) << "\n";
        out << "Light.intensityUnit = Lux\n";
        out << "Light.castsLight = true\n";
        out << "Light.castsShadows = " << (shadows ? "true" : "false") << "\n";
        out << "Light.cascadeCount = 4\n";
        out << "Light.shadowResolutionTier = 0\n";
        out << "Light.shadowAngularDiameter = 0.53\n";
        ++state.LightEntities;
    }
    else if (node.Type == "OmniLight3D")
    {
        ColorLinear c{1.0f, 1.0f, 1.0f, 1.0f};
        if (const OwnedProperty* cv = node.FindProp("light_color"))
            if (const ColorSRGB* s = cv->Value.TryColor())
                c = s->ToLinear();
        const float energy = node.FindProp("light_energy") ? node.FindProp("light_energy")->Value.AsFloat(1.0f) : 1.0f;
        const float range = node.FindProp("omni_range") ? node.FindProp("omni_range")->Value.AsFloat(5.0f) : 5.0f;
        const float atten = node.FindProp("omni_attenuation") ? node.FindProp("omni_attenuation")->Value.AsFloat(1.0f) : 1.0f;
        const bool shadows = node.FindProp("shadow_enabled") ? node.FindProp("shadow_enabled")->Value.AsBool(false) : false;
        out << "Light.type = 1\n";
        out << "Light.color = " << FormatVec3(c.r, c.g, c.b) << "\n";
        out << "Light.intensity = " << FormatFloatStr(std::max(0.0f, energy) * kDefaultOmniLumen) << "\n";
        out << "Light.intensityUnit = Lumen\n";
        out << "Light.range = " << FormatFloatStr(std::max(0.1f, range)) << "\n";
        out << "Light.decay = " << FormatFloatStr(std::max(0.1f, atten)) << "\n";
        out << "Light.castsLight = true\n";
        out << "Light.castsShadows = " << (shadows ? "true" : "false") << "\n";
        ++state.LightEntities;
    }
    else if (node.Type == "SpotLight3D")
    {
        ColorLinear c{1.0f, 1.0f, 1.0f, 1.0f};
        if (const OwnedProperty* cv = node.FindProp("light_color"))
            if (const ColorSRGB* s = cv->Value.TryColor())
                c = s->ToLinear();
        const float energy = node.FindProp("light_energy") ? node.FindProp("light_energy")->Value.AsFloat(1.0f) : 1.0f;
        const float range = node.FindProp("spot_range") ? node.FindProp("spot_range")->Value.AsFloat(5.0f) : 5.0f;
        const float spotDeg = node.FindProp("spot_angle") ? node.FindProp("spot_angle")->Value.AsFloat(45.0f) : 45.0f;
        const float spotAtten = node.FindProp("spot_angle_attenuation")
                                    ? node.FindProp("spot_angle_attenuation")->Value.AsFloat(1.0f)
                                    : 1.0f;
        const float outerRad = Mathematics::ToRadians(std::clamp(spotDeg, 1.0f, 89.0f));
        const float innerRad = outerRad * (1.0f - std::clamp(spotAtten, 0.05f, 0.9f) * 0.5f);
        const bool shadows = node.FindProp("shadow_enabled") ? node.FindProp("shadow_enabled")->Value.AsBool(false) : false;
        out << "Light.type = 2\n";
        out << "Light.color = " << FormatVec3(c.r, c.g, c.b) << "\n";
        out << "Light.intensity = " << FormatFloatStr(std::max(0.0f, energy) * kDefaultSpotLumen) << "\n";
        out << "Light.intensityUnit = Lumen\n";
        out << "Light.range = " << FormatFloatStr(std::max(0.1f, range)) << "\n";
        out << "Light.outerAngle = " << FormatFloatStr(outerRad) << "\n";
        out << "Light.innerAngle = " << FormatFloatStr(innerRad) << "\n";
        out << "Light.castsLight = true\n";
        out << "Light.castsShadows = " << (shadows ? "true" : "false") << "\n";
        ++state.LightEntities;
    }
    else if (node.Type == "WorldEnvironment")
    {
        EmitWorldEnvironmentLines(out, node, state);
    }
    else if (state.Options.ImportColliders && node.Type == "StaticBody3D")
    {
        out << "PhysicsBody.motionType = 0\n";
    }
    else if (state.Options.ImportColliders && node.Type == "RigidBody3D")
    {
        const float mass = node.FindProp("mass") ? node.FindProp("mass")->Value.AsFloat(1.0f) : 1.0f;
        out << "PhysicsBody.motionType = 2\n";
        out << "PhysicsBody.mass = " << FormatFloatStr(std::max(0.01f, mass)) << "\n";
    }
    else if (state.Options.ImportColliders &&
             (node.Type == "CharacterBody3D" || node.Type == "AnimatableBody3D"))
    {
        out << "PhysicsBody.motionType = 1\n";
    }
    else if (node.Type == "CollisionShape3D")
    {
        EmitColliderLines(out, node, parentNode, state);
    }
    else if (node.Type == "AnimationPlayer")
    {
        EmitAnimationPlayerLines(out, node, state);
    }
    else if (node.Type == "AudioStreamPlayer" || node.Type == "AudioStreamPlayer3D" ||
             node.Type == "AudioStreamPlayer2D")
    {
        EmitAudioEmitterLines(out, node, state);
    }
    else if (node.Type == "GPUParticles3D" || node.Type == "CPUParticles3D")
    {
        EmitParticleEmitterLines(out, node, state);
    }
    else if (!IsKnownPassthroughNodeType(node.Type) && state.Report)
    {
        state.Report->Warnings.push_back("Unsupported Godot node type '" + node.Type +
                                        "' on node '" + node.Name + "' (imported as transform node)");
    }

    out << "\n";
    ++state.EntityCount;

    if (splitMeshChild)
    {
        const std::string meshChildId = state.AllocateEntityId(node.EntityId + "_mesh");
        ConvertedTransform meshXf;
        meshXf.Position = {0.0f, 0.0f, 0.0f};
        meshXf.Basis = meshInfo.LocalAdjustment;

        out << "[entity id=" << EscapeQuoted(meshChildId)
            << " parent=" << EscapeQuoted(node.EntityId) << "]\n";
        out << "HierarchyOrder.order = " << state.NextHierarchyOrder << "\n";
        state.NextHierarchyOrder += kHierarchyOrderStep;
        out << "Name.value = " << EscapeQuoted(node.Name + "_Mesh") << "\n";
        EmitTransformLines(out, meshXf);
        EmitMeshRendererLines(out, meshInfo);
        MaybeEmitEmbeddedGltfAnimator(out, node, meshInfo, state);
        out << "\n";
        ++state.EntityCount;
        ++state.MeshEntities;
    }

    for (const auto& child : node.Children)
    {
        if (child)
            EmitNodeEntities(out, *child, &node, state);
    }
}

bool WriteTextFile(const std::filesystem::path& path, const std::string& content)
{
    std::error_code ec;
    std::filesystem::create_directories(path.parent_path(), ec);
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    if (!out.is_open())
        return false;
    out.write(content.data(), static_cast<std::streamsize>(content.size()));
    return out.good();
}

} // namespace

bool ConvertGodotScenes(const GodotProjectInfo& project,
                        const std::vector<std::filesystem::path>& scenePaths,
                        const GodotImportOptions& options,
                        GodotImportReport& outReport,
                        const GodotProgressCallback& onProgress)
{
    outReport = GodotImportReport{};
    if (scenePaths.empty())
    {
        outReport.Errors.push_back("No Godot scenes selected for import.");
        return false;
    }

    ConvertState state;
    state.Project = &project;
    state.Options = options;
    state.Report = &outReport;
    state.MaterialCtx.Project = &project;
    state.MaterialCtx.StageAssetsRoot = options.StageAssetsRoot;
    state.MaterialCtx.RelativeDestination = options.RelativeDestination;
    state.MaterialCtx.Report = &outReport;

    for (size_t i = 0; i < scenePaths.size(); ++i)
    {
        const std::filesystem::path& scenePath = scenePaths[i];
        if (onProgress)
            onProgress({"Converting " + scenePath.filename().string(), i, scenePaths.size()});

        // Reset per-scene counters while keeping shared texture/material/model caches alive.
        state.UsedEntityIds.clear();
        state.VisitedSceneStack.clear();
        state.SubScenesExpanded = 0;
        state.EntityCount = 0;
        state.MeshEntities = 0;
        state.LightEntities = 0;
        state.CameraEntities = 0;
        state.ColliderEntities = 0;
        state.AnimatorEntities = 0;
        state.AudioEntities = 0;
        state.ParticleEntities = 0;
        state.NextHierarchyOrder = kHierarchyOrderStep;
        state.PrimaryDirectionalLightId.clear();
        state.HasEnvironment = false;
        state.TonemapExposure = 1.0f;

        auto rootDoc = state.LoadSceneCached(scenePath);
        if (!rootDoc)
        {
            outReport.Errors.push_back("Failed to parse Godot scene: " + PathToUtf8(scenePath));
            continue;
        }

        std::unique_ptr<ExpandedNode> root = ExpandSceneDoc(*rootDoc, state);
        if (!root)
        {
            outReport.Errors.push_back("Godot scene contained no root node: " + PathToUtf8(scenePath));
            continue;
        }

        AssignEntityIdsAndFindPrimarySun(*root, nullptr, "", state);
        MarkAnimationPlayerTargets(*root);

        const std::string sceneName = SanitizeId(scenePath.stem().string(), "ImportedScene");
        std::ostringstream out;
        out << "[scene name=" << EscapeQuoted(scenePath.stem().string()) << " version=1]\n\n";
        EmitNodeEntities(out, *root, nullptr, state);

        const std::string fileName = sceneName + ".scene";
        const std::string relScenePath = MakeGenericRelativePath(options.RelativeDestination, "", fileName);
        const std::filesystem::path absScenePath = options.StageAssetsRoot / PathFromUtf8(relScenePath);
        if (!WriteTextFile(absScenePath, out.str()))
        {
            outReport.Errors.push_back("Failed to write scene file: " + PathToUtf8(absScenePath));
            continue;
        }

        GodotSceneImportResult res;
        res.SourceScenePath = scenePath;
        res.OutputScenePath = absScenePath;
        res.RelativeScenePath = relScenePath;
        res.EntityCount = state.EntityCount;
        res.SubScenesExpanded = state.SubScenesExpanded;
        res.MeshEntities = state.MeshEntities;
        res.LightEntities = state.LightEntities;
        res.CameraEntities = state.CameraEntities;
        res.ColliderEntities = state.ColliderEntities;
        res.AnimatorEntities = state.AnimatorEntities;
        res.AudioEntities = state.AudioEntities;
        res.ParticleEntities = state.ParticleEntities;
        outReport.Scenes.push_back(std::move(res));
        outReport.EmittedFiles.push_back(absScenePath);
    }

    if (onProgress)
        onProgress({"Complete", scenePaths.size(), scenePaths.size()});

    return outReport.Errors.empty() && !outReport.Scenes.empty();
}

} // namespace GameEngine::GodotImport
