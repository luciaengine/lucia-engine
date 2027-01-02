#include "Core/CpuProfiler.h"
#include "Core/Engine.h"
#include "Engine/Rendering/Pipeline/RenderPipeline.h"
#include "JobSystem/WorkStealingThreadPool.h"

#include "Engine/Rendering/Pipeline/ExpressionEvaluator.h"
#include "Engine/Rendering/Pipeline/Nodes/DepthResolveNode.h"
#include "Engine/Rendering/Pipeline/Nodes/WorldRenderNode.h"
#include "Engine/Rendering/Pipeline/PipelineEnumTables.h"
#include "Engine/Rendering/Pipeline/PipelineResourceNames.h"
#include "Engine/Rendering/PostProcessSettings.h"
#include "Engine/Rendering/RenderServices.h"
#include "Engine/Rendering/ScreenSpaceShadows/ScreenSpaceShadowWorldPass.h"
#include "Logger/Logger.h"
#include "Rendering/Core/CullingStrategy.h"
#include "Rendering/Core/Device.h"
#include "Rendering/Core/GPUScene.h"
#include "Rendering/Common/Utils.h"
#include "Rendering/Materials/MaterialKeywordDerivation.h"
#include "Rendering/Passes/MsaaColorResolvePass.h"
#include "Rendering/ShaderCache/ShaderPackageIO.h"
#include "Types/Fnv1a.h"
#include "Types/FlatMap.h"
#include "Types/FlatSet.h"
#include "Types/NearestName.h"
#include "Types/StringUtils.h"

#include <algorithm>
#include <cassert>
#include <cctype>
#include <chrono>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <nlohmann/json.hpp>
#include <sstream>
#include <unordered_map>
#include <utility>

namespace GameEngine::Engine::Renderer { using namespace ::GameEngine::Rendering; }

namespace GameEngine::Engine::Renderer::Pipeline
{
using namespace ::GameEngine::Rendering;

namespace
{
// The second word of a kept pass name's key when the name has no suffix: the StringId of the empty text.
constexpr StringId kNoSuffixId = HashStringId(std::string_view{});

// Builds "Pipeline.<pipeline>.<part>.View<id>", and ".<suffix>" after it when the suffix is not empty.
void BuildPipelinePassName(std::string& name, std::string_view pipeline, std::string_view part, Rendering::ViewId view,
                           std::string_view suffix)
{
    name = "Pipeline.";
    name += pipeline;
    name += '.';
    name += part;
    name += ".View";
    name += std::to_string(static_cast<uint32_t>(view));
    if (suffix.empty())
        return;
    name += '.';
    name += suffix;
}

static bool JsonTryGetString(const nlohmann::json& j, const char* key, std::string& out)
{
    if (!j.is_object() || !key)
        return false;
    auto it = j.find(key);
    if (it == j.end() || !it->is_string())
        return false;
    out = it->get<std::string>();
    return true;
}

constexpr const char* kLegacyHeightFogOutput = "HDRHeightFog";
constexpr const char* kLegacyHeightFogInput = "SceneColor";

// Surface shaders apply height fog. Bypass only the shipped fullscreen pass.
void BypassLegacyHeightFog(nlohmann::json& root)
{
    auto passes = root.find("passes");
    if (passes == root.end() || !passes->is_array())
        return;

    const auto hasField = [](const nlohmann::json& value, const char* key, std::string_view expected)
    {
        const auto field = value.find(key);
        return field != value.end() && field->is_string() && field->get_ref<const std::string&>() == expected;
    };
    auto fog = passes->end();
    for (auto pass = passes->begin(); pass != passes->end(); ++pass)
    {
        if (hasField(*pass, "output", kLegacyHeightFogOutput))
        {
            if (fog != passes->end() || !hasField(*pass, "id", "HeightFog") ||
                !hasField(*pass, "type", "FullscreenShader") ||
                !hasField(*pass, "shaderPkg", "Shaders/height_fog.shaderpkg") ||
                !hasField(*pass, "passthroughInput", "uSceneColor") ||
                pass->contains("shaderSourceOverrides"))
                return;
            const auto inputs = pass->find("inputs");
            if (inputs == pass->end() || !hasField(*inputs, "uSceneColor", kLegacyHeightFogInput))
                return;
            fog = pass;
        }
        if (hasField(*pass, "colorResolveTarget", kLegacyHeightFogOutput))
            return;
    }
    if (fog == passes->end())
        return;

    passes->erase(fog);
    const auto reconnect = [](nlohmann::json& object, const char* key)
    {
        auto bindings = object.find(key);
        if (bindings == object.end() || !bindings->is_object())
            return;
        for (auto& resource : *bindings)
        {
            if (resource == kLegacyHeightFogOutput)
                resource = kLegacyHeightFogInput;
        }
    };
    for (auto& pass : *passes)
        reconnect(pass, "inputs");
    reconnect(root, "outputs");
    auto resources = root.find("resources");
    if (resources != root.end() && resources->is_object())
        resources->erase(kLegacyHeightFogOutput);
}

static bool JsonTryGetBool(const nlohmann::json& j, const char* key, bool& out)
{
    if (!j.is_object() || !key)
        return false;
    auto it = j.find(key);
    if (it == j.end() || !it->is_boolean())
        return false;
    out = it->get<bool>();
    return true;
}

FlatMap<std::string, int32_t> PassPhasesByName()
{
    FlatMap<std::string, int32_t> phases;
    phases.InsertOrAssign("EarlySetup", Rendering::PassPhase::kEarlySetup);
    phases.InsertOrAssign("SkyRender", Rendering::PassPhase::kSkyRender);
    phases.InsertOrAssign("WorldRender", Rendering::PassPhase::kWorldRender);
    phases.InsertOrAssign("PostProcess", Rendering::PassPhase::kPostProcess);
    phases.InsertOrAssign("Overlay", Rendering::PassPhase::kOverlay);
    phases.InsertOrAssign("UI", Rendering::PassPhase::kUI);
    phases.InsertOrAssign("Finalize", Rendering::PassPhase::kFinalize);
    phases.InsertOrAssign("Present", Rendering::PassPhase::kPresent);
    return phases;
}

int32_t ParsePassPhase(const std::string& phaseName)
{
    static const FlatMap<std::string, int32_t> kPhases = PassPhasesByName();
    if (const int32_t* phase = kPhases.Find(phaseName))
        return *phase;
    char* end = nullptr;
    const long number = std::strtol(phaseName.c_str(), &end, 10);
    if (end != phaseName.c_str() && *end == '\0')
        return static_cast<int32_t>(number);
    Logger::Log::Warning("[RenderPipeline] Unknown phase '{}', defaulting to WorldRender", phaseName);
    return Rendering::PassPhase::kDefault;
}

// The render graph pool name of a blueprint resource: "Pipeline.<pipeline>.View<id>.<name>" for a
// per-view resource, "Pipeline.<pipeline>.<name>" for a frame-scope one.
std::string PoolResourceName(const std::string& pipelineName, bool perView, Rendering::ViewId viewId,
                             std::string_view name)
{
    std::string poolName = "Pipeline." + pipelineName + ".";
    if (perView)
        poolName.append("View").append(std::to_string(static_cast<uint32_t>(viewId))).append(".");
    poolName.append(name);
    return poolName;
}

double MillisecondsSince(std::chrono::steady_clock::time_point begin)
{
    return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - begin).count();
}

// The stage ends when each one is above the one before it and the last one is the target count; else empty,
// which declares one stage.
std::span<const uint32_t> ValidStageEnds(std::span<const uint32_t> ends, size_t targetCount)
{
    if (ends.empty())
        return {};
    uint32_t previous = 0;
    for (size_t index = 0; index < ends.size(); ++index)
    {
        if (index > 0 && ends[index] <= previous)
        {
            assert(false && "ViewStagesRG::Ends must ascend");
            Logger::Log::Error("RenderPipeline: the view stage ends do not ascend; the views declare as one stage");
            return {};
        }
        previous = ends[index];
    }
    if (ends.back() != targetCount)
    {
        assert(false && "ViewStagesRG::Ends must end at the target count");
        Logger::Log::Error("RenderPipeline: the last view stage ends at {}, not at the {} targets; the views "
                           "declare as one stage",
                           ends.back(), targetCount);
        return {};
    }
    return ends;
}

// The formats and sample counts of a view's targets: the inputs of its passes' format keys. The extent
// is not an input: a node whose pipelines depend on the extent declares another count of passes.
uint64_t ViewTargetsSignature(const Rendering::RenderGraph::RGFrame& frame, const ViewTargetsRG& vt)
{
    uint64_t signature = Hashing::kFnv1a64OffsetBasis;
    for (const Rendering::RenderGraph::RGTexture target : {vt.Color, vt.Depth, vt.Resolve})
    {
        if (!target.IsValid())
            continue;
        const Rendering::RenderGraph::RGResourceDesc& desc = frame.Graph().ResourceDesc(target.Id);
        signature = Hashing::Fnv1a64Value(signature, (static_cast<uint64_t>(desc.Format) << 32) | desc.SampleCount);
    }
    return signature;
}

// True when the device hands a request to its pipeline build dispatcher. When false, the device builds
// a request inline, so a request ahead only moves a build of the record to the declare.
bool BuildsRequestedPipelinesOffThread(const Engine::Renderer::RenderServices& rs)
{
    const IDevice* device = rs.GetDevice();
    return device && device->BuildsPipelineRequestsOffCallingThread();
}

} // namespace

bool RenderPipelineNodeRegistry::Register(const std::string& type, RenderPipelineNodeFactory factory, bool perView,
                                          RenderPipelineNodeResourceFields resourceFields, bool feedsDepthPrepass,
                                          bool overridesRequestPipelinesAhead)
{
    if (type.empty() || !factory)
        return false;
    const ECS::ModuleRegistrationStamp& active = ECS::GetActiveRegistrationModule();
    if (RenderPipelineNodeTypeInfo* existing = m_Types.Find(type))
    {
        // Reload replacement (C12): the same module's newer load re-registers
        // the type — swap the factory so instantiation dispatches into the
        // newest mapped image. Anything else keeps first-wins.
        if (!active.Supersedes(existing->Module))
            return false;
        existing->factory = std::move(factory);
        existing->perView = perView;
        existing->ResourceFields = std::move(resourceFields);
        existing->FeedsDepthPrepass = feedsDepthPrepass;
        existing->OverridesRequestPipelinesAhead = overridesRequestPipelinesAhead;
        existing->Module = active;
        Logger::Log::Info("[RenderPipeline] Node type '{}' re-registered by module '{}' generation {} "
                          "(reload) — factory replaced in place",
                          type, active.ModuleId, active.Generation);
        return true;
    }
    RenderPipelineNodeTypeInfo info{};
    info.type = type;
    info.factory = std::move(factory);
    info.perView = perView;
    info.ResourceFields = std::move(resourceFields);
    info.FeedsDepthPrepass = feedsDepthPrepass;
    info.OverridesRequestPipelinesAhead = overridesRequestPipelinesAhead;
    info.Module = active;
    m_Types.InsertOrAssign(type, std::move(info));
    return true;
}

std::size_t RenderPipelineNodeRegistry::RetireSupersededModuleNodes(std::string_view moduleId,
                                                                    std::uint64_t currentGeneration)
{
    if (moduleId.empty())
        return 0;
    return m_Types.EraseIf(
        [moduleId, currentGeneration](const std::string& type, const RenderPipelineNodeTypeInfo& info)
        {
            const ECS::ModuleRegistrationStamp& stamp = info.Module;
            if (stamp.ModuleId != moduleId || stamp.Generation >= currentGeneration)
                return false;
            Logger::Log::Info("[RenderPipeline] Node type '{}' no longer registered by module '{}' "
                              "(generation {} -> {}) — retired",
                              type, stamp.ModuleId, stamp.Generation, currentGeneration);
            return true;
        });
}

std::size_t RenderPipelineNodeRegistry::PurgeModuleNodes(std::string_view moduleId, std::uint64_t generation)
{
    if (moduleId.empty())
        return 0;
    return m_Types.EraseIf(
        [moduleId, generation](const std::string& type, const RenderPipelineNodeTypeInfo& info)
        {
            if (!info.Module.Matches(moduleId, generation))
                return false;
            Logger::Log::Warning("[RenderPipeline] Node type '{}' purged: its module '{}' (generation {}) "
                                 "failed to load and is being unmapped",
                                 type, moduleId, generation);
            return true;
        });
}

std::size_t RenderPipelineNodeRegistry::CountSupersededModuleNodes(std::string_view moduleId,
                                                                   std::uint64_t currentGeneration) const
{
    if (moduleId.empty())
        return 0;
    std::size_t stale = 0;
    for (const auto& [type, info] : m_Types)
    {
        if (info.Module.ModuleId == moduleId && info.Module.Generation < currentGeneration)
        {
            Logger::Log::Warning("[RenderPipeline] Node type '{}' still owned by superseded generation {} "
                                 "of module '{}' (current {})",
                                 type, info.Module.Generation, moduleId, currentGeneration);
            ++stale;
        }
    }
    return stale;
}

bool RenderPipelineNodeRegistry::HasModuleNodes(std::string_view moduleId) const
{
    if (moduleId.empty())
        return false;
    for (const auto& [type, info] : m_Types)
    {
        if (info.Module.ModuleId == moduleId)
            return true;
    }
    return false;
}

const RenderPipelineNodeTypeInfo* RenderPipelineNodeRegistry::Find(const std::string& type) const
{
    return m_Types.Find(type);
}

std::vector<std::string> RenderPipelineNodeRegistry::GetRegisteredTypes() const
{
    std::vector<std::string> out;
    out.reserve(m_Types.Size());
    for (const auto& kv : m_Types)
        out.push_back(kv.first);
    return out;
}

namespace
{
// ── Blueprint validation (S2.3) ─────────────────────────────────────────────
// Resolves every resource ref against the four View.* builtins + declared
// resources + the names passes publish (each node type's reference and publish
// keys come from its registration, RenderPipelineNodeResourceFields;
// colorResolveTarget is checked on every pass), parses each resource blob's enums via
// the shared tables, reflects each pass's shaderpkg, checks skipWhen keys against
// the PostProcessSettings field registry, and checks inputGates entries against the
// pass's inputs and the settings gates. Errors are rejected wholesale
// at the FrameOrchestrator enforcement point (last-good pipeline kept);
// warnings apply-but-log.

using PassPrerequisites = std::vector<std::vector<size_t>>;

bool ResolveDeclarationOrder(RenderPipelineBlueprint& blueprint, const PassPrerequisites& prerequisites)
{
    enum class Visit { Pending, Visiting, Done };
    struct Cursor
    {
        size_t Pass;
        size_t NextDependency = 0;
    };

    std::vector<Visit> visits(blueprint.passes.size(), Visit::Pending);
    std::vector<Cursor> stack;
    std::vector<size_t> order;
    order.reserve(blueprint.passes.size());

    for (size_t passIndex = 0; passIndex < visits.size(); ++passIndex)
    {
        if (visits[passIndex] == Visit::Done)
            continue;

        visits[passIndex] = Visit::Visiting;
        stack.push_back({passIndex});
        while (!stack.empty())
        {
            Cursor& cursor = stack.back();
            const auto& dependencies = prerequisites[cursor.Pass];
            if (cursor.NextDependency == dependencies.size())
            {
                visits[cursor.Pass] = Visit::Done;
                order.push_back(cursor.Pass);
                stack.pop_back();
                continue;
            }

            const size_t dependency = dependencies[cursor.NextDependency++];
            if (visits[dependency] == Visit::Done)
                continue;
            if (visits[dependency] == Visit::Visiting)
            {
                const auto first = std::find_if(stack.begin(), stack.end(), [dependency](const Cursor& entry)
                {
                    return entry.Pass == dependency;
                });
                std::string cycle = "pass declaration dependency cycle: ";
                for (auto entry = first; entry != stack.end(); ++entry)
                    cycle += "'" + blueprint.passes[entry->Pass].id + "' -> ";
                const auto& id = blueprint.passes[dependency].id;
                blueprint.issues.push_back({PipelineIssueSeverity::Error, cycle + "'" + id + "'", id});
                return false;
            }

            visits[dependency] = Visit::Visiting;
            stack.push_back({dependency});
        }
    }

    std::vector<RenderPipelineBlueprint::Pass> sorted;
    sorted.reserve(order.size());
    for (const size_t passIndex : order)
        sorted.push_back(std::move(blueprint.passes[passIndex]));
    blueprint.passes = std::move(sorted);
    return true;
}

bool RequiresShaderPkg(const std::string& type)
{
    return type == "FullscreenShader" || type == "TemporalFullscreenShader" || type == "DepthPixelation" ||
           type == "ComputeShader";
}

const RenderPipelineNodeResourceFields& ResourceFieldsForType(const RenderPipelineNodeRegistry& registry,
                                                              const std::string& type)
{
    // Compile drops passes of unregistered types before validation, so every
    // validated pass has an entry; the empty fallback keeps the lookup total.
    static const RenderPipelineNodeResourceFields kNoFields{};
    const RenderPipelineNodeTypeInfo* info = registry.Find(type);
    return info ? info->ResourceFields : kNoFields;
}

void OrderPipelinePasses(RenderPipelineBlueprint& blueprint, const RenderPipelineNodeRegistry& registry)
{
    const auto& passes = blueprint.passes;
    PassPrerequisites prerequisites(passes.size());
    std::unordered_map<RenderPipelineViewResource, std::vector<size_t>> producers;
    size_t firstPrepass = passes.size();
    for (size_t passIndex = 0; passIndex < passes.size(); ++passIndex)
    {
        const auto& pass = passes[passIndex];
        if (!pass.enabled)
            continue;
        if (pass.type == "DepthPrepass" && firstPrepass == passes.size())
            firstPrepass = passIndex;
        for (const auto resource : ResourceFieldsForType(registry, pass.type).WritesViewResources)
        {
            auto& writers = producers[resource];
            if (!writers.empty() && writers.back() == passIndex)
                continue;
            if (!writers.empty())
                prerequisites[passIndex].push_back(writers.back());
            writers.push_back(passIndex);
        }
    }

    std::vector<PipelineIssue> feederWarnings;
    for (size_t passIndex = 0; passIndex < passes.size(); ++passIndex)
    {
        const auto& pass = passes[passIndex];
        if (!pass.enabled)
            continue;
        for (const auto resource : ResourceFieldsForType(registry, pass.type).ReadsViewResources)
        {
            const auto found = producers.find(resource);
            if (found == producers.end())
                continue;
            const auto& writers = found->second;
            auto nextWriter = std::lower_bound(writers.begin(), writers.end(), passIndex);
            if (nextWriter != writers.begin())
                prerequisites[passIndex].push_back(*std::prev(nextWriter));
            else
            {
                prerequisites[passIndex].push_back(*nextWriter);
                if (*nextWriter != passIndex)
                    ++nextWriter;
            }
            // Preserve the authored read interval when another producer replaces this value.
            if (nextWriter != writers.end() && *nextWriter != passIndex)
                prerequisites[*nextWriter].push_back(passIndex);
        }

        const auto* type = registry.Find(pass.type);
        if (!type || !type->FeedsDepthPrepass || firstPrepass == passes.size() || firstPrepass == passIndex)
            continue;
        // Grass heads join the later non-occluding pass. When explicitly placed behind the forest
        // pyramid they need the camera depth first. Keep repairing ordinary misplaced feeders.
        if (pass.type == "TerrainGrass" && passIndex > firstPrepass)
        {
            size_t previous = passIndex - 1;
            while (previous > firstPrepass && !passes[previous].enabled)
                --previous;
            if (passes[previous].type == "HZBBuild")
            {
                const auto fields = nlohmann::json::parse(passes[previous].passJson, nullptr, false);
                std::string output;
                if (JsonTryGetString(fields, "output", output) && output == Names::View::ForestOcclusionHZB)
                {
                    prerequisites[passIndex].push_back(previous);
                    continue;
                }
            }
        }
        prerequisites[firstPrepass].push_back(passIndex);
        if (passIndex < firstPrepass)
            continue;

        const auto& prepassId = passes[firstPrepass].id;
        const std::string place = firstPrepass == 0
            ? "first, above '" + prepassId + "'"
            : "between '" + passes[firstPrepass - 1].id + "' and '" + prepassId + "'";
        feederWarnings.push_back({
            PipelineIssueSeverity::Warning,
            "pass '" + pass.id + "' (" + pass.type + ") feeds the depth prepass but is listed after DepthPrepass '" +
                prepassId + "', so the compiler declares it above '" + prepassId + "'. List it " + place +
                " to clear this warning",
            pass.id,
            PipelineIssueCode::DepthPrepassFeederMoved});
    }

    for (auto& dependencies : prerequisites)
        std::sort(dependencies.begin(), dependencies.end());
    if (ResolveDeclarationOrder(blueprint, prerequisites))
        for (auto& warning : feederWarnings)
            blueprint.issues.push_back(std::move(warning));
}

// The view resources the spine seeds every frame: a pass left out never leaves them unwritten.
// View.DepthResolved is seeded only at one sample; at more, only a DepthResolve node publishes it, and the
// first pass that reads it before then warns (ViewDeclare::ResolveTexture).
// Other view names (View.GTAO, View.HZB, ...) are published by passes and count like any resource.
bool IsSpineSeeded(const std::string& name)
{
    return name == Names::View::Color || name == Names::View::Depth || name == Names::View::Resolve ||
           name == Names::View::DepthResolved;
}

// Calls `name` with every string value in a pass's JSON other than its id and type.
template <typename NameFn>
void ForEachNamedResource(const nlohmann::json& value, bool topLevel, NameFn& name)
{
    if (value.is_string())
    {
        name(value.get<std::string>());
        return;
    }
    if (!value.is_object() && !value.is_array())
        return;
    for (auto it = value.begin(); it != value.end(); ++it)
    {
        if (topLevel && value.is_object() && (it.key() == "id" || it.key() == "type"))
            continue;
        ForEachNamedResource(*it, false, name);
    }
}

void CollectNamedResources(const nlohmann::json& value, bool topLevel, FlatSet<std::string>& out)
{
    auto add = [&out](const std::string& name) { out.Insert(name); };
    ForEachNamedResource(value, topLevel, add);
}

// True when a node type registers no resource fields: what its passes read and write is unknown.
bool RegistersNoResourceFields(const RenderPipelineNodeResourceFields& fields)
{
    return fields.RefKeys.empty() && fields.RefMapKeys.empty() && fields.InputKey.empty() &&
           fields.PublishKeys.empty() && fields.StaticPublishNames.empty() && fields.WriteAccessKeys.empty();
}

// How the node declares binding `binding` of the reference map that `keys` names. The node reads only
// the first access map the pass holds; a usage string goes through ParsePipelineBindingAccess, and an
// object (a fill) writes. A ReadWrite that the node declares as a read is Read.
PipelineBindingAccess DeclaredAccess(const RenderPipelineWriteAccessKeys& keys, const nlohmann::json& pass,
                                     const std::string& binding)
{
    for (const auto& accessKey : keys.AccessMapKeys)
    {
        const auto access = pass.find(accessKey);
        if (access == pass.end() || !access->is_object())
            continue;
        const auto mark = access->find(binding);
        if (mark == access->end())
            return PipelineBindingAccess::Read;
        if (mark->is_object())
            return PipelineBindingAccess::Write;
        if (!mark->is_string())
            return PipelineBindingAccess::Read;
        const PipelineBindingAccess parsed = ParsePipelineBindingAccess(mark->get_ref<const std::string&>());
        return parsed == PipelineBindingAccess::ReadWrite && !keys.ReadWriteWrites ? PipelineBindingAccess::Read
                                                                                   : parsed;
    }
    return PipelineBindingAccess::Read;
}

// True when the node writes binding `binding` of reference map `mapKey` and does not read it.
bool WritesWithoutReading(const RenderPipelineNodeResourceFields& fields, const nlohmann::json& pass,
                          const std::string& mapKey, const std::string& binding)
{
    for (const auto& keys : fields.WriteAccessKeys)
        if (keys.RefMapKey == mapKey && DeclaredAccess(keys, pass, binding) == PipelineBindingAccess::Write)
            return true;
    return false;
}

// Calls `write` with each resource a registered pass writes: its publish keys (or their defaults),
// its static publishes, the reference-map entries its access maps mark as written and the scene
// color it resolves into.
template <typename WriteFn>
void ForEachWrite(const RenderPipelineNodeResourceFields& fields, const nlohmann::json& pass, WriteFn&& write)
{
    for (const auto& keys : fields.WriteAccessKeys)
    {
        const auto map = pass.find(keys.RefMapKey);
        if (map == pass.end() || !map->is_object())
            continue;
        for (auto entry = map->begin(); entry != map->end(); ++entry)
            if (entry.value().is_string() && DeclaredAccess(keys, pass, entry.key()) != PipelineBindingAccess::Read)
                write(entry.value().get<std::string>());
    }
    for (const auto& [key, defaultName] : fields.PublishKeys)
    {
        std::string value;
        if (JsonTryGetString(pass, key.c_str(), value) && !value.empty())
            write(value);
        else if (!defaultName.empty())
            write(defaultName);
    }
    for (const auto& name : fields.StaticPublishNames)
        write(name);
    if (std::string target; JsonTryGetString(pass, "colorResolveTarget", target) && !target.empty())
        write(target);
}

void CollectWrites(const RenderPipelineNodeResourceFields& fields, const nlohmann::json& pass,
                   FlatSet<std::string>& out)
{
    ForEachWrite(fields, pass, [&out](const std::string& name) { out.Insert(name); });
}

// Calls `write` with each resource a pass of `type` writes. A type that registers no resource fields,
// or is not registered yet, may write any resource its JSON names (a name it only reads counts too);
// ForEachWrite gives the writes of every other type.
template <typename WriteFn>
void ForEachPassWrite(const RenderPipelineNodeRegistry& registry, const std::string& type, const nlohmann::json& pass,
                      WriteFn&& write)
{
    const RenderPipelineNodeResourceFields& fields = ResourceFieldsForType(registry, type);
    if (RegistersNoResourceFields(fields))
        ForEachNamedResource(pass, true, write);
    else
        ForEachWrite(fields, pass, write);
}

void CollectWrites(const RenderPipelineNodeRegistry& registry, const std::string& type, const nlohmann::json& pass,
                   FlatSet<std::string>& out)
{
    ForEachPassWrite(registry, type, pass, [&out](const std::string& name) { out.Insert(name); });
}

// The resources a registered pass reads: its reference keys that it does not publish, and the
// values of its reference maps that it does not only write.
std::vector<std::string> CollectReads(const RenderPipelineNodeResourceFields& fields, const nlohmann::json& pass)
{
    std::vector<std::string> reads;
    for (const auto& key : fields.RefKeys)
    {
        const bool published = std::any_of(fields.PublishKeys.begin(), fields.PublishKeys.end(),
                                           [&key](const auto& publish) { return publish.first == key.Key; });
        std::string value;
        if (!published && JsonTryGetString(pass, key.Key.c_str(), value) && !value.empty())
            reads.push_back(value);
    }
    for (const auto& key : fields.RefMapKeys)
    {
        const auto it = pass.find(key);
        if (it == pass.end() || !it->is_object())
            continue;
        for (auto entry = it->begin(); entry != it->end(); ++entry)
            if (entry.value().is_string() && !WritesWithoutReading(fields, pass, key, entry.key()))
                reads.push_back(entry.value().get<std::string>());
    }
    return reads;
}

// The declared resources whose contents are undefined until a pass writes them, each mapped to true
// for a buffer: every declared name but a buffer that starts at zero (zeroOnCreate, perFrameCopies), a
// history whose zeros read as "not written yet". Only buffer materialization zeroes memory.
FlatMap<std::string, bool> DeclaredWithUndefinedContents(const RenderPipelineBlueprint& bp)
{
    FlatMap<std::string, bool> names;
    for (const auto& resource : bp.resources)
    {
        const nlohmann::json json = nlohmann::json::parse(resource.resourceJson, nullptr, false);
        std::string kind;
        bool zeroOnCreate = false;
        bool perFrameCopies = false;
        (void)JsonTryGetString(json, "kind", kind);
        (void)JsonTryGetBool(json, "zeroOnCreate", zeroOnCreate);
        (void)JsonTryGetBool(json, "perFrameCopies", perFrameCopies);
        const bool isBuffer = EqualsIgnoreCase(kind, "Buffer");
        if (!isBuffer || (!zeroOnCreate && !perFrameCopies))
            names.InsertOrAssign(resource.name, isBuffer);
    }
    return names;
}

bool IsVersionReference(const nlohmann::json& value)
{
    return value.is_object() && (value.contains("resource") || value.contains("version"));
}

std::string ReadVersionKey(const nlohmann::json& value, std::string& resource)
{
    std::string version;
    if (value.size() != 2 || !JsonTryGetString(value, "resource", resource) ||
        !JsonTryGetString(value, "version", version) || resource.empty() || version.empty() ||
        resource.starts_with("View.") || resource.find('@') != std::string::npos ||
        version.find('@') != std::string::npos || resource.find(char{}) != std::string::npos ||
        version.find(char{}) != std::string::npos)
        return {};
    return resource + '@' + version;
}

bool CanVersionTexture(const std::string& resourceJson)
{
    const auto descriptor = nlohmann::json::parse(resourceJson, nullptr, false);
    std::string kind;
    std::string scope;
    (void)JsonTryGetString(descriptor, "kind", kind);
    (void)JsonTryGetString(descriptor, "scope", scope);
    scope = ToLowerAscii(scope);
    if (!descriptor.is_object() || (!kind.empty() && ToLowerAscii(kind) != "texture") ||
        (scope != "perview" && scope != "view"))
        return false;

    std::string formatName;
    if (JsonTryGetString(descriptor, "format", formatName))
        if (const auto format = TextureFormatTable().Lookup(formatName); format && IsDepthFormat(*format))
            return false;

    const auto single = [](const nlohmann::json& object, const char* name)
    {
        const auto field = object.find(name);
        return field == object.end() || (field->is_number_integer() && *field == 1);
    };
    const auto extent = descriptor.find("extent");
    for (const char* name : {"mipLevels", "mips", "arrayLayers", "layers"})
        if (!single(descriptor, name) || (extent != descriptor.end() && extent->is_object() && !single(*extent, name)))
            return false;
    if (!single(descriptor, "sampleCount") ||
        (extent != descriptor.end() && extent->is_object() && !single(*extent, "depth")))
        return false;
    const auto usage = descriptor.find("usage");
    if (usage == descriptor.end())
        return true;
    if (!usage->is_array())
        return false;
    Rendering::TextureUsage flags = Rendering::TextureUsage::None;
    for (const auto& entry : *usage)
        if (entry.is_string())
            if (auto flag = TextureUsageTable().Lookup(entry.get<std::string>()))
                flags = flags | *flag;
    return (flags & Rendering::TextureUsage::RenderTarget) != Rendering::TextureUsage::None &&
           (flags & Rendering::TextureUsage::ShaderResource) != Rendering::TextureUsage::None;
}

void OrderVersionWriters(RenderPipelineBlueprint& blueprint,
                         const std::vector<bool>& versionWriters, const std::vector<bool>& roots,
                         std::span<const std::pair<size_t, size_t>> dependencies)
{
    const size_t count = blueprint.passes.size();
    PassPrerequisites prerequisites(count);
    std::vector<size_t> region(count, count);
    size_t index = 0;
    while (index < count)
    {
        if (!versionWriters[index])
        {
            ++index;
            continue;
        }
        const size_t start = index;
        size_t previousRoot = count;
        while (index < count && versionWriters[index])
        {
            region[index] = start;
            if (roots[index])
            {
                if (previousRoot != count)
                    prerequisites[index].push_back(previousRoot);
                previousRoot = index;
            }
            ++index;
        }
    }

    // Registered prerequisites have already fixed the scene order. Only a
    // version chain can move a later pass forward, and only within its region.
    for (const auto& [reader, writer] : dependencies)
    {
        if (writer > reader && region[reader] != region[writer])
        {
            const auto& passes = blueprint.passes;
            blueprint.issues.push_back({PipelineIssueSeverity::Error,
                "pass '" + passes[reader].id + "' cannot move after its texture version writer '" +
                    passes[writer].id + "' across a legacy pass or output; place the reader after the writer",
                passes[reader].id});
            continue;
        }
        prerequisites[reader].push_back(writer);
    }
    for (auto& passPrerequisites : prerequisites)
        std::sort(passPrerequisites.begin(), passPrerequisites.end());
    ResolveDeclarationOrder(blueprint, prerequisites);
}

// Lower declared versions to separate texture names. Only a fullscreen color
// writer can publish one, and only sampled inputs can read it.
void LowerAndOrderTextureVersions(RenderPipelineBlueprint& blueprint, const RenderPipelineNodeRegistry& registry,
                                  const nlohmann::json& root)
{
    const auto outputs = root.find("outputs");
    const bool versionedPipelineOutput = outputs != root.end() && outputs->is_object() &&
        std::any_of(outputs->begin(), outputs->end(), IsVersionReference);
    const bool versionedPass = std::any_of(blueprint.passes.begin(), blueprint.passes.end(),
        [](const RenderPipelineBlueprint::Pass& pass)
        {
            return pass.passJson.find("\"version\"") != std::string::npos ||
                   pass.passJson.find("\"resource\"") != std::string::npos;
        });
    if (!versionedPass && !versionedPipelineOutput)
        return;

    std::vector<std::pair<size_t, size_t>> dependencies;
    std::vector<nlohmann::json> passes;
    passes.reserve(blueprint.passes.size());
    for (const auto& pass : blueprint.passes)
        passes.push_back(nlohmann::json::parse(pass.passJson, nullptr, false));

    FlatSet<std::string> authoredNames;
    FlatMap<std::string, size_t> descriptions;
    for (size_t index = 0; index < blueprint.resources.size(); ++index)
    {
        if (!descriptions.Contains(blueprint.resources[index].name))
            descriptions.InsertOrAssign(blueprint.resources[index].name, index);
        authoredNames.Insert(blueprint.resources[index].name);
    }
    for (const auto& output : blueprint.outputs)
        authoredNames.Insert(output.resourceRef);
    for (size_t index = 0; index < passes.size(); ++index)
    {
        CollectNamedResources(passes[index], false, authoredNames);
        CollectWrites(ResourceFieldsForType(registry, blueprint.passes[index].type), passes[index], authoredNames);
    }
    const auto report = [&blueprint](std::string message, const std::string& node)
    {
        blueprint.issues.push_back({PipelineIssueSeverity::Error, std::move(message), node});
    };

    std::unordered_map<std::string, size_t> writers;
    std::vector<bool> versionWriters(passes.size());
    std::vector<bool> roots(passes.size());
    for (size_t index = 0; index < passes.size(); ++index)
    {
        auto& fields = passes[index];
        auto output = fields.find("output");
        if (output == fields.end() || !IsVersionReference(*output))
            continue;
        const auto& pass = blueprint.passes[index];
        std::string resource;
        const auto key = ReadVersionKey(*output, resource);
        const auto* description = descriptions.Find(resource);
        if (key.empty() || !description ||
            !CanVersionTexture(blueprint.resources[*description].resourceJson))
        {
            report("version output requires a declared single-mip, single-layer, single-sample PerView color texture",
                   pass.id);
            continue;
        }

        bool alphaBlend = false;
        std::string blendMode;
        (void)JsonTryGetBool(fields, "alphaBlend", alphaBlend);
        (void)JsonTryGetString(fields, "blendMode", blendMode);
        if (!pass.enabled || pass.type != "FullscreenShader" || alphaBlend ||
            (!blendMode.empty() && ToLowerAscii(blendMode) != "disabled"))
        {
            report("version output requires an enabled FullscreenShader without blending", pass.id);
            continue;
        }
        const auto writesStorage = [](const nlohmann::json& values)
        {
            return values.is_object() && std::any_of(values.begin(), values.end(), [](const nlohmann::json& value)
            {
                return value.is_string() && ToLowerAscii(value.get<std::string>()) == "storagewrite";
            });
        };
        for (const char* usages : {"inputUsages", "bufferUsages"})
            if (const auto usage = fields.find(usages); usage != fields.end() && writesStorage(*usage))
                report("version writer cannot have writable auxiliary bindings", pass.id);
        if (fields.contains("depthOutput"))
            report("version writer cannot have a depth output", pass.id);

        if (authoredNames.Contains(key) || !writers.try_emplace(key, index).second)
        {
            report("texture version '" + key + "' has more than one writer or conflicts with an authored name", pass.id);
            continue;
        }
        versionWriters[index] = true;
        const auto inputs = fields.find("inputs");
        roots[index] = inputs == fields.end() || !inputs->is_object() || inputs->empty() ||
            !std::all_of(inputs->begin(), inputs->end(), IsVersionReference) ||
            fields.contains("buffers") || fields.contains("serviceTextures");
        auto version = blueprint.resources[*description];
        version.name = key;
        version.VersionProducer = pass.id;
        blueprint.resources.push_back(std::move(version));
        *output = key;
    }

    for (size_t index = 0; index < passes.size(); ++index)
    {
        auto& fields = passes[index];
        const auto& pass = blueprint.passes[index];
        const auto& contract = ResourceFieldsForType(registry, pass.type);
        for (const auto& reference : contract.RefKeys)
        {
            const auto field = fields.find(reference.Key);
            if (reference.Key != "output" && field != fields.end() && IsVersionReference(*field))
                report("field '" + reference.Key + "' cannot reference a texture version", pass.id);
        }
        for (const auto& name : contract.RefMapKeys)
        {
            const auto map = fields.find(name);
            if (name != "inputs" && map != fields.end() && map->is_object() &&
                std::any_of(map->begin(), map->end(), IsVersionReference))
                report("field '" + name + "' cannot reference a texture version", pass.id);
        }
        for (const char* name : {"colorResolveTarget", "depthOutput"})
        {
            const auto field = fields.find(name);
            if (field != fields.end() && IsVersionReference(*field))
                report("field '" + std::string(name) + "' cannot reference a texture version", pass.id);
        }
        auto inputs = fields.find("inputs");
        if (inputs != fields.end() && inputs->is_object())
            for (auto binding = inputs->begin(); binding != inputs->end(); ++binding)
            {
                if (!IsVersionReference(*binding))
                    continue;
                const auto usages = fields.find("inputUsages");
                std::string usage;
                if (usages != fields.end())
                    (void)JsonTryGetString(*usages, binding.key().c_str(), usage);
                if (pass.type != "FullscreenShader" || (!usage.empty() && ToLowerAscii(usage) != "sampled"))
                {
                    report("texture versions can only be read by sampled FullscreenShader inputs", pass.id);
                    continue;
                }
                std::string resource;
                const auto key = ReadVersionKey(*binding, resource);
                const auto writer = writers.find(key);
                if (writer == writers.end())
                {
                    report("input '" + binding.key() + "' references a texture version without a writer", pass.id);
                    continue;
                }
                if (pass.enabled)
                    dependencies.emplace_back(index, writer->second);
                *binding = key;
            }
        blueprint.passes[index].passJson = fields.dump();
    }

    if (outputs != root.end() && outputs->is_object())
        for (auto output = outputs->begin(); output != outputs->end(); ++output)
        {
            if (!IsVersionReference(*output))
                continue;
            std::string resource;
            const auto key = ReadVersionKey(*output, resource);
            if (!writers.contains(key))
                report("output '" + output.key() + "' references a texture version without a writer", {});
            else
                blueprint.outputs.push_back({output.key(), key});
        }
    OrderVersionWriters(blueprint, versionWriters, roots, dependencies);
}

// The resources each waiting pass may write (ForEachPassWrite), mapped to the first waiting pass that
// names it. The view resources the spine seeds are never left unwritten.
FlatMap<std::string, std::string> WaitingPassWrites(const std::vector<std::pair<std::string, nlohmann::json>>& waiting,
                                                    const RenderPipelineNodeRegistry& registry)
{
    FlatMap<std::string, std::string> writer;
    for (const auto& waitingPass : waiting)
    {
        FlatSet<std::string> names;
        CollectWrites(registry, waitingPass.second.value("type", std::string()), waitingPass.second, names);
        for (const auto& name : names)
            if (!IsSpineSeeded(name) && !writer.Contains(name))
                writer.InsertOrAssign(name, waitingPass.first);
    }
    return writer;
}

// The resources the kept passes before `end`, in pass order, write this frame.
FlatSet<std::string> KeptWritesBefore(const RenderPipelineBlueprint& bp, const std::vector<nlohmann::json>& keptJson,
                                      const RenderPipelineNodeRegistry& registry, size_t end)
{
    FlatSet<std::string> writes;
    for (size_t i = 0; i < end; ++i)
        CollectWrites(registry, bp.passes[i].type, keptJson[i], writes);
    return writes;
}

// While the project's scripts build, a pass that reads a resource a waiting pass may write, and no
// kept pass before it writes, waits too: drawn, it would read a texture or buffer nothing wrote this
// frame. Moves such passes out of the blueprint, transitively, as PendingScriptReader issues naming
// the pass they wait on, and adds a PendingScriptOutput issue when the pipeline's output itself
// comes from a waiting pass. `waiting` holds each waiting pass's id and JSON.
FlatMap<std::string, std::string> LeaveOutPassesThatReadWaitingOnes(
    RenderPipelineBlueprint& bp, const RenderPipelineNodeRegistry& registry,
    std::vector<std::pair<std::string, nlohmann::json>> waiting)
{
    std::vector<nlohmann::json> keptJson;
    keptJson.reserve(bp.passes.size());
    for (const auto& pass : bp.passes)
        keptJson.push_back(nlohmann::json::parse(pass.passJson, nullptr, false));

    for (bool moved = true; moved;)
    {
        moved = false;
        const auto writer = WaitingPassWrites(waiting, registry);
        for (size_t i = 0; i < bp.passes.size() && !moved; ++i)
        {
            const auto keptBefore = KeptWritesBefore(bp, keptJson, registry, i);
            for (const auto& read : CollectReads(ResourceFieldsForType(registry, bp.passes[i].type), keptJson[i]))
            {
                const std::string* source = writer.Find(read);
                if (source == nullptr || keptBefore.Contains(read))
                    continue;
                PipelineIssue iss{};
                iss.severity = PipelineIssueSeverity::Info;
                iss.code = PipelineIssueCode::PendingScriptReader;
                iss.nodeId = bp.passes[i].id;
                iss.message = "RenderPipelineCompiler: pass '" + bp.passes[i].id + "' reads '" + read +
                              "', which waiting pass '" + *source +
                              "' may write; it waits with that pass until the project's scripts are built.";
                bp.issues.push_back(std::move(iss));
                waiting.emplace_back(bp.passes[i].id, keptJson[i]);
                bp.passes.erase(bp.passes.begin() + static_cast<std::ptrdiff_t>(i));
                keptJson.erase(keptJson.begin() + static_cast<std::ptrdiff_t>(i));
                moved = true;
                break;
            }
        }
    }

    auto writer = WaitingPassWrites(waiting, registry);
    const auto keptWrites = KeptWritesBefore(bp, keptJson, registry, bp.passes.size());
    std::string finalColor = Names::View::Resolve;
    for (const auto& output : bp.outputs)
        if (output.name == Names::Output::FinalColor)
            finalColor = output.resourceRef;
    if (const std::string* source = writer.Find(finalColor); source != nullptr && !keptWrites.Contains(finalColor))
    {
        PipelineIssue iss{};
        iss.severity = PipelineIssueSeverity::Info;
        iss.code = PipelineIssueCode::PendingScriptOutput;
        iss.nodeId = *source;
        iss.message = "RenderPipelineCompiler: the pipeline's output '" + finalColor + "' comes from waiting pass '" +
                      *source + "', so nothing of it draws until the project's scripts are built.";
        bp.issues.push_back(std::move(iss));
    }
    return writer;
}

// One "inputGates" entry: the key must name one of the pass's inputs and the
// value must be a PostProcessSettings gate name (a gate reads 1.0 or 0.0; a value
// field would drop the input whenever the value is near zero). Empty when valid.
std::string InputGateIssue(const nlohmann::json& pass, const std::string& input, const nlohmann::json& gate,
                           const std::vector<std::string>& gateNames)
{
    std::vector<std::string> inputKeys;
    if (auto it = pass.find("inputs"); it != pass.end() && it->is_object())
        for (auto e = it->begin(); e != it->end(); ++e)
            inputKeys.push_back(e.key());
    if (std::find(inputKeys.begin(), inputKeys.end(), input) == inputKeys.end())
        return "inputGates input '" + input + "' is not one of this pass's inputs" +
               NearestNameSuffix(input, inputKeys);
    if (!gate.is_string())
        return "inputGates gate for input '" + input + "' must be a gate name string, not " + gate.dump();
    const std::string name = gate.get<std::string>();
    if (!::GameEngine::Engine::Renderer::PostProcessSettings::IsGateName(name))
        return "inputGates gate '" + name + "' for input '" + input + "' is not a PostProcessSettings gate" +
               NearestNameSuffix(name, gateNames);
    return {};
}

// The reflection of package `pkg` from `metaByPackage`, else from `preloadedMeta`, else from the disk,
// kept in `metaByPackage`. Null with `error` set when the disk read fails. The pointer is valid until
// the next insert into `metaByPackage`.
const ShaderMeta* FindShaderMeta(const std::string& pkg, const ShaderMetaLookup& preloadedMeta,
                                 FlatMap<std::string, ShaderMeta>& metaByPackage, std::string& error)
{
    if (const ShaderMeta* known = metaByPackage.Find(pkg))
        return known;
    ShaderMeta meta;
    if (!preloadedMeta || !preloadedMeta(pkg, meta))
    {
        // The reflection is the same in every source kind, so the stage bytes' form does not matter.
        ShaderPackage package;
        if (!LoadShaderPkg(pkg, ShaderSourceKind::SpirV, package, &error))
            return nullptr;
        meta = std::move(package.meta);
    }
    return &metaByPackage.InsertOrAssign(pkg, std::move(meta));
}

enum class ShaderSourceOverride : uint8_t
{
    Kept,
    Omitted,
    Malformed,
};

// Merges the pass's shaderSourceOverrides entry for `sourceKey` ("spirv" or "wgsl") into the pass and
// removes the overrides. Omitted: the entry is null, so the pass is left out for this source kind.
ShaderSourceOverride ResolveShaderSourceOverride(nlohmann::json& pass, const char* sourceKey)
{
    const auto variants = pass.find("shaderSourceOverrides");
    if (variants == pass.end())
        return ShaderSourceOverride::Kept;
    bool valid = variants->is_object();
    if (valid)
        for (auto it = variants->begin(); it != variants->end(); ++it)
            valid = valid && (it.key() == "spirv" || it.key() == "wgsl") && (it->is_object() || it->is_null());
    if (!valid)
        return ShaderSourceOverride::Malformed;
    const auto selected = variants->find(sourceKey);
    if (selected != variants->end())
    {
        if (selected->is_null())
            return ShaderSourceOverride::Omitted;
        const auto patch = *selected;
        pass.erase("shaderSourceOverrides");
        pass.merge_patch(patch);
    }
    pass.erase("shaderSourceOverrides");
    return ShaderSourceOverride::Kept;
}

const char* ShaderSourceKey(ShaderSourceKind sourceKind)
{
    return sourceKind == ShaderSourceKind::Wgsl ? "wgsl" : "spirv";
}

// The names several enabled passes may publish with no duplicate-publish warning: the shared
// per-view targets listed here and the names the blueprint declares in "resources".
FlatSet<std::string> SharedPublishTargets(const RenderPipelineBlueprint& bp)
{
    FlatSet<std::string> targets;
    for (const char* name : {Names::View::Color, Names::View::Depth, Names::View::Resolve, Names::View::DepthResolved,
                             Names::View::GTAO, Names::View::HZB, Names::View::EffectiveColor,
                             Names::View::DepthResolvedPostOcean, Names::View::NormalRoughness})
        targets.Insert(name);
    for (const auto& r : bp.resources)
        targets.Insert(r.name);
    return targets;
}

// Grass and meshlet scatter consume their own named pyramids. Other occlusion
// pyramids need an explicit OcclusionCullP2 reader after the build.
void WarnUnreadOcclusionHzbBuilds(RenderPipelineBlueprint& bp, const std::vector<nlohmann::json>& passJson)
{
    for (size_t buildIndex = 0; buildIndex < bp.passes.size(); ++buildIndex)
    {
        const auto& pass = bp.passes[buildIndex];
        if (!pass.enabled || pass.type != "HZBBuild")
            continue;
        std::string reduce;
        if (JsonTryGetString(passJson[buildIndex], "reduce", reduce) && reduce == "nearest")
            continue;
        std::string output = Names::View::HZB;
        if (std::string authoredOutput;
            JsonTryGetString(passJson[buildIndex], "output", authoredOutput) && !authoredOutput.empty())
            output = std::move(authoredOutput);

        bool readAfter = false;
        std::string readerBeforeId;
        for (size_t otherIndex = 0; otherIndex < bp.passes.size(); ++otherIndex)
        {
            const auto& other = bp.passes[otherIndex];
            if (other.enabled && otherIndex > buildIndex &&
                ((other.type == "TerrainGrass" && output == Names::View::ForestOcclusionHZB) ||
                 (other.type == "ScatterB" && output == Names::View::MeshletOcclusionHZB)))
            {
                readAfter = true;
                break;
            }
            if (!other.enabled || other.type != "OcclusionCullP2")
                continue;
            std::string input = Names::View::HZB;
            if (std::string authoredInput;
                JsonTryGetString(passJson[otherIndex], "input", authoredInput) && !authoredInput.empty())
                input = std::move(authoredInput);
            if (input != output)
                continue;
            if (otherIndex > buildIndex)
            {
                readAfter = true;
                break;
            }
            if (readerBeforeId.empty())
                readerBeforeId = other.id;
        }
        if (readAfter)
            continue;

        PipelineIssue issue{};
        issue.severity = PipelineIssueSeverity::Warning;
        issue.nodeId = pass.id;
        if (!readerBeforeId.empty())
            issue.message = "pass '" + pass.id + "' builds the occlusion pyramid '" + output +
                            "' after OcclusionCullP2 '" + readerBeforeId + "', which cannot read it; move '" +
                            pass.id + "' above '" + readerBeforeId + "'";
        else
            issue.message = "pass '" + pass.id + "' builds the occlusion pyramid '" + output +
                            "' with no enabled OcclusionCullP2 pass after it to read it; add an OcclusionCullP2 pass "
                            "after '" +
                            pass.id + "' or remove '" + pass.id + "'";
        bp.issues.push_back(std::move(issue));
    }
}

void ValidateBlueprint(RenderPipelineBlueprint& bp, const RenderPipelineNodeRegistry& registry,
                       const ShaderMetaLookup& preloadedMeta,
                       const FlatMap<std::string, std::string>& waitingWriters)
{
    auto addIssue = [&](PipelineIssueSeverity sev, std::string msg, std::string nodeId = std::string())
    {
        PipelineIssue iss{};
        iss.severity = sev;
        iss.message = std::move(msg);
        iss.nodeId = std::move(nodeId);
        bp.issues.push_back(std::move(iss));
    };

    // Parse each accepted pass's JSON once; reused by every sub-check.
    std::vector<nlohmann::json> passJson(bp.passes.size());
    for (size_t i = 0; i < bp.passes.size(); ++i)
    {
        try
        {
            passJson[i] = nlohmann::json::parse(bp.passes[i].passJson);
        }
        catch (...)
        {
            passJson[i] = nlohmann::json::object();
        }
    }

    // ── Valid-target set: builtins ∪ declared resources ∪ scan-derived publishes ──
    // NormalRoughness is engine-published (ReflectionsProvider creates it when a
    // blueprint predates the SSR targets), so it is valid without a declaration.
    // The builtins exist without a writer pass, so they count as written; a name a node writes is its publish.
    // The view has the sample count, so a multisampled view without a DepthResolve node is found only at
    // the first read of View.DepthResolved, which warns.
    FlatSet<std::string> engineWritten;
    for (const char* name : {Names::View::Color, Names::View::Depth, Names::View::Resolve, Names::View::DepthResolved,
                             Names::View::NormalRoughness, Names::View::BloomSampleDelta})
        engineWritten.Insert(name);
    FlatSet<std::string> validSet = engineWritten;
    std::unordered_map<std::string, RenderGraph::RGResourceKind> resourceKinds;
    for (const auto& name : validSet)
        resourceKinds.emplace(name, RenderGraph::RGResourceKind::Texture);
    std::vector<nlohmann::json> resourceJson;
    resourceJson.reserve(bp.resources.size());
    for (const auto& r : bp.resources)
    {
        validSet.Insert(r.name);
        const auto& json = resourceJson.emplace_back(nlohmann::json::parse(r.resourceJson, nullptr, false));
        if (!json.is_object())
            continue;
        std::string kind;
        (void)JsonTryGetString(json, "kind", kind);
        kind = ToLowerAscii(kind);
        if (kind.empty() || kind == "texture")
            resourceKinds.emplace(r.name, RenderGraph::RGResourceKind::Texture);
        else if (kind == "buffer")
            resourceKinds.emplace(r.name, RenderGraph::RGResourceKind::Buffer);
    }
    for (size_t i = 0; i < bp.passes.size(); ++i)
    {
        const RenderPipelineNodeResourceFields& fields = ResourceFieldsForType(registry, bp.passes[i].type);
        const auto& pj = passJson[i];
        for (const auto& [key, defaultName] : fields.PublishKeys)
        {
            std::string name;
            if (!JsonTryGetString(pj, key.c_str(), name) || name.empty())
                name = defaultName;
            if (name.empty())
                continue;
            validSet.Insert(name);
            const auto ref = std::find_if(fields.RefKeys.begin(), fields.RefKeys.end(),
                                          [&key](const auto& candidate) { return candidate.Key == key; });
            if (ref != fields.RefKeys.end() && ref->Kind)
                resourceKinds.try_emplace(name, *ref->Kind);
        }
        for (const auto& name : fields.StaticPublishNames)
            validSet.Insert(name);
    }
    const std::vector<std::string> validList(validSet.begin(), validSet.end());

    // ── Resource-ref resolution (Error) ──
    auto checkRef = [&](const std::string& value, const std::string& field, const std::string& nodeId)
    {
        if (value.empty() || validSet.Contains(value))
            return;
        addIssue(PipelineIssueSeverity::Error,
                 "unresolvable resource reference '" + value + "' in field '" + field + "'" +
                     NearestNameSuffix(value, validList),
                 nodeId);
    };

    for (size_t i = 0; i < bp.passes.size(); ++i)
    {
        const auto& pass = bp.passes[i];
        const auto& pj = passJson[i];
        {
            const RenderPipelineNodeResourceFields& rf = ResourceFieldsForType(registry, pass.type);
            for (const auto& ref : rf.RefKeys)
            {
                std::string value;
                if (!JsonTryGetString(pj, ref.Key.c_str(), value))
                    continue;
                checkRef(value, ref.Key, pass.id);
                if (!ref.Kind)
                    continue;
                const auto kind = resourceKinds.find(value);
                if (kind != resourceKinds.end() && kind->second != *ref.Kind)
                {
                    const char* expected = *ref.Kind == RenderGraph::RGResourceKind::Buffer ? "buffer" : "texture";
                    addIssue(PipelineIssueSeverity::Error,
                             "field '" + ref.Key + "' requires a " + expected + " resource; '" + value +
                                 "' has a different kind",
                             pass.id);
                }
            }
            for (const auto& key : rf.RefMapKeys)
            {
                auto it = pj.find(key);
                if (it == pj.end() || !it->is_object())
                    continue;
                for (auto e = it->begin(); e != it->end(); ++e)
                    if (e.value().is_string())
                        checkRef(e.value().get<std::string>(), key + "." + e.key(), pass.id);
            }
            if (!rf.InputKey.empty())
            {
                std::string val;
                if (JsonTryGetString(pj, rf.InputKey.c_str(), val) && !val.empty())
                {
                    std::vector<std::string> inputKeys;
                    if (auto it = pj.find("inputs"); it != pj.end() && it->is_object())
                        for (auto e = it->begin(); e != it->end(); ++e)
                            inputKeys.push_back(e.key());
                    if (std::find(inputKeys.begin(), inputKeys.end(), val) == inputKeys.end())
                        addIssue(PipelineIssueSeverity::Error,
                                 "'" + rf.InputKey + "' names '" + val +
                                     "' which is not one of this pass's inputs" +
                                     NearestNameSuffix(val, inputKeys),
                                 pass.id);
                }
            }
        }

        std::string crt;
        if (JsonTryGetString(pj, "colorResolveTarget", crt))
            checkRef(crt, "colorResolveTarget", pass.id);
    }

    // Explicit pipeline outputs (the FinalColor default lands later and is a builtin).
    for (const auto& o : bp.outputs)
        checkRef(o.resourceRef, "outputs." + o.name, std::string());

    // ── Reads of a declared resource that no pass writes (Error) ──
    // A declared resource is a pool import that only a pass writes, and pool memory is never zeroed.
    // A disabled pass counts as a writer; the names the engine seeds count as written.
    {
        FlatSet<std::string> written;
        for (const auto& name : engineWritten)
            written.Insert(name);
        for (size_t i = 0; i < bp.passes.size(); ++i)
            CollectWrites(registry, bp.passes[i].type, passJson[i], written);
        const FlatMap<std::string, bool> startUndefined = DeclaredWithUndefinedContents(bp);
        for (const auto& output : bp.outputs)
        {
            if (startUndefined.Find(output.resourceRef) && !written.Contains(output.resourceRef) &&
                waitingWriters.Find(output.resourceRef) == nullptr)
                addIssue(PipelineIssueSeverity::Error, "output '" + output.name + "' reads '" + output.resourceRef +
                         "', which the pipeline declares but no pass writes. Add a writer or select a written output.");
        }
        for (size_t i = 0; i < bp.passes.size(); ++i)
            for (const auto& read : CollectReads(ResourceFieldsForType(registry, bp.passes[i].type), passJson[i]))
            {
                const bool* isBuffer = startUndefined.Find(read);
                if (isBuffer == nullptr || written.Contains(read))
                    continue;
                addIssue(PipelineIssueSeverity::Error,
                         "pass '" + bp.passes[i].id + "' reads '" + read +
                             "', which the pipeline declares but no pass writes. Add the pass that writes '" + read +
                             "' or correct the name it writes, or remove the read" +
                             (*isBuffer ? ". For a history buffer that starts empty, add \"zeroOnCreate\": true to "
                                          "its declaration"
                                        : ""),
                         bp.passes[i].id);
            }
    }

    // ── Resource blob schema (Error): kind/scope/format/usage/memoryUsage/size ──
    bool warnedResolveWithoutTarget = false;
    for (size_t i = 0; i < bp.resources.size(); ++i)
    {
        const auto& r = bp.resources[i];
        const auto& jr = resourceJson[i];
        if (!jr.is_object())
            continue;

        // A resource-local size variable named like a constant shadows it (locals
        // seed after constants in the evaluator, so the local silently wins).
        if (!bp.constants.empty() && jr.contains("size") && jr["size"].is_object())
        {
            const auto& szv = jr["size"];
            if (szv.contains("variables") && szv["variables"].is_object())
                for (auto e = szv["variables"].begin(); e != szv["variables"].end(); ++e)
                    if (bp.constants.count(e.key()))
                        addIssue(PipelineIssueSeverity::Warning,
                                 "resource '" + r.name + "': size variable '" + e.key() +
                                     "' shadows pipeline constant '" + e.key() + "'");
        }

        std::string kind;
        (void)JsonTryGetString(jr, "kind", kind);
        const std::string kindLower = ToLowerAscii(kind);
        const bool isBuffer = kindLower == "buffer";
        const bool isTexture = kindLower.empty() || kindLower == "texture";
        if (!isBuffer && !isTexture)
            addIssue(PipelineIssueSeverity::Error,
                     "resource '" + r.name + "': unknown kind '" + kind +
                         "' (expected Texture or Buffer).");

        if (const auto transient = jr.find("transient"); transient != jr.end())
        {
            if (!isTexture || !transient->is_boolean())
                addIssue(PipelineIssueSeverity::Error,
                         "resource '" + r.name + "': 'transient' must be a Boolean on a texture");
            else if (transient->get<bool>() &&
                     std::any_of(bp.outputs.begin(), bp.outputs.end(),
                                 [&r](const auto& output) { return output.resourceRef == r.name; }))
                addIssue(PipelineIssueSeverity::Error,
                         "resource '" + r.name + "': a transient texture cannot be a pipeline output");
        }

        std::string scope;
        const bool hasScope = JsonTryGetString(jr, "scope", scope) && !scope.empty();
        const std::string scopeLower = ToLowerAscii(scope);
        if (hasScope && scopeLower != "frame" && scopeLower != "perview" && scopeLower != "view")
            addIssue(PipelineIssueSeverity::Error,
                     "resource '" + r.name + "': unknown scope '" + scope + "' (expected Frame or PerView).");

        std::string basis;
        const bool hasBasis =
            jr.contains("extent") && jr["extent"].is_object() && JsonTryGetString(jr["extent"], "basis", basis);
        const std::string basisLower = ToLowerAscii(basis);
        if (hasBasis && basisLower != "render" && basisLower != "output" && basisLower != "resolve")
            addIssue(PipelineIssueSeverity::Error,
                     "resource '" + r.name + "': unknown extent basis '" + basis +
                         "' (expected render, output or resolve).");
        if (basisLower == "resolve")
        {
            // With no colorResolveTarget, View.Resolve is the display target from the first pass on.
            if (bp.worldColorResolveTargetRef.empty() && !warnedResolveWithoutTarget)
            {
                warnedResolveWithoutTarget = true;
                addIssue(PipelineIssueSeverity::Warning,
                         "pipeline '" + bp.pipelineName +
                             "': extent basis \"resolve\" needs a colorResolveTarget. With none, View.Resolve is the "
                             "display target from the start, so '" + r.name +
                             "' takes the display extent before the upscale too. Name the scene color as the "
                             "world pass's colorResolveTarget.");
            }

            if (scopeLower != "perview" && scopeLower != "view")
                addIssue(PipelineIssueSeverity::Error,
                         "resource '" + r.name +
                             "': extent basis \"resolve\" needs scope PerView: it follows one view's color.");
            for (size_t passIndex = 0; passIndex < bp.passes.size(); ++passIndex)
                if (bp.passes[passIndex].type == "RenderScaleUpscale" && passJson[passIndex].value("output", "") == r.name)
                    addIssue(PipelineIssueSeverity::Error,
                             "resource '" + r.name + "': extent basis \"resolve\" cannot size the output of '" +
                                 bp.passes[passIndex].id +
                                 "': the pass sizes its output before it upscales. Declare it \"output\".",
                             bp.passes[passIndex].id);
        }

        if (isTexture)
        {
            std::string fmt;
            if (JsonTryGetString(jr, "format", fmt) && !TextureFormatTable().Lookup(fmt))
                addIssue(PipelineIssueSeverity::Error,
                         "resource '" + r.name + "': unknown texture format '" + fmt + "'" +
                             NearestNameSuffix(fmt, TextureFormatTable().ValidNames()));
        }

        if (jr.contains("usage") && jr["usage"].is_array())
        {
            for (const auto& u : jr["usage"])
            {
                if (!u.is_string())
                    continue;
                const std::string us = u.get<std::string>();
                const bool ok = isBuffer ? static_cast<bool>(BufferUsageTable().Lookup(us))
                                         : static_cast<bool>(TextureUsageTable().Lookup(us));
                if (!ok)
                    addIssue(PipelineIssueSeverity::Error,
                             "resource '" + r.name + "': unknown " +
                                 (isBuffer ? "buffer" : "texture") + " usage '" + us + "'");
            }
        }

        if (isBuffer)
        {
            std::string mem;
            if (JsonTryGetString(jr, "memoryUsage", mem) && !BufferMemoryUsageTable().Lookup(mem))
                addIssue(PipelineIssueSeverity::Error,
                         "resource '" + r.name + "': unknown memoryUsage '" + mem + "'" +
                             NearestNameSuffix(mem, BufferMemoryUsageTable().ValidNames()));

            if (jr.contains("size") && jr["size"].is_object())
            {
                const auto& sz = jr["size"];
                std::string expr;
                if (JsonTryGetString(sz, "expression", expr) && !expr.empty())
                {
                    // Seed the constants, then dummy positive extents, as MaterializeBuffer does: the check
                    // finds parse and name errors, not a value. The map is a std::unordered_map, the type
                    // that Expr::BuildVariables and Expr::EvalExpression take.
                    std::unordered_map<std::string, double> vars;
                    for (const auto& kv : bp.constants)
                        vars[kv.first] = kv.second;
                    vars["renderWidth"] = 1920.0;
                    vars["renderHeight"] = 1080.0;
                    std::string err;
                    if (sz.contains("variables"))
                        (void)Expr::BuildVariables(sz["variables"], vars, &err);
                    double v = 0.0;
                    if (!Expr::EvalExpression(expr, vars, v, &err))
                        addIssue(PipelineIssueSeverity::Error,
                                 "resource '" + r.name + "': size expression '" + expr +
                                     "' failed to evaluate: " + err);
                }
            }
        }
    }

    // ── shaderPkg existence + reflection ──
    // Empty-but-required is a structural Error. Absolute package paths need no
    // resolver and are always validated. Skip relative paths only when no
    // resolver is installed (in-code/test compile); a configured resolver that
    // cannot load a required package is an Error. Loaded metadata gates binding
    // and push-constant name checks (Warning).
    const bool resolverUnconfigured = !Utils::HasShaderPathResolver();
    if (resolverUnconfigured)
        Logger::Log::Info("[RenderPipeline] relative shaderpkg checks skipped: no shader path "
                          "resolver configured (in-code/test compile).");
    FlatMap<std::string, ShaderMeta> metaByPackage;
    for (size_t i = 0; i < bp.passes.size(); ++i)
    {
        const auto& pass = bp.passes[i];
        const auto& pj = passJson[i];

        std::string pkg;
        const bool hasPkg = JsonTryGetString(pj, "shaderPkg", pkg) && !pkg.empty();
        if (RequiresShaderPkg(pass.type) && !hasPkg)
        {
            addIssue(PipelineIssueSeverity::Error,
                     "pass type '" + pass.type + "' requires a non-empty 'shaderPkg'.", pass.id);
            continue;
        }
        if (!hasPkg || (resolverUnconfigured && !std::filesystem::path(pkg).is_absolute()))
            continue;

        std::string err;
        const ShaderMeta* meta = FindShaderMeta(pkg, preloadedMeta, metaByPackage, err);
        if (!meta)
        {
            addIssue(PipelineIssueSeverity::Error,
                     "shaderPkg '" + pkg + "' could not be loaded: " +
                         (err.empty() ? std::string("not found") : err) +
                         ". Point the pass's \"shaderPkg\" at a package that exists, or delete the pass and "
                         "point the passes that read its output at the input it read.",
                     pass.id);
            continue;
        }

        std::vector<std::string> pcMembers;
        FlatSet<std::string> pcSet;
        for (const auto& pc : meta->PushConstants)
            for (const auto& mem : pc.Block.Members)
            {
                pcMembers.push_back(mem.Name);
                pcSet.Insert(mem.Name);
            }
        std::vector<std::string> set0;
        FlatSet<std::string> bindSet;
        for (const auto& setMeta : meta->Sets)
            if (setMeta.Set == 0)
                for (const auto& b : setMeta.Bindings)
                {
                    set0.push_back(b.Name);
                    bindSet.Insert(b.Name);
                }

        if (auto it = pj.find("pushConstants"); it != pj.end() && it->is_object())
            for (auto e = it->begin(); e != it->end(); ++e)
                if (!pcSet.Contains(e.key()))
                    addIssue(PipelineIssueSeverity::Warning,
                             "pushConstant '" + e.key() + "' is not a push-constant member of "
                             "shaderpkg '" + pkg + "'" + NearestNameSuffix(e.key(), pcMembers),
                             pass.id);

        for (const char* refKey : {"inputs", "buffers"})
            if (auto it = pj.find(refKey); it != pj.end() && it->is_object())
                for (auto e = it->begin(); e != it->end(); ++e)
                    if (!bindSet.Contains(e.key()))
                        addIssue(PipelineIssueSeverity::Warning,
                                 std::string(refKey) + " binding '" + e.key() +
                                     "' has no set-0 binding in shaderpkg '" + pkg + "'" +
                                     NearestNameSuffix(e.key(), set0),
                                 pass.id);
    }

    // ── skipWhen keys vs the PostProcessSettings read registry, inputGates vs the
    // pass's inputs and the settings gates (Warning) ──
    using ::GameEngine::Engine::Renderer::PostProcessSettings;
    const std::vector<std::string>& readable = PostProcessSettings::ReadableFieldNames();
    FlatSet<std::string> readableSet;
    std::vector<std::string> gateNames;
    for (const std::string& name : readable)
    {
        readableSet.Insert(name);
        if (PostProcessSettings::IsGateName(name))
            gateNames.push_back(name);
    }
    for (size_t i = 0; i < bp.passes.size(); ++i)
    {
        const auto& pj = passJson[i];
        if (auto it = pj.find("skipWhen"); it != pj.end() && it->is_object())
            for (auto e = it->begin(); e != it->end(); ++e)
                if (!readableSet.Contains(e.key()))
                    addIssue(PipelineIssueSeverity::Warning,
                             "skipWhen field '" + e.key() +
                                 "' is not a readable PostProcessSettings field" +
                                 NearestNameSuffix(e.key(), readable),
                             bp.passes[i].id);
        if (auto it = pj.find("inputGates"); it != pj.end() && it->is_object())
            for (auto e = it->begin(); e != it->end(); ++e)
                if (std::string issue = InputGateIssue(pj, e.key(), *e, gateNames); !issue.empty())
                    addIssue(PipelineIssueSeverity::Warning, std::move(issue), bp.passes[i].id);
    }

    // ── Duplicate published output names (Warning) ──
    // Frame resources are last-writer-wins. Warn when two enabled passes publish one name that is not
    // a shared target. A static publish counts once per node type: the passes of one type publish the same names.
    const FlatSet<std::string> sanctionedTargets = SharedPublishTargets(bp);

    FlatMap<std::string, int> pubCounts;
    FlatSet<std::pair<std::string, std::string>> staticPublishes; // (name, node type)
    for (size_t i = 0; i < bp.passes.size(); ++i)
    {
        if (!bp.passes[i].enabled)
            continue;
        const RenderPipelineNodeResourceFields& fields = ResourceFieldsForType(registry, bp.passes[i].type);
        const auto& pj = passJson[i];
        for (const auto& [key, defaultName] : fields.PublishKeys)
        {
            std::string published;
            if (JsonTryGetString(pj, key.c_str(), published) && !published.empty())
                ++pubCounts.GetOrInsert(published);
        }
        for (const auto& name : fields.StaticPublishNames)
            staticPublishes.Insert({name, bp.passes[i].type});
    }
    for (const auto& nameAndType : staticPublishes)
        ++pubCounts.GetOrInsert(nameAndType.first);
    for (const auto& kv : pubCounts)
        if (kv.second > 1 && !sanctionedTargets.Contains(kv.first))
            addIssue(PipelineIssueSeverity::Warning,
                     "output name '" + kv.first + "' is published by " +
                         std::to_string(kv.second) + " enabled passes with no declared target.");

    WarnUnreadOcclusionHzbBuilds(bp, passJson);
}

// One raster target of the internal-resolution split, named `name`: a caller target's format at the internal
// extent and the view's sample count. Pool-persistent, so the HZB, AO and fog consumers bind a physical at
// declaration.
Rendering::RenderGraph::RGTexture ImportRenderScaleSplitTarget(Rendering::RenderGraph::RGFrame& frame,
                                                               const std::string& name,
                                                               const Rendering::RenderGraph::RGResourceDesc& caller,
                                                               uint32_t usage, uint32_t samples, uint32_t width,
                                                               uint32_t height)
{
    Rendering::TextureDesc textureDesc{};
    textureDesc.width = width;
    textureDesc.height = height;
    textureDesc.depth = 1;
    textureDesc.mipLevels = 1;
    textureDesc.arrayLayers = 1;
    textureDesc.sampleCount = samples;
    textureDesc.format = caller.Format;
    textureDesc.usage = usage;
    textureDesc.debugName = name.c_str();
    return frame.ImportPersistentTexture(name.c_str(), textureDesc);
}

// Why a multisampled view cannot split, or null when it can. The crossing writes the caller's
// single-sample resolve at the display extent and reads the single-sample View.DepthResolved.
const char* MultisampledSplitBlocker(const Rendering::RenderGraph::RGFrame& frame,
                                     Rendering::RenderGraph::RGTexture callerResolve, uint32_t width,
                                     uint32_t height, bool hasDepthResolve)
{
    if (!callerResolve.IsValid())
        return "the view has no single-sample resolve target";
    const auto& resolveDesc = frame.Graph().ResourceDesc(callerResolve.Id);
    if (resolveDesc.SampleCount > 1 || resolveDesc.Width != width || resolveDesc.Height != height)
        return "the view's resolve target is not a single-sample target at the view's extent";
    if (!hasDepthResolve)
        return "the pipeline has no enabled DepthResolve node to resolve the multisampled depth";
    return nullptr;
}

} // namespace

RenderPipelineBlueprint RenderPipelineCompiler::Compile(const GameEngine::RenderPipelineAsset& asset,
                                                        const RenderPipelineNodeRegistry& registry,
                                                        Rendering::ShaderSourceKind sourceKind,
                                                        UnknownPassTypes unknownPassTypes,
                                                        const ShaderMetaLookup& preloadedMeta) const
{
    RenderPipelineBlueprint bp{};
    bp.schemaVersion = asset.GetDocument().schemaVersion;
    bp.pipelineName = asset.GetDocument().pipelineName;
    bp.sourcePath = asset.GetPath().string();
    const char* sourceKey = ShaderSourceKey(sourceKind);
    bp.contentHash = Hashing::Fnv1a64(asset.GetDocument().jsonText + sourceKey);

    // Carry forward any asset-loader errors as pipeline issues.
    for (const auto& e : asset.GetErrors())
    {
        PipelineIssue iss{};
        iss.severity = PipelineIssueSeverity::Error;
        iss.message = e;
        bp.issues.push_back(std::move(iss));
    }

    if (asset.GetDocument().jsonText.empty())
    {
        PipelineIssue iss{};
        iss.severity = PipelineIssueSeverity::Error;
        iss.message = "RenderPipelineCompiler: asset contains no JSON text.";
        bp.issues.push_back(std::move(iss));
        return bp;
    }

    nlohmann::json root;
    try
    {
        root = nlohmann::json::parse(asset.GetDocument().jsonText);
    }
    catch (const std::exception& e)
    {
        PipelineIssue iss{};
        iss.severity = PipelineIssueSeverity::Error;
        iss.message = std::string("RenderPipelineCompiler: JSON parse failed: ") + e.what();
        bp.issues.push_back(std::move(iss));
        return bp;
    }

    if (!root.is_object())
    {
        PipelineIssue iss{};
        iss.severity = PipelineIssueSeverity::Error;
        iss.message = "RenderPipelineCompiler: root must be a JSON object.";
        bp.issues.push_back(std::move(iss));
        return bp;
    }

    BypassLegacyHeightFog(root);

    // Read canonical schemaVersion/pipelineName from compiler view (authoritative for runtime)
    {
        int v = 0;
        if (root.contains("schemaVersion") && root["schemaVersion"].is_number_integer())
            v = root["schemaVersion"].get<int>();
        bp.schemaVersion = v > 0 ? (uint32_t)v : 0u;
        if (bp.schemaVersion != 2u)
        {
            PipelineIssue iss{};
            iss.severity = PipelineIssueSeverity::Error;
            iss.message = "RenderPipelineCompiler: unsupported schemaVersion (expected 2).";
            bp.issues.push_back(std::move(iss));
        }

        std::string n;
        if (JsonTryGetString(root, "pipelineName", n) || JsonTryGetString(root, "name", n))
            bp.pipelineName = n;
        if (bp.pipelineName.empty())
            bp.pipelineName = asset.GetPath().stem().string();
    }

    // Outputs (optional)
    if (root.contains("outputs") && root["outputs"].is_object())
    {
        for (auto it = root["outputs"].begin(); it != root["outputs"].end(); ++it)
        {
            if (!it.value().is_string())
                continue;
            RenderPipelineBlueprint::Output o{};
            o.name = it.key();
            o.resourceRef = it.value().get<std::string>();
            bp.outputs.push_back(std::move(o));
        }
    }

    // Resources (optional) – stored as JSON blobs for the runtime instance
    if (root.contains("resources"))
    {
        const auto& r = root["resources"];
        if (r.is_object())
        {
            for (auto it = r.begin(); it != r.end(); ++it)
            {
                RenderPipelineBlueprint::Resource res{};
                res.name = it.key();
                res.resourceJson = it.value().dump();
                bp.resources.push_back(std::move(res));
            }
        }
        else if (r.is_array())
        {
            for (size_t i = 0; i < r.size(); ++i)
            {
                const auto& e = r[i];
                if (!e.is_object())
                    continue;
                std::string name;
                if (!JsonTryGetString(e, "name", name) || name.empty())
                    continue;
                RenderPipelineBlueprint::Resource res{};
                res.name = name;
                res.resourceJson = e.dump();
                bp.resources.push_back(std::move(res));
            }
        }
        else
        {
            PipelineIssue iss{};
            iss.severity = PipelineIssueSeverity::Error;
            iss.message = "RenderPipelineCompiler: 'resources' must be an object or array.";
            bp.issues.push_back(std::move(iss));
        }
    }

    // Constants (optional): top-level name->number, seeded into the buffer-size
    // expression evaluator before per-resource variables (S2.2). Reserved extent
    // identifiers and non-number values are rejected here; a resource-local
    // variable shadowing a constant is a Warning raised in ValidateBlueprint.
    if (root.contains("constants"))
    {
        const auto& c = root["constants"];
        if (!c.is_object())
        {
            PipelineIssue iss{};
            iss.severity = PipelineIssueSeverity::Error;
            iss.message = "RenderPipelineCompiler: 'constants' must be a JSON object.";
            bp.issues.push_back(std::move(iss));
        }
        else
        {
            for (auto it = c.begin(); it != c.end(); ++it)
            {
                const std::string& name = it.key();
                if (name == "renderWidth" || name == "renderHeight")
                {
                    PipelineIssue iss{};
                    iss.severity = PipelineIssueSeverity::Error;
                    iss.message = "RenderPipelineCompiler: constant '" + name +
                                  "' shadows a reserved extent identifier.";
                    bp.issues.push_back(std::move(iss));
                    continue;
                }
                if (!it.value().is_number())
                {
                    PipelineIssue iss{};
                    iss.severity = PipelineIssueSeverity::Error;
                    iss.message =
                        "RenderPipelineCompiler: constant '" + name + "' must be a number.";
                    bp.issues.push_back(std::move(iss));
                    continue;
                }
                bp.constants[name] = it.value().get<double>();
            }
        }
    }

    // Passes (required, schemaVersion 2)
    if (!root.contains("passes") || !root["passes"].is_array())
    {
        PipelineIssue iss{};
        iss.severity = PipelineIssueSeverity::Error;
        iss.message = "RenderPipelineCompiler: missing required array field 'passes'.";
        bp.issues.push_back(std::move(iss));
        return bp;
    }

    FlatSet<std::string> ids;
    const auto& passes = root["passes"];
    // Passes left out for the project's scripts, with their JSON, for the readers that wait on them.
    std::vector<std::pair<std::string, nlohmann::json>> waitingPasses;
    for (size_t i = 0; i < passes.size(); ++i)
    {
        auto p = passes[i];
        if (!p.is_object())
        {
            PipelineIssue iss{};
            iss.severity = PipelineIssueSeverity::Error;
            iss.message = "RenderPipelineCompiler: pass entry must be an object (passes[" + std::to_string(i) + "]).";
            bp.issues.push_back(std::move(iss));
            continue;
        }

        const ShaderSourceOverride sourceOverride = ResolveShaderSourceOverride(p, sourceKey);
        if (sourceOverride == ShaderSourceOverride::Malformed)
        {
            PipelineIssue issue{};
            issue.severity = PipelineIssueSeverity::Error;
            issue.message = "RenderPipelineCompiler: shaderSourceOverrides requires spirv/wgsl objects or null (passes[" + std::to_string(i) + "]).";
            bp.issues.push_back(std::move(issue));
            continue;
        }
        if (sourceOverride == ShaderSourceOverride::Omitted)
            continue;

        std::string id;
        std::string type;
        if (!JsonTryGetString(p, "id", id) || id.empty())
        {
            PipelineIssue iss{};
            iss.severity = PipelineIssueSeverity::Error;
            iss.message = "RenderPipelineCompiler: pass is missing string field 'id' (passes[" + std::to_string(i) + "]).";
            bp.issues.push_back(std::move(iss));
            continue;
        }
        if (!JsonTryGetString(p, "type", type) || type.empty())
        {
            PipelineIssue iss{};
            iss.severity = PipelineIssueSeverity::Error;
            iss.nodeId = id;
            iss.message = "RenderPipelineCompiler: pass '" + id + "' is missing string field 'type'.";
            bp.issues.push_back(std::move(iss));
            continue;
        }

        if (!ids.Insert(id))
        {
            PipelineIssue iss{};
            iss.severity = PipelineIssueSeverity::Error;
            iss.nodeId = id;
            iss.message = "RenderPipelineCompiler: duplicate pass id '" + id + "'.";
            bp.issues.push_back(std::move(iss));
            continue;
        }

        const auto* typeInfo = registry.Find(type);
        if (!typeInfo)
        {
            PipelineIssue iss{};
            iss.severity = PipelineIssueSeverity::Error;
            iss.nodeId = id;
            if (unknownPassTypes == UnknownPassTypes::PendingScripts)
            {
                iss.severity = PipelineIssueSeverity::Info;
                iss.code = PipelineIssueCode::PendingScriptPass;
                iss.message = "RenderPipelineCompiler: pass '" + id + "' (type '" + type +
                              "') waits for the project's scripts to register its type; it joins once they are "
                              "built.";
                waitingPasses.emplace_back(id, p);
            }
            else
            {
                iss.code = PipelineIssueCode::UnknownPassType;
                iss.message = "RenderPipelineCompiler: unknown pass type '" + type + "' (node '" + id +
                              "'): no loaded scripts register it; build the scripts or install the package that "
                              "provides it, or remove the node.";
            }
            bp.issues.push_back(std::move(iss));
            continue;
        }

        RenderPipelineBlueprint::Pass nb{};
        nb.id = id;
        nb.type = type;
        nb.perView = typeInfo->perView;
        nb.enabled = true;
        (void)JsonTryGetBool(p, "enabled", nb.enabled);
        nb.passJson = p.dump();

        // The pass that resolves the scene color into a sampled target (e.g. the
        // World pass -> "SceneColor") defines where the FX chain reads from. Record
        // it so MSAA-off can render the scene straight into that target.
        if (std::string crt; JsonTryGetString(p, "colorResolveTarget", crt) && !crt.empty())
            bp.worldColorResolveTargetRef = crt;

        std::string phaseStr;
        if (JsonTryGetString(p, "phase", phaseStr))
            nb.phase = ParsePassPhase(phaseStr);

        if (p.contains("tags") && p["tags"].is_array())
        {
            for (const auto& t : p["tags"])
            {
                if (t.is_string())
                    nb.tags.push_back(GameEngine::HashStringId(t.get<std::string>()));
            }
        }
        if (p.contains("after") && p["after"].is_array())
        {
            for (const auto& t : p["after"])
            {
                if (t.is_string())
                    nb.afterTags.push_back(GameEngine::HashStringId(t.get<std::string>()));
            }
        }

        bp.passes.push_back(std::move(nb));
    }

    OrderPipelinePasses(bp, registry);
    LowerAndOrderTextureVersions(bp, registry, root);

    // Semantic validation: resource refs, resource-blob enums, shaderpkg
    // reflection, skipWhen fields. Errors reject the blueprint wholesale at the
    // FrameOrchestrator enforcement point (last-good pipeline kept).
    FlatMap<std::string, std::string> waitingWriters;
    if (!waitingPasses.empty())
        waitingWriters = LeaveOutPassesThatReadWaitingOnes(bp, registry, std::move(waitingPasses));

    ValidateBlueprint(bp, registry, preloadedMeta, waitingWriters);

    // Default outputs if not specified
    if (bp.outputs.empty())
    {
        RenderPipelineBlueprint::Output o{};
        o.name = Names::Output::FinalColor;
        o.resourceRef = Names::View::Resolve;
        bp.outputs.push_back(std::move(o));
    }

    // The same source without its waiting passes is a different blueprint from the full graph.
    std::string pendingIds;
    for (const auto& issue : bp.issues)
    {
        if (issue.code == PipelineIssueCode::PendingScriptPass || issue.code == PipelineIssueCode::PendingScriptReader)
            pendingIds += issue.nodeId + '\n';
    }
    if (!pendingIds.empty())
        bp.contentHash ^= Hashing::Fnv1a64("pending script passes\n" + pendingIds);

    return bp;
}

std::vector<std::string> RenderPipelineCompiler::ShaderPackagesOf(const GameEngine::RenderPipelineAsset& asset,
                                                                  Rendering::ShaderSourceKind sourceKind)
{
    std::vector<std::string> packages;
    nlohmann::json root = nlohmann::json::parse(asset.GetDocument().jsonText, nullptr, false);
    if (!root.is_object())
        return packages;
    BypassLegacyHeightFog(root);
    const auto passes = root.find("passes");
    if (passes == root.end() || !passes->is_array())
        return packages;
    const char* sourceKey = ShaderSourceKey(sourceKind);
    for (nlohmann::json pass : *passes)
    {
        if (!pass.is_object() || ResolveShaderSourceOverride(pass, sourceKey) != ShaderSourceOverride::Kept)
            continue;
        std::string package;
        if (JsonTryGetString(pass, "shaderPkg", package) && !package.empty() &&
            std::find(packages.begin(), packages.end(), package) == packages.end())
            packages.push_back(std::move(package));
    }
    return packages;
}

struct RenderPipelineInstance::ResourceDescription
{
    enum class Kind
    {
        Invalid,
        Texture,
        Buffer
    };
    Kind Type = Kind::Invalid;
    bool PerView = false;
    // "preExposed": the texture holds scene colour stored at the frame's pre-exposure P
    // (pre_exposure_snapshot.comp); a reader of absolute values divides by P.
    bool PreExposed = false;
    bool AbsoluteExtent = false;
    bool Transient = false;
    // What a relative extent scales: the render extent, the display extent, or the extent of the
    // view's colour (View.Resolve) when the resource is first imported in the frame.
    enum class ExtentBasis
    {
        Render,
        Output,
        Resolve
    };
    ExtentBasis Basis = ExtentBasis::Render;
    float ScaleX = 1.0f;
    float ScaleY = 1.0f;
    Rendering::TextureDesc Texture{};
    nlohmann::json Buffer;
    std::string VersionProducer;

    explicit ResourceDescription(const RenderPipelineBlueprint::Resource& resource)
        : VersionProducer(resource.VersionProducer)
    {
        nlohmann::json jr;
        try
        {
            GE_CPU_PROFILE_SCOPE("RenderPipeline.ParseResource");
            jr = nlohmann::json::parse(resource.resourceJson);
        }
        catch (...)
        {
            return;
        }
        if (!jr.is_object())
            return;
        std::string kind;
        std::string scope;
        (void)JsonTryGetString(jr, "kind", kind);
        (void)JsonTryGetString(jr, "scope", scope);
        kind = ToLowerAscii(kind);
        scope = ToLowerAscii(scope);
        PerView = scope == "perview" || scope == "view";
        if (kind == "buffer")
        {
            Type = Kind::Buffer;
            Buffer = std::move(jr);
            return;
        }
        if (!kind.empty() && kind != "texture")
            return;
        Type = Kind::Texture;
        (void)JsonTryGetBool(jr, "transient", Transient);
        if (jr.contains("preExposed") && jr["preExposed"].is_boolean())
            PreExposed = jr["preExposed"].get<bool>();

        Rendering::TextureFormat fmt = Rendering::TextureFormat::RGBA8_UNORM;
        std::string fmtStr;
        if (JsonTryGetString(jr, "format", fmtStr))
        {
            if (auto f = TextureFormatTable().Lookup(fmtStr))
                fmt = *f;
            else
                WarnUnknownEnumOnce("TextureFormat", fmtStr, TextureFormatTable().ValidNames());
        }

        uint32_t sampleCount = 1u;
        if (jr.contains("sampleCount") && jr["sampleCount"].is_number_integer())
        {
            const int sc = jr["sampleCount"].get<int>();
            if (sc > 0)
                sampleCount = (uint32_t)sc;
        }

        Rendering::TextureUsage usage =
            Rendering::TextureUsage::RenderTarget | Rendering::TextureUsage::ShaderResource;
        if (jr.contains("usage") && jr["usage"].is_array())
        {
            usage = Rendering::TextureUsage::None;
            for (const auto& u : jr["usage"])
            {
                if (!u.is_string())
                    continue;
                const std::string us = u.get<std::string>();
                if (auto f = TextureUsageTable().Lookup(us))
                    usage = usage | *f;
                else
                    WarnUnknownEnumOnce("TextureUsage", us, TextureUsageTable().ValidNames());
            }
        }
        // Color targets are CopyTexture sources for editor snapshots (bookmark
        // preview, last-presented). WebGPU requires COPY_SRC at creation.
        if ((usage & Rendering::TextureUsage::RenderTarget) != Rendering::TextureUsage::None)
            usage = usage | Rendering::TextureUsage::TransferSrc;

        float sx = 1.0f, sy = 1.0f;
        uint32_t absW = 0, absH = 0, absD = 1;
        uint32_t mipLevels = 1, arrayLayers = 1;
        bool useAbs = false;
        auto readPositiveU32 = [](const nlohmann::json& o, const char* key, uint32_t& out) -> bool
        {
            if (!o.contains(key) || !o[key].is_number_integer())
                return false;
            out = (uint32_t)std::max<int>(1, o[key].get<int>());
            return true;
        };
        readPositiveU32(jr, "mipLevels", mipLevels);
        readPositiveU32(jr, "mips", mipLevels);
        readPositiveU32(jr, "arrayLayers", arrayLayers);
        readPositiveU32(jr, "layers", arrayLayers);
        if (jr.contains("extent") && jr["extent"].is_object())
        {
            const auto& ex = jr["extent"];
            if (ex.contains("width") && ex.contains("height") && ex["width"].is_number_integer() &&
                ex["height"].is_number_integer())
            {
                absW = (uint32_t)std::max<int>(1, ex["width"].get<int>());
                absH = (uint32_t)std::max<int>(1, ex["height"].get<int>());
                useAbs = true;
            }
            readPositiveU32(ex, "depth", absD);
            readPositiveU32(ex, "mipLevels", mipLevels);
            readPositiveU32(ex, "mips", mipLevels);
            readPositiveU32(ex, "arrayLayers", arrayLayers);
            readPositiveU32(ex, "layers", arrayLayers);
            if (!useAbs && ex.contains("scale") && ex["scale"].is_array() && ex["scale"].size() >= 2)
            {
                if (ex["scale"][0].is_number())
                    sx = ex["scale"][0].get<float>();
                if (ex["scale"][1].is_number())
                    sy = ex["scale"][1].get<float>();
            }
            // Relative-extent basis: "render" (default, the internal raster extent), "output"
            // (the display extent) or "resolve" (the view's colour where the resource is first
            // used: internal before the crossing, display after it). All equal at scale 1.0.
            std::string basis;
            if (JsonTryGetString(ex, "basis", basis))
            {
                basis = ToLowerAscii(basis);
                if (basis == "output")
                    Basis = ExtentBasis::Output;
                else if (basis == "resolve")
                    Basis = ExtentBasis::Resolve;
            }
        }
        AbsoluteExtent = useAbs;
        ScaleX = sx;
        ScaleY = sy;
        Texture.width = absW;
        Texture.height = absH;
        Texture.depth = absD;
        Texture.mipLevels = mipLevels;
        Texture.arrayLayers = absD > 1 ? 1 : arrayLayers;
        Texture.format = static_cast<uint32_t>(fmt);
        Texture.usage = static_cast<uint32_t>(usage);
        Texture.sampleCount = absD > 1 ? 1u : sampleCount;
    }
};

struct RenderPipelineInstance::StageViewStateCache
{
    struct Entry
    {
        const Rendering::ViewDesc* View = nullptr;
        size_t TargetIndex = 0;
        Rendering::RenderGraph::RGTexture ViewColor{};
        Rendering::RenderGraph::RGTexture ViewDepth{};
        Rendering::RenderGraph::RGTexture ViewResolve{};
        Rendering::RenderGraph::RGTexture ViewBloomSampleDelta{};
        Rendering::RenderGraph::RGTexture ViewDepthResolved{};
        Rendering::RenderGraph::RGTexture ViewOccluderDepthResolved{};
        Rendering::RenderGraph::RGTexture ViewOutputColor{};
        Rendering::RenderGraph::RGTexture ViewOutputDepth{};
        bool ResolveFromPipeline = false;
        uint32_t RenderWidth = 0;
        uint32_t RenderHeight = 0;
        uint32_t OutputWidth = 0;
        uint32_t OutputHeight = 0;
        bool PixelPerfectCrossing = false;
        uint64_t TableGen = 0;
        bool CompositeOnly = false;
        Engine::Renderer::PostProcessSettings PostProcess{};
    };
    std::vector<Entry> Entries;
};

RenderPipelineInstance::RenderPipelineInstance(Engine::Renderer::RenderServices& rs,
                                               const RenderPipelineNodeRegistry& registry)
    : m_Rs(rs), m_Registry(registry),
      m_StageViewStates(std::make_unique<StageViewStateCache>()),
      m_ViewReleased(rs.Views().RegisterViewReleased([this](Rendering::ViewId viewId) { ReleaseView(viewId); }))
{
}

RenderPipelineInstance::~RenderPipelineInstance() = default;

void RenderPipelineInstance::SetBlueprint(RenderPipelineBlueprint blueprint)
{
    m_Blueprint = std::move(blueprint);
    m_BlueprintDirty = true;
    m_BufferDescriptions.clear();
    m_TexturePoolNames.Clear();
    m_ViewNames.Clear();
    m_ResourceDescriptions.clear();
    m_ResourceDescriptions.reserve(m_Blueprint.resources.size());
    for (const auto& resource : m_Blueprint.resources)
    {
        // Resource names identify descriptions only within this blueprint.
        // Preserve first-entry lookup behavior for a manually supplied duplicate.
        if (!m_ResourceDescriptions.contains(resource.name))
            m_ResourceDescriptions.emplace(resource.name,
                std::make_unique<ResourceDescription>(resource));
    }
}

// ── RenderGraph declaration path ────────────────────────────────────────────────────

void RenderPipelineInstance::EnsureNodeInstances()
{
    // The Declare-path arm of the m_BlueprintDirty rebuild. Mirrors the
    // EnsureBuilt branch minus everything old-graph-coupled: no Disable(rg)
    // (this instance owns no old-graph passes), no resource-cache clears
    // (the blackboard is rebuilt every frame anyway).
    m_Outputs.Clear();
    for (const auto& o : m_Blueprint.outputs)
        m_Outputs.InsertOrAssign(o.name, o.resourceRef);

    // Parallel-preload all distinct shader packages referenced by enabled passes into
    // ShaderPackageIO's cache before serial node initialization runs.
    if (const IDevice* device = m_Rs.GetDevice())
    {
        std::vector<std::string> packagesToPreload;
        FlatSet<std::string> seenPackages;
        for (const auto& nb : m_Blueprint.passes)
        {
            if (!nb.enabled || nb.passJson.find("\"shaderPkg\"") == std::string::npos)
                continue;
            const nlohmann::json parsed = nlohmann::json::parse(nb.passJson, nullptr, false);
            if (!parsed.is_object())
                continue;
            std::string pkg;
            if (JsonTryGetString(parsed, "shaderPkg", pkg) && !pkg.empty() && seenPackages.Insert(pkg))
                packagesToPreload.push_back(std::move(pkg));
            if (const auto fallbacks = parsed.find("shaderPkgFallbacks");
                fallbacks != parsed.end() && fallbacks->is_array())
            {
                for (const auto& entry : *fallbacks)
                {
                    if (entry.is_string())
                    {
                        std::string fallback = entry.get<std::string>();
                        if (!fallback.empty() && seenPackages.Insert(fallback))
                            packagesToPreload.push_back(std::move(fallback));
                    }
                }
            }
        }
        if (!packagesToPreload.empty())
        {
            const Rendering::ShaderSourceKind sourceKind = device->PreferredShaderSource();
            JobSystem::WorkStealingThreadPool* pool =
                packagesToPreload.size() > 1 ? GameEngine::EngineCore::GetInstance().FindJobSystem() : nullptr;
            JobSystem::ParallelFor(pool, packagesToPreload.size(), [&](size_t index) {
                (void)Rendering::LoadShaderPkgShared(packagesToPreload[index], sourceKind, nullptr);
            });
        }
    }

    m_Nodes.Clear();
    m_NodePtrs.clear();
    m_NodePtrs.reserve(m_Blueprint.passes.size());
    for (const auto& nb : m_Blueprint.passes)
    {
        const auto* typeInfo = m_Registry.Find(nb.type);
        if (!typeInfo || !typeInfo->factory)
        {
            Logger::Log::Error(
                "RenderPipeline: unknown pass type '{}' for node '{}' (pass will be skipped)",
                nb.type, nb.id);
            m_NodePtrs.push_back(nullptr);
            continue;
        }
        auto node = typeInfo->factory();
        if (!node)
        {
            m_NodePtrs.push_back(nullptr);
            continue;
        }
        std::string err;
        if (!node->Initialize(nb.id, nb.passJson, &err))
        {
            Logger::Log::Error("RenderPipeline: node '{}' (type '{}') failed to initialize: {}",
                               nb.id, nb.type, err);
            m_NodePtrs.push_back(nullptr);
            continue;
        }
        IRenderPipelineNode* raw = node.get();
        if (!m_Nodes.Contains(nb.id))
            m_Nodes.InsertOrAssign(nb.id, std::move(node));
        else
            raw = m_Nodes.Find(nb.id)->get();
        m_NodePtrs.push_back(raw);
    }
    for (const auto& nb : m_Blueprint.passes)
    {
        if (!nb.enabled)
            continue;
        if (!m_Nodes.Contains(nb.id))
        {
            Logger::Log::Warning(
                "RenderPipeline: enabled pass '{}' (type '{}') has no node instance; it will "
                "not schedule any work",
                nb.id, nb.type);
        }
    }

    m_WorldRenderPassKeywords.reset();
    bool heightFogParamsWritten = false;
    bool depthPrepassSeen = false;
    for (const auto& nb : m_Blueprint.passes)
    {
        if (!nb.enabled || !m_Nodes.Contains(nb.id))
            continue;
        if (nb.type == "WorldRender")
        {
            m_WorldRenderPassKeywords = Nodes::ParseWorldPassKeywords(nb.passJson);
            m_HeightFogParamsBeforeWorldRender = heightFogParamsWritten;
            m_DepthPrepassBeforeWorldRender = depthPrepassSeen;
            break;
        }
        depthPrepassSeen = depthPrepassSeen || nb.type == "DepthPrepass";
        ForEachWrite(ResourceFieldsForType(m_Registry, nb.type), nlohmann::json::parse(nb.passJson, nullptr, false),
                     [&heightFogParamsWritten](const std::string& name)
                     { heightFogParamsWritten = heightFogParamsWritten || name == Names::Res::HeightFogParams; });
    }

    m_SplitNodes = FindRenderScaleSplitNodes();
    m_HasPixelPerfectCrossing = false;
    m_HasTransmissivePass = false;
    m_HasSortedTransparentPass = false;
    for (const auto& [id, node] : m_Nodes)
    {
        if (!node)
            continue;
        const char* typeName = node->GetTypeName();
        if (std::strcmp(typeName, "PixelPerfectUpscale") == 0)
            m_HasPixelPerfectCrossing = true;
        else if (std::strcmp(typeName, "TransmissiveRender") == 0)
            m_HasTransmissivePass = true;
        else if (std::strcmp(typeName, "SortedTransparent") == 0)
            m_HasSortedTransparentPass = true;
    }

    m_PixelationNodeIndex = static_cast<uint32_t>(m_Blueprint.passes.size());
    m_LastColourPassNode = UINT32_MAX;
    m_SceneDepthResolve = nullptr;
    for (uint32_t nodeIdx = 0; nodeIdx < static_cast<uint32_t>(m_Blueprint.passes.size()); ++nodeIdx)
    {
        const auto& nb = m_Blueprint.passes[nodeIdx];
        if (!nb.enabled)
            continue;
        if (m_PixelationNodeIndex == static_cast<uint32_t>(m_Blueprint.passes.size()) &&
            nb.type == "DepthPixelation")
            m_PixelationNodeIndex = nodeIdx;
        IRenderPipelineNode* node = nodeIdx < m_NodePtrs.size() ? m_NodePtrs[nodeIdx] : nullptr;
        if (!nb.perView || !node)
            continue;
        const char* type = node->GetTypeName();
        if (std::strcmp(type, "WorldRender") == 0 || std::strcmp(type, "ScatterB") == 0)
            m_LastColourPassNode = nodeIdx;
        else if (!m_SceneDepthResolve && m_LastColourPassNode == UINT32_MAX &&
                 std::strcmp(type, "DepthResolve") == 0 &&
                 static_cast<Nodes::DepthResolveNode*>(node)->PublishesSceneDepth())
            m_SceneDepthResolve = static_cast<Nodes::DepthResolveNode*>(node);
    }

    m_PassNames.Clear(); // names rebuilt lazily by DeclarePassName
    m_RequestedPassSets.Clear(); // the new nodes ask for their pipelines again
    m_BlueprintDirty = false;
}

Rendering::RenderGraph::RGTexture RenderPipelineInstance::TableTexture(Rendering::ViewId viewId,
                                                               std::string_view name) const
{
    if (auto it = m_FrameResources.Textures.find({viewId, name});
        it != m_FrameResources.Textures.end())
        return it->second;
    if (viewId != 0)
    {
        if (auto it = m_FrameResources.Textures.find({0, name});
            it != m_FrameResources.Textures.end())
            return it->second;
    }
    return {};
}

Rendering::RenderGraph::RGBuffer RenderPipelineInstance::FindPreExposureSource(
    uint32_t textureResourceId) const
{
    const auto it = m_FrameResources.PreExposedTextures.find(textureResourceId);
    if (it == m_FrameResources.PreExposedTextures.end())
        return {};
    return TableBuffer(it->second, Names::Res::ExposureHistory).Graph;
}

PipelineBufferBindingRG RenderPipelineInstance::TableBuffer(Rendering::ViewId viewId,
                                                            std::string_view name) const
{
    if (auto it = m_FrameResources.Buffers.find({viewId, name});
        it != m_FrameResources.Buffers.end())
        return it->second;
    if (viewId != 0)
    {
        if (auto it = m_FrameResources.Buffers.find({0, name});
            it != m_FrameResources.Buffers.end())
            return it->second;
    }
    return {};
}

const std::string& RenderPipelineInstance::DeclarePassName(uint32_t nodeIdx,
                                                           Rendering::ViewId viewId,
                                                           const char* suffix)
{
    const std::string_view suffixText = suffix ? suffix : "";
    const std::string& name = m_PassNames.GetOrBuild(
        viewId, {nodeIdx, HashStringId(suffixText)}, [this, nodeIdx, viewId, suffixText](std::string& built)
        { BuildPipelinePassName(built, m_Blueprint.pipelineName, m_Blueprint.passes[nodeIdx].id, viewId, suffixText); });
    assert(name.ends_with(suffixText) && "two suffixes of one node have one StringId, so they share a pass name");
    return name;
}

void RenderPipelineInstance::TickDynamicResolution(Rendering::RenderGraph::RGFrame& frame,
                                                   float deltaTimeSeconds)
{
    if (m_Rs.GetDynamicResolutionMode() != DynamicResolutionMode::Dynamic)
        return;

    // DRS needs GPU-busy time, and the render graph's per-pass timestamps are
    // the only such measurement the engine has: the device's frameGpuPeriodMs
    // is a wall-clock PERIOD between frame ends, so it folds in vsync waits and
    // frame-limiter sleep and would have the controller chase idle time.
    // Dynamic mode therefore owns the profiler arm for as long as it is active.
    if (!frame.ProfilingEnabled())
    {
        frame.SetProfilingEnabled(true);
        if (!m_WarnedDrsArmedProfiler)
        {
            m_WarnedDrsArmedProfiler = true;
            Logger::Log::Info("RenderPipeline: dynamic resolution armed the render-graph GPU "
                              "profiler (per-pass timestamps) — it stays armed while DRS is on");
        }
    }

    // Stats arrive FramesInFlight frames late. A partial resolve (query-pool cap, a slot whose fence
    // has not returned) or a frame already taken (an empty slot keeps the last stats) is "no sample",
    // and the controller holds.
    const auto stats = frame.LastResolveStats();
    DynamicResolutionSample sample{};
    if (stats.ResolvedPasses > 0 && stats.InvalidQueryIndices == 0 && stats.ReadFailures == 0 &&
        stats.NonMonotonic == 0 && m_DrsSampledFrame != stats.Frame)
    {
        m_DrsSampledFrame = stats.Frame;
        // Σ of the frame's distinct GPU measurements — an upper bound on GPU
        // busy time, and on backends that can only time whole command encoders
        // (TimestampSemantics::EncoderSpan) a loose one, because those spans
        // overlap each other. It is not the scalable portion either; the
        // controller's ratio law is damped precisely so that an unmeasured
        // fixed-cost component makes it under-correct (converge slowly) rather
        // than overshoot. Splitting the sum is a follow-up; see
        // temporal-upscaling-design.html §8d.
        sample.GpuMs = static_cast<float>(stats.DistinctSpanGpuMs);
        sample.Valid = true;
    }
    // Applied, not requested (see m_DrsLastAppliedScale). The value is from the
    // previous Declare while the cost sample is a few frames older still, but
    // the controller only records a response observation after a position has
    // been held for its settle time — several times the measurement latency —
    // so both refer to the same steady extent by construction.
    sample.AppliedScale = m_DrsLastAppliedScale;
    sample.ScaleIsConnected = m_DrsAnyViewEligible;
    // Keyed on the spine's app-frame epoch, NOT frame.FrameIndex(): every
    // window's spine declares on the main RenderServices with its own
    // per-window RGFrame counter, and those counters neither collide nor stay
    // aligned — the epoch is the only app-frame-global key, so N windows
    // collapse to one controller tick (the first declarer of the epoch wins).
    m_Rs.UpdateDynamicResolution(sample, deltaTimeSeconds, m_Rs.Spine().WorldFrameEpoch());
}

void RenderPipelineInstance::Declare(Rendering::RenderGraph::RGFrame& frame,
                                     std::span<const ViewTargetsRG> targets,
                                     std::span<const Rendering::ViewDesc> views,
                                     float deltaTimeSeconds, const ViewStagesRG& stages)
{
    const auto declareBegin = m_CollectDeclareTimes ? std::chrono::steady_clock::now()
                                                    : std::chrono::steady_clock::time_point{};
    m_DeclaredViewDescs.assign(views.begin(), views.end());
    views = m_DeclaredViewDescs;

    const uint64_t rebuildGeneration = frame.Device() ? frame.Device()->GetDeviceRebuildGeneration() : 0;
    if (rebuildGeneration != m_DeviceRebuildGeneration)
    {
        m_DeviceRebuildGeneration = rebuildGeneration;
        m_BlueprintDirty = true;
    }
    if (m_BlueprintDirty)
        EnsureNodeInstances();

    m_FrameResources.BeginFrame(frame);
    m_DeferredDeclares.clear(); // stale late declares die with their epoch
    m_DeclaredViews.clear();
    m_DeclaredPassSets.assign(targets.size(), 0u);

    TickDynamicResolution(frame, deltaTimeSeconds);
    m_DrsAnyViewEligible = false; // recomputed by the per-view pre-pass below

    auto findView = [&](Rendering::ViewId id) -> const Rendering::ViewDesc*
    {
        for (const auto& v : views)
            if (v.id == id)
                return &v;
        return nullptr;
    };

    const RenderScaleSplitNodes& splitNodes = m_SplitNodes;

    // Same rule for the pixel-perfect crossing: without the node there is
    // nowhere to zoom inside the graph, so its output stays at caller extent.
    // The Game View retains its terminal nearest-upscale fallback in this case.
    const bool hasPixelPerfectCrossing = m_HasPixelPerfectCrossing;
    // Pixelated parent views only compose their band renders. No parent
    // scene raster, depth prepass, or pre-composite post effects are needed.
    const uint32_t pixelationNode = m_PixelationNodeIndex;
    std::unordered_set<Rendering::ViewId> compositeOnlyViews;
    if (pixelationNode < m_Blueprint.passes.size())
        for (const auto& vt : targets)
        {
            const auto* v = findView(vt.View);
            if (!v || !m_Rs.FindDepthPixelationViews(v->id)) continue;
            const auto& pp = m_Rs.GetEffectivePostProcessSettings(v->id, v->worldId);
            if (pp.DepthPixelationIntensity > 0 || pp.DepthPixelationDebugRanges != 0)
                compositeOnlyViews.insert(v->id);
        }

    // Per-view pre-pass: seed the View.* blackboard slots from the caller's
    // VALUES and apply the MSAA-off color collapse (when the color target is
    // single-sample the scene must render straight into the pipeline's
    // FX-sampled resolve target — there is no MSAA color to resolve). Descs
    // are read fresh from the frame, so the old in-place-MSAA-change
    // detection has nothing to detect.
    for (const auto& vt : targets)
    {
        const Rendering::ViewDesc* v = findView(vt.View);
        if (!v || !v->RenderedByPipeline())
            continue;
        if (v->worldPaused)
        {
            DeclarePausedView(frame, *v, vt);
            continue;
        }
        m_DeclaredViews.push_back(v->id);

        ViewRasterExtent extent = FindViewRasterExtent(frame, *v, vt, splitNodes);
        // The pass signature starts from the formats and sample counts of the view's targets; the node
        // loop adds the passes.
        m_DeclaredPassSets[static_cast<size_t>(&vt - targets.data())] = ViewTargetsSignature(frame, vt);
        const uint32_t samples = extent.Samples;
        uint32_t width = extent.Width;
        uint32_t height = extent.Height;
        const Engine::Renderer::PixelPerfectViewState pixelPerfect =
            m_Rs.Views().GetViewPixelPerfect(v->id);
        const bool pixelPerfectWanted =
            hasPixelPerfectCrossing && pixelPerfect.Active && pixelPerfect.DisplayWidth > 0 &&
            pixelPerfect.DisplayHeight > 0 && width > 0 && height > 0 &&
            (pixelPerfect.DisplayWidth != width || pixelPerfect.DisplayHeight != height);
        // The display-extent colour the crossing writes and FinalColor ends up
        // on. The caller cannot supply it — its targets ARE the padded
        // reference RT — so the pipeline owns it, in the caller's colour format
        // at one sample (the crossing's source is the post-resolve HDR chain,
        // so an MSAA view crosses just the same). Pool-persistent because the
        // host samples the physical. An import failure declines the crossing
        // wholesale rather than half-applying the extent.
        Rendering::RenderGraph::RGTexture pixelPerfectOutColor{};
        if (pixelPerfectWanted)
        {
            Rendering::TextureDesc od{};
            od.width = pixelPerfect.DisplayWidth;
            od.height = pixelPerfect.DisplayHeight;
            od.depth = 1;
            od.mipLevels = 1;
            od.arrayLayers = 1;
            od.sampleCount = 1;
            od.format = vt.Color.IsValid()
                            ? frame.Graph().ResourceDesc(vt.Color.Id).Format
                            : static_cast<uint32_t>(Rendering::TextureFormat::R16G16B16A16_FLOAT);
            od.usage = static_cast<uint32_t>(Rendering::TextureUsage::RenderTarget) |
                       static_cast<uint32_t>(Rendering::TextureUsage::ShaderResource);
            const std::string name = "Pipeline." + m_Blueprint.pipelineName + ".View" +
                                     std::to_string(static_cast<uint32_t>(v->id)) +
                                     ".PixelPerfectOutput";
            od.debugName = name.c_str();
            pixelPerfectOutColor = frame.ImportPersistentTexture(name.c_str(), od);
        }
        const bool pixelPerfectCrossing = pixelPerfectOutColor.IsValid();
        if (pixelPerfectCrossing)
        {
            extent.SplitEligible = false;
            extent.SplitWidth = width;
            extent.SplitHeight = height;
        }
        const uint32_t outputWidth = pixelPerfectCrossing ? pixelPerfect.DisplayWidth : width;
        const uint32_t outputHeight = pixelPerfectCrossing ? pixelPerfect.DisplayHeight : height;
        if (compositeOnlyViews.contains(v->id))
        {
            m_FrameResources.Textures[{v->id, Names::View::Color}] = vt.Color;
            m_FrameResources.Textures[{v->id, Names::View::Depth}] = vt.Depth;
            m_FrameResources.Textures[{v->id, Names::View::Resolve}] = vt.Resolve.IsValid() ? vt.Resolve : vt.Color;
            m_FrameResources.Textures[{v->id, Names::View::DepthResolved}] = vt.Depth;
            auto& info = m_FrameResources.Views[v->id];
            info.RenderWidth = info.OutputWidth = width;
            info.RenderHeight = info.OutputHeight = height;
            continue;
        }

        Rendering::RenderGraph::RGTexture splitInternalDepth{};
        Rendering::RenderGraph::RGTexture splitInternalColor{};
        const bool multisampled = samples > 1;
        m_DrsAnyViewEligible = m_DrsAnyViewEligible || extent.SplitEligible;
        // Say once, with the missing part, why a multisampled view ignores its render scale.
        if (extent.MsaaBlocker && extent.CrossingAvailable && !m_WarnedRenderScaleUnderMsaa &&
            std::abs(extent.Scale - 1.0f) > kRenderScaleNativeEpsilon)
        {
            m_WarnedRenderScaleUnderMsaa = true;
            Logger::Log::Warning(
                "RenderPipeline: view {} asks for render scale {:.2f} with {}x MSAA, but {}, so it draws at "
                "full resolution. Give the view a single-sample resolve target and the pipeline an "
                "enabled DepthResolve node.",
                static_cast<uint32_t>(v->id), extent.Scale, samples, extent.MsaaBlocker);
        }
        if (extent.SplitWidth != width || extent.SplitHeight != height)
        {
            // The RG desc carries no usage: the caller's depth is DepthStencil|ShaderResource
            // everywhere the pipeline runs, and a multisampled color is resolved by a shader.
            splitInternalDepth = ImportRenderScaleSplitTarget(
                frame, KeptViewName(v->id, "Pipeline.RenderScaleSplit.View", ".Depth"),
                frame.Graph().ResourceDesc(vt.Depth.Id),
                static_cast<uint32_t>(Rendering::TextureUsage::DepthStencil) |
                    static_cast<uint32_t>(Rendering::TextureUsage::ShaderResource),
                samples, extent.SplitWidth, extent.SplitHeight);
            if (multisampled && splitInternalDepth.IsValid())
                splitInternalColor = ImportRenderScaleSplitTarget(
                    frame, KeptViewName(v->id, "Pipeline.RenderScaleSplit.View", ".ColorMsaa"),
                    frame.Graph().ResourceDesc(vt.Color.Id),
                    static_cast<uint32_t>(Rendering::TextureUsage::RenderTarget) |
                        static_cast<uint32_t>(Rendering::TextureUsage::ShaderResource),
                    samples, extent.SplitWidth, extent.SplitHeight);
            // Import failure: no split this frame, at the native extent.
            if (multisampled && !splitInternalColor.IsValid())
                splitInternalDepth = {};
            if (splitInternalDepth.IsValid())
            {
                width = extent.SplitWidth;
                height = extent.SplitHeight;
            }
        }

        Rendering::RenderGraph::RGTexture resolveTarget{};
        bool bypassedResolveToDirectColor = false;
        if (vt.Color.IsValid() && vt.Resolve.IsValid() && vt.Color.Id == vt.Resolve.Id &&
            !multisampled && !splitInternalDepth.IsValid() && !DeclaresBloomSampleDelta(*v, samples) &&
            frame.Graph().ResourceDesc(vt.Color.Id).Format ==
                static_cast<uint32_t>(Rendering::TextureFormat::RGBA8_SRGB) &&
            !m_Blueprint.worldColorResolveTargetRef.empty())
        {
            m_FrameResources.Textures[{v->id, m_Blueprint.worldColorResolveTargetRef}] = vt.Color;
            resolveTarget = vt.Color;
            bypassedResolveToDirectColor = true;
        }
        if (!bypassedResolveToDirectColor && !m_Blueprint.worldColorResolveTargetRef.empty())
        {
            // Through the blackboard resolver: the materializer creates the
            // pool-backed SceneColor on first request, sized to this view.
            ViewDeclare probe(frame, *v, m_Rs, "");
            probe.m_Instance = this;
            probe.RenderWidth = width;
            probe.RenderHeight = height;
            probe.OutputWidth = outputWidth;
            probe.OutputHeight = outputHeight;
            resolveTarget = probe.ResolveTexture(m_Blueprint.worldColorResolveTargetRef);
        }

        Rendering::RenderGraph::RGTexture color = splitInternalColor.IsValid() ? splitInternalColor : vt.Color;
        if (resolveTarget.IsValid() && vt.Color.IsValid() && resolveTarget.Id != vt.Color.Id &&
            !multisampled &&
            frame.Graph().ResourceDesc(resolveTarget.Id).SampleCount <= 1)
            color = resolveTarget; // MSAA-off collapse, pre-applied (a
                                   // multisampled resolve target is a blueprint
                                   // mis-spec — stay uncollapsed so the world
                                   // arm's own sample-count guard rejects it)
        const Rendering::RenderGraph::RGTexture resolve =
            resolveTarget.IsValid() ? resolveTarget
                                    : (vt.Resolve.IsValid() ? vt.Resolve : vt.Color);

        const bool splitActive = splitInternalDepth.IsValid();
        const Rendering::RenderGraph::RGTexture rasterDepth =
            splitActive ? splitInternalDepth : vt.Depth;
        m_FrameResources.Textures[{v->id, Names::View::Color}] = color;
        // The view's colour target is scene colour: the sky and the world write it at P.
        if (color.IsValid())
            m_FrameResources.PreExposedTextures[color.Id] = v->id;
        m_FrameResources.Textures[{v->id, Names::View::Depth}] = rasterDepth;
        m_FrameResources.Textures[{v->id, Names::View::Resolve}] = resolve;
        if (DeclaresBloomSampleDelta(*v, samples))
            DeclareBloomSampleDelta(frame, v->id, resolve);
        // Readers sample View.DepthResolved as one sample: a multisampled raster depth is left for a
        // DepthResolve node to publish its single-sample copy, and until one does, its readers skip.
        if (!rasterDepth.IsValid() || frame.Graph().ResourceDesc(rasterDepth.Id).SampleCount <= 1)
            m_FrameResources.Textures[{v->id, Names::View::DepthResolved}] = rasterDepth;
        if (splitActive)
        {
            // The caller's display-res targets, for the crossing node's upscale
            // point (output color republishes View.Resolve; output depth
            // receives the upsample the editor overlays depth-test against).
            // Their presence IS the "split is active" signal every crossing
            // node keys on. Under MSAA the output color is the caller's
            // single-sample resolve: the post chain writes it.
            m_FrameResources.Textures[{v->id, Names::View::OutputColor}] = multisampled ? vt.Resolve : vt.Color;
            m_FrameResources.Textures[{v->id, Names::View::OutputDepth}] = vt.Depth;
        }
        if (pixelPerfectCrossing)
            m_FrameResources.Textures[{v->id, Names::View::OutputColor}] = pixelPerfectOutColor;
        auto& info = m_FrameResources.Views[v->id];
        info.ResolveFromPipeline = resolveTarget.IsValid();
        info.RenderWidth = width;
        info.RenderHeight = height;
        info.OutputWidth = outputWidth;
        info.OutputHeight = outputHeight;
        info.PixelPerfectCrossing = pixelPerfectCrossing;

        // The scale the renderer ACTUALLY used, after the even-pixel snap and
        // the TAA-active gate. Dynamic resolution fits its response model
        // against this, never against the requested value: the requested scale
        // is not always the applied one, and a model fitted to a number the
        // renderer never used integrates error against a fiction.
        if (outputWidth > 0 && !pixelPerfectCrossing)
            m_DrsLastAppliedScale =
                static_cast<float>(width) / static_cast<float>(outputWidth);
    }

    PipelineDeclareContext declareContext{m_Rs, frame, views, deltaTimeSeconds};

    // Whether this pipeline draws transmissive glass in a dedicated pass, or drains sorted
    // transparents in a dedicated node (cached in EnsureNodeInstances).
    const bool hasTransmissivePass = m_HasTransmissivePass;
    const bool hasSortedTransparentPass = m_HasSortedTransparentPass;

    m_LastDeclareTimes.SetupMs = m_CollectDeclareTimes ? MillisecondsSince(declareBegin) : 0.0;
    m_LastDeclareTimes.NodeMs.assign(m_Blueprint.passes.size(), 0.0);

    // The last node of the opaque colour pass (the world pass and its phase-B recover), and the DepthResolve
    // declared before it that publishes View.DepthResolved (cached in EnsureNodeInstances).
    const uint32_t lastColourPassNode = m_LastColourPassNode;
    Nodes::DepthResolveNode* sceneDepthResolve = m_SceneDepthResolve;

    // Node loop: blueprint array order IS the declaration order IS the
    // ordering (per-cell hazard tracking derives the edges; phase is only the
    // tiebreak a node forwards to AddPass). No tags, no RunAfterTag, no
    // usedThisBuild bookkeeping. The loop runs once for each view stage.
    const std::span<const uint32_t> stageEnds = ValidStageEnds(stages.Ends, targets.size());
    const size_t stageCount = stageEnds.empty() ? 1u : stageEnds.size();
    if (stages.OnFrameDeclared)
        stages.OnFrameDeclared(frame);
    double lateMs = 0.0;
    using CachedViewDeclareState = StageViewStateCache::Entry;
    std::vector<CachedViewDeclareState>& stageViewStates = m_StageViewStates->Entries;
    for (size_t stage = 0; stage < stageCount; ++stage)
    {
        const size_t stageBegin = stage == 0 ? 0u : stageEnds[stage - 1];
        const size_t stageEnd = stageEnds.empty() ? targets.size() : stageEnds[stage];
        const std::span<const ViewTargetsRG> stageTargets = targets.subspan(stageBegin, stageEnd - stageBegin);
        stageViewStates.clear();
        stageViewStates.reserve(stageTargets.size());
        for (const auto& vt : stageTargets)
        {
            const Rendering::ViewDesc* v = findView(vt.View);
            if (!v || !v->RenderedByPipeline())
                continue;
            CachedViewDeclareState s{};
            s.View = v;
            s.TargetIndex = static_cast<size_t>(&vt - targets.data());
            s.CompositeOnly = compositeOnlyViews.contains(v->id);
            if (auto vi = m_FrameResources.Views.find(v->id); vi != m_FrameResources.Views.end())
            {
                s.ResolveFromPipeline = vi->second.ResolveFromPipeline;
                s.RenderWidth = vi->second.RenderWidth;
                s.RenderHeight = vi->second.RenderHeight;
                s.OutputWidth = vi->second.OutputWidth;
                s.OutputHeight = vi->second.OutputHeight;
                s.PixelPerfectCrossing = vi->second.PixelPerfectCrossing;
            }
            s.PostProcess = m_Rs.GetEffectivePostProcessSettings(v->id, v->worldId);
            s.PostProcess.ResolveDerivedForRenderHeight(s.RenderHeight);
            stageViewStates.push_back(std::move(s));
        }
        auto refreshViewTextures = [this](CachedViewDeclareState& s)
        {
            const Rendering::ViewId vid = s.View->id;
            s.ViewColor = TableTexture(vid, Names::View::Color);
            s.ViewDepth = TableTexture(vid, Names::View::Depth);
            s.ViewResolve = TableTexture(vid, Names::View::Resolve);
            s.ViewBloomSampleDelta = TableTexture(vid, Names::View::BloomSampleDelta);
            s.ViewDepthResolved = TableTexture(vid, Names::View::DepthResolved);
            s.ViewOccluderDepthResolved = TableTexture(vid, Names::View::OccluderDepthResolved);
            if (!s.ViewOccluderDepthResolved.IsValid())
                s.ViewOccluderDepthResolved = s.ViewDepthResolved;
            s.ViewOutputColor = TableTexture(vid, Names::View::OutputColor);
            s.ViewOutputDepth = TableTexture(vid, Names::View::OutputDepth);
            s.TableGen = m_TextureTableGen;
        };
        for (CachedViewDeclareState& s : stageViewStates)
            refreshViewTextures(s);

        for (uint32_t nodeIdx = 0; nodeIdx < static_cast<uint32_t>(m_Blueprint.passes.size());
             ++nodeIdx)
        {
            const auto& nb = m_Blueprint.passes[nodeIdx];
            if (!nb.enabled)
                continue;
            IRenderPipelineNode* node = nodeIdx < m_NodePtrs.size() ? m_NodePtrs[nodeIdx] : nullptr;
            if (!node)
                continue;

            const auto nodeBegin = m_CollectDeclareTimes ? std::chrono::steady_clock::now()
                                                         : std::chrono::steady_clock::time_point{};
            if (stage == 0)
                node->Declare(*this, declareContext);

            if (!nb.perView)
            {
                if (m_CollectDeclareTimes)
                    m_LastDeclareTimes.NodeMs[nodeIdx] += MillisecondsSince(nodeBegin);
                continue;
            }
            for (CachedViewDeclareState& s : stageViewStates)
            {
                const Rendering::ViewDesc* v = s.View;
                if (v->worldPaused && !node->DeclaresForPausedView())
                    continue;
                if (s.CompositeOnly && nodeIdx < pixelationNode)
                    continue;
                if (s.TableGen != m_TextureTableGen)
                    refreshViewTextures(s);
                ViewDeclare d(frame, *v, m_Rs, nb.id.c_str());
                d.m_Instance = this;
                d.m_NodeIdx = nodeIdx;
                d.PipelineHasTransmissivePass = hasTransmissivePass;
                d.PipelineHasSortedTransparentPass = hasSortedTransparentPass;
                d.ViewColor = s.ViewColor;
                d.ViewDepth = s.ViewDepth;
                d.ViewResolve = s.ViewResolve;
                d.ViewBloomSampleDelta = s.ViewBloomSampleDelta;
                d.ViewDepthResolved = s.ViewDepthResolved;
                d.ViewOccluderDepthResolved = s.ViewOccluderDepthResolved;
                d.ViewOutputColor = s.ViewOutputColor;
                d.ViewOutputDepth = s.ViewOutputDepth;
                d.ResolveFromPipeline = s.ResolveFromPipeline;
                d.RenderWidth = s.RenderWidth;
                d.RenderHeight = s.RenderHeight;
                d.OutputWidth = s.OutputWidth;
                d.OutputHeight = s.OutputHeight;
                d.PixelPerfectCrossing = s.PixelPerfectCrossing;
                d.CachedPostProcess = &s.PostProcess;
                if (node->IsViewColorPostEffect())
                {
                    const Rendering::RenderGraph::RGTexture savedViewColor = d.ViewColor;
                    if (const std::string_view colorKey = node->ViewColorInputKey(); !colorKey.empty())
                    {
                        if (const Rendering::RenderGraph::RGTexture liveColor = d.ResolveTexture(colorKey);
                            liveColor.IsValid())
                        {
                            d.ViewColor = liveColor;
                        }
                    }
                    for (const auto& [owner, callback] : m_BeforePostProcessCallbacks)
                    {
                        (void)owner;
                        if (callback)
                            callback(d);
                    }
                    d.ViewColor = savedViewColor;
                }
                const size_t passesBefore = frame.Graph().PassCount();
                node->DeclareForView(d);
                if (nodeIdx == lastColourPassNode && sceneDepthResolve)
                    sceneDepthResolve->RetakeAfterColourPass(d);
                const size_t passesAdded = frame.Graph().PassCount() - passesBefore;
                if (passesAdded != 0 && !v->worldPaused)
                {
                    uint64_t& passSet = m_DeclaredPassSets[s.TargetIndex];
                    passSet = Hashing::Fnv1a64Value(Hashing::Fnv1a64Value(passSet, nodeIdx), static_cast<uint64_t>(passesAdded));
                }
            }
            if (m_CollectDeclareTimes)
                m_LastDeclareTimes.NodeMs[nodeIdx] += MillisecondsSince(nodeBegin);
        }
        stageViewStates.clear();

        // Late declares run once the stage's views have their final outputs. Index-based: a deferred
        // declare can defer again, so the vector grows during the drain.
        const auto lateBegin = m_CollectDeclareTimes ? std::chrono::steady_clock::now()
                                                     : std::chrono::steady_clock::time_point{};
        for (size_t i = 0; i < m_DeferredDeclares.size(); ++i)
            m_DeferredDeclares[i](frame, *this);
        // A hidden view has declared its whole world chain; only now its outputs name the cleared target.
        for (const ViewTargetsRG& viewTargets : stageTargets)
        {
            const Rendering::ViewDesc* view = findView(viewTargets.View);
            if (view && view->RenderedByPipeline() && view->worldHidden && !view->worldPaused)
                DeclareHiddenView(frame, *view);
        }
        m_DeferredDeclares.clear();
        if (m_CollectDeclareTimes)
            lateMs += MillisecondsSince(lateBegin);
        if (stages.OnStageDeclared)
            stages.OnStageDeclared(frame, static_cast<uint32_t>(stage));
    }
    RequestPipelinesOfNewPassSets(frame, targets, views);
    m_LastDeclareTimes.LateMs = lateMs;
}

void RenderPipelineInstance::ReleaseView(Rendering::ViewId viewId)
{
    std::erase_if(m_BufferDescriptions, [viewId](const auto& entry) { return entry.first.ViewId == viewId; });
    m_TexturePoolNames.EraseView(viewId);
    m_ViewNames.EraseView(viewId);
    m_PassNames.EraseView(viewId);
    m_BufferCopies.EraseIf([viewId](const std::string&, const BufferCopiesState& state) { return state.ViewId == viewId; });
}

const std::string& RenderPipelineInstance::KeptViewName(Rendering::ViewId viewId, std::string_view prefix,
                                                        std::string_view suffix)
{
    return m_ViewNames.GetOrBuild(viewId, {HashStringId(prefix), HashStringId(suffix)},
                                  [viewId, prefix, suffix](std::string& name)
                                  {
                                      name = prefix;
                                      name += std::to_string(static_cast<uint32_t>(viewId));
                                      name += suffix;
                                  });
}

const RenderPipelineInstance::ResourceDescription*
RenderPipelineInstance::FindResourceDescription(std::string_view name) const
{
    const auto found = m_ResourceDescriptions.find(name);
    return found == m_ResourceDescriptions.end() ? nullptr : found->second.get();
}

bool RenderPipelineInstance::DeclaresBloomSampleDelta(const Rendering::ViewDesc& view, uint32_t samples) const
{
    return samples > 1 && m_Rs.GetEffectivePostProcessSettings(view.id, view.worldId).IsBloomActive();
}

void RenderPipelineInstance::DeclareBloomSampleDelta(Rendering::RenderGraph::RGFrame& frame, Rendering::ViewId viewId,
                                                     Rendering::RenderGraph::RGTexture resolve)
{
    if (!resolve.IsValid())
        return;
    const Rendering::RenderGraph::RGResourceDesc& resolveDesc = frame.Graph().ResourceDesc(resolve.Id);
    if (resolveDesc.SampleCount != 1)
        return;
    Rendering::TextureDesc td{};
    td.width = resolveDesc.Width;
    td.height = resolveDesc.Height;
    td.depth = 1;
    td.mipLevels = 1;
    td.arrayLayers = 1;
    td.sampleCount = 1;
    // The scene color's format: the delta is signed and has the HDR range of the samples.
    td.format = resolveDesc.Format;
    td.usage = static_cast<uint32_t>(Rendering::TextureUsage::RenderTarget) |
               static_cast<uint32_t>(Rendering::TextureUsage::ShaderResource);
    const std::string name = "Pipeline.View" + std::to_string(static_cast<uint32_t>(viewId)) + ".BloomSampleDelta";
    td.debugName = name.c_str();
    // Pool-persistent: a FullscreenShader input binds its physical at declaration, before a transient exists.
    const Rendering::RenderGraph::RGTexture delta = frame.ImportPersistentTexture(name.c_str(), td);
    if (!delta.IsValid())
        return;
    m_FrameResources.Textures[{viewId, Names::View::BloomSampleDelta}] = delta;
    ++m_TextureTableGen;
    m_FrameResources.PreExposedTextures[delta.Id] = viewId;
}

Rendering::RenderGraph::RGTexture RenderPipelineInstance::MaterializeTexture(
    Rendering::RenderGraph::RGFrame& frame, Rendering::ViewId viewId, std::string_view name,
    uint32_t renderW, uint32_t renderH, uint32_t outputW, uint32_t outputH, std::string_view producer)
{
    const auto* resource = FindResourceDescription(name);
    if (!resource || resource->Type != ResourceDescription::Kind::Texture ||
        (!resource->VersionProducer.empty() && resource->VersionProducer != producer))
        return {};
    const bool perView = resource->PerView;
    const Rendering::ViewId scopeView = perView ? viewId : 0;

    // First-import-wins: never two descriptions for one pool name in a frame.
    if (auto it = m_FrameResources.Textures.find({scopeView, name});
        it != m_FrameResources.Textures.end())
        return it->second;

    if (resource->Basis == ResourceDescription::ExtentBasis::Output && outputW > 0 && outputH > 0)
    {
        renderW = outputW;
        renderH = outputH;
    }
    else if (resource->Basis == ResourceDescription::ExtentBasis::Resolve)
    {
        // Before the view's table holds View.Resolve (the pre-pass probe), the render extent stands.
        if (const Rendering::RenderGraph::RGTexture resolve = TableTexture(viewId, Names::View::Resolve);
            resolve.IsValid())
        {
            const auto& desc = frame.Graph().ResourceDesc(resolve.Id);
            renderW = desc.Width;
            renderH = desc.Height;
        }
    }
    if (!resource->AbsoluteExtent && (renderW == 0 || renderH == 0))
        return {}; // relative extent needs the current view's dimensions

    Rendering::TextureDesc td = resource->Texture;
    if (!resource->AbsoluteExtent)
    {
        td.width = std::max<uint32_t>(1u, (uint32_t)std::floor((float)renderW * resource->ScaleX));
        td.height = std::max<uint32_t>(1u, (uint32_t)std::floor((float)renderH * resource->ScaleY));
    }

    const std::string& poolName =
        m_TexturePoolNames.GetOrBuild(scopeView, {HashStringId(name), 0},
                                      [this, perView, viewId, name](std::string& built)
                                      { built = PoolResourceName(m_Blueprint.pipelineName, perView, viewId, name); });
    td.debugName = resource->Transient ? "Pipeline.Transient" : poolName.c_str();

    const Rendering::RenderGraph::RGTexture t = resource->Transient
        ? frame.CreateTexture(poolName.c_str(), td)
        : frame.ImportPersistentTexture(poolName.c_str(), td);
    if (t.IsValid())
    {
        if (resource->VersionProducer.empty())
        {
            m_FrameResources.Textures[{scopeView, name}] = t;
            ++m_TextureTableGen;
        }
        if (resource->PreExposed && perView)
            m_FrameResources.PreExposedTextures[t.Id] = viewId;
    }
    return t;
}

RenderPipelineInstance::KeptBufferDescription
RenderPipelineInstance::DescribeBuffer(const ResourceDescription& resource, Rendering::ViewId viewId,
                                       std::string_view name, uint32_t renderWidth, uint32_t renderHeight) const
{
    const auto& jr = resource.Buffer;
    KeptBufferDescription description{};
    description.RenderWidth = renderWidth;
    description.RenderHeight = renderHeight;

    // Memory class first: Upload buffers dissolve into AllocUpload at their
    // owning node — a resolve miss here means the owner hasn't declared
    // (consumers treat that as absent, exactly like a missing publication).
    Rendering::BufferMemoryUsage mem = Rendering::BufferMemoryUsage::DeviceLocal;
    {
        std::string memStr;
        if (JsonTryGetString(jr, "memoryUsage", memStr))
        {
            if (auto m = BufferMemoryUsageTable().Lookup(memStr))
            {
                if (*m == Rendering::BufferMemoryUsage::Upload)
                    return description;
                if (*m == Rendering::BufferMemoryUsage::Readback)
                    mem = Rendering::BufferMemoryUsage::Readback;
                // Auto / DeviceLocal keep the DeviceLocal default (unchanged).
            }
            else
            {
                WarnUnknownEnumOnce("BufferMemoryUsage", memStr,
                                    BufferMemoryUsageTable().ValidNames());
            }
        }
        else
        {
            // Old-path default: ConstantBuffer-only usage = Upload.
            bool cbOnly = true;
            if (jr.contains("usage") && jr["usage"].is_array())
            {
                for (const auto& u : jr["usage"])
                {
                    if (!u.is_string())
                        continue;
                    const std::string us = ToLowerAscii(u.get<std::string>());
                    if (!(us == "constantbuffer" || us == "cb" || us == "cbv"))
                        cbOnly = false;
                }
            }
            if (cbOnly)
                return description;
        }
    }

    // Size: literal or expression against THIS view's render extent — the
    // same numbers dispatch sizing uses (cluster-grid agreement invariant).
    size_t sizeBytes = 0;
    if (jr.contains("sizeBytes") && jr["sizeBytes"].is_number_integer())
    {
        const int64_t s = jr["sizeBytes"].get<int64_t>();
        sizeBytes = s > 0 ? (size_t)s : 0;
    }
    else if (jr.contains("size") && jr["size"].is_object())
    {
        const auto& sz = jr["size"];
        if (sz.contains("bytes") && sz["bytes"].is_number_integer())
        {
            const int64_t s = sz["bytes"].get<int64_t>();
            sizeBytes = s > 0 ? (size_t)s : 0;
        }
        else
        {
            std::string expr;
            if (JsonTryGetString(sz, "expression", expr) && !expr.empty())
            {
                description.SizeFollowsRenderSize = true;
                if (renderWidth == 0 || renderHeight == 0)
                    return description;
                // Blueprint constants first, then this view's extent, then the resource-local variables,
                // which can read both and replace a constant of the same name. The map is a
                // std::unordered_map, the type that Expr::BuildVariables and Expr::EvalExpression take.
                std::unordered_map<std::string, double> vars;
                for (const auto& kv : m_Blueprint.constants)
                    vars[kv.first] = kv.second;
                vars["renderWidth"] = (double)renderWidth;
                vars["renderHeight"] = (double)renderHeight;
                std::string err;
                if (sz.contains("variables"))
                    (void)Expr::BuildVariables(sz["variables"], vars, &err);
                double v = 0.0;
                if (Expr::EvalExpression(expr, vars, v, &err) && v > 0.0)
                    sizeBytes = (size_t)std::llround(v);
            }
        }
    }
    if (sizeBytes == 0)
        return description;

    uint32_t usage = static_cast<uint32_t>(Rendering::BufferUsage::Storage);
    if (jr.contains("usage") && jr["usage"].is_array())
    {
        usage = 0;
        for (const auto& u : jr["usage"])
        {
            if (!u.is_string())
                continue;
            const std::string us = u.get<std::string>();
            if (auto f = BufferUsageTable().Lookup(us))
                usage |= static_cast<uint32_t>(*f);
            else
                WarnUnknownEnumOnce("BufferUsage", us, BufferUsageTable().ValidNames());
        }
    }

    // Compatibility forward shading consumes this state as a uniform buffer.
    if (name == Names::Res::ExposureHistory)
        usage |= static_cast<uint32_t>(Rendering::BufferUsage::Uniform);

    // zeroOnCreate: history-class buffers (read before first write, contents
    // trusted across frames) must not observe recycled pool garbage — the
    // creation frame schedules a declared zero-fill before any consumer.
    bool zeroOnCreate = false;
    if (jr.contains("zeroOnCreate") && jr["zeroOnCreate"].is_boolean())
        zeroOnCreate = jr["zeroOnCreate"].get<bool>();
    if (zeroOnCreate)
        usage |= static_cast<uint32_t>(Rendering::BufferUsage::TransferDst);

    description.Desc.size = sizeBytes;
    description.Desc.usage = usage;
    description.Desc.memoryUsage = mem;
    description.ZeroOnCreate = zeroOnCreate;
    description.PerFrameCopies =
        jr.contains("perFrameCopies") && jr["perFrameCopies"].is_boolean() && jr["perFrameCopies"].get<bool>();
    description.PoolName = PoolResourceName(m_Blueprint.pipelineName, resource.PerView, viewId, name);
    return description;
}

PipelineBufferBindingRG RenderPipelineInstance::MaterializeBuffer(Rendering::RenderGraph::RGFrame& frame,
                                                                  Rendering::ViewId viewId,
                                                                  std::string_view name,
                                                                  uint32_t renderWidth,
                                                                  uint32_t renderHeight)
{
    const auto* resource = FindResourceDescription(name);
    if (!resource || resource->Type != ResourceDescription::Kind::Buffer)
        return {};
    const Rendering::ViewId scopeView = resource->PerView ? viewId : 0;
    const PipelineFrameResources::Key key{scopeView, name};

    if (auto it = m_FrameResources.Buffers.find(key); it != m_FrameResources.Buffers.end())
        return it->second;

    auto kept = m_BufferDescriptions.find(key);
    if (kept == m_BufferDescriptions.end() || !kept->second.IsCurrentFor(renderWidth, renderHeight))
        kept = m_BufferDescriptions.insert_or_assign(key, DescribeBuffer(*resource, viewId, name, renderWidth, renderHeight)).first;
    const KeptBufferDescription& description = kept->second;
    if (description.Desc.size == 0)
        return {};

    Rendering::BufferDesc bufferDesc = description.Desc;
    const std::string& poolName = description.PoolName;

    // perFrameCopies: a small history buffer one queue writes and another reads, kept as one copy
    // per frame in flight, so a frame's write never waits for an earlier frame's reads.
    if (description.PerFrameCopies)
    {
        const PipelineBufferBindingRG binding = MaterializeBufferCopies(frame, scopeView, name, poolName, bufferDesc);
        if (binding.IsValid())
            m_FrameResources.Buffers[key] = binding;
        return binding;
    }

    bufferDesc.debugName = poolName.c_str();
    bool needsZeroInit = false;
    const Rendering::RenderGraph::RGBuffer b =
        frame.ImportPersistentBuffer(poolName.c_str(), bufferDesc, &needsZeroInit);
    if (!b.IsValid())
        return {};
    if (description.ZeroOnCreate && needsZeroInit)
        frame.AddBufferZeroInit(b, std::string("ZeroInit.").append(name).c_str());
    PipelineBufferBindingRG binding{};
    binding.Buffer = frame.PhysicalBuffer(b);
    binding.Offset = 0;
    binding.Size = bufferDesc.size;
    binding.Graph = b;
    m_FrameResources.Buffers[key] = binding;
    return binding;
}

PipelineBufferBindingRG RenderPipelineInstance::MaterializeBufferCopies(Rendering::RenderGraph::RGFrame& frame,
                                                                        Rendering::ViewId scopeView,
                                                                        std::string_view name,
                                                                        const std::string& poolName,
                                                                        Rendering::BufferDesc desc)
{
    // The copy this frame writes was last used CopyCount frames of this view ago. The device
    // has finished that frame before this one records (IDevice::BeginFrame waits for it), so the
    // render graph's cross-frame ordering finds that work complete and adds no wait.
    BufferCopiesState& state = m_BufferCopies.GetOrInsert(poolName);
    if (state.CarryPassName.empty())
    {
        state.ViewId = scopeView;
        state.CopyCount = frame.Device()->GetFrameRingDepth();
        for (uint32_t copy = 0; copy < state.CopyCount; ++copy)
            state.CopyNames[copy] = poolName + ".Copy" + std::to_string(copy);
        state.CarryPassName = std::string("Carry.").append(name);
        state.ZeroInitPassName = std::string("ZeroInit.").append(name);
    }
    if (!state.HasFrame || state.Frame != frame.FrameIndex())
    {
        // Rotate once per frame; a frame declared again keeps its copies.
        state.Previous = state.Current;
        state.HasPrevious = state.HasFrame;
        state.Current = state.HasFrame ? (state.Current + 1u) % state.CopyCount : 0u;
        state.Frame = frame.FrameIndex();
        state.HasFrame = true;
    }

    desc.usage |= static_cast<uint32_t>(Rendering::BufferUsage::TransferSrc) |
                  static_cast<uint32_t>(Rendering::BufferUsage::TransferDst);
    const std::string& currentName = state.CopyNames[state.Current];
    desc.debugName = currentName.c_str();
    bool currentFresh = false;
    const Rendering::RenderGraph::RGBuffer current =
        frame.ImportPersistentBuffer(currentName.c_str(), desc, &currentFresh);
    if (!current.IsValid())
        return {};

    // The frame starts from the previous frame's contents. A copy that holds none (the first frame,
    // a device rebuild, an evicted copy) starts at zero, as a zeroOnCreate buffer does.
    Rendering::RenderGraph::RGBuffer previous{};
    if (state.HasPrevious)
    {
        const std::string& previousName = state.CopyNames[state.Previous];
        desc.debugName = previousName.c_str();
        bool previousFresh = false;
        previous = frame.ImportPersistentBuffer(previousName.c_str(), desc, &previousFresh);
        if (previousFresh)
            previous = {};
    }
    // A fresh copy is zero-filled even when the carry overwrites it: only a fill clears the pool's
    // fresh mark, and the carry skips a previous copy that is still marked fresh.
    if (currentFresh || !previous.IsValid())
        frame.AddBufferZeroInit(current, state.ZeroInitPassName.c_str());
    if (previous.IsValid())
        DeclareBufferCarry(frame, previous, current, desc.size, state.CarryPassName.c_str());

    PipelineBufferBindingRG binding{};
    binding.Buffer = frame.PhysicalBuffer(current);
    binding.Offset = 0;
    binding.Size = desc.size;
    binding.Graph = current;
    return binding;
}

void RenderPipelineInstance::DeclareBufferCarry(Rendering::RenderGraph::RGFrame& frame,
                                                Rendering::RenderGraph::RGBuffer previous,
                                                Rendering::RenderGraph::RGBuffer current, size_t sizeBytes,
                                                const char* passName)
{
    // On the compute queue, where the shipped first writer of such a history (the pre-exposure
    // snapshot) runs. A carry on the graphics queue would run after the previous frame's graphics
    // work and make that writer wait for it.
    frame.AddComputePass(
        passName, Rendering::PassPhase::kEarlySetup,
        [&](Rendering::RenderGraph::RGPassBuilder& p)
        {
            p.Read(previous, Rendering::RenderGraph::RGBufferRead::CopySrc);
            p.Write(current, Rendering::RenderGraph::RGBufferWrite::CopyDst);
        },
        [previous, current, sizeBytes](Rendering::RenderGraph::RGContext& ctx)
        {
            const Rendering::BufferHandle src = ctx.GetBuffer(previous);
            const Rendering::BufferHandle dst = ctx.GetBuffer(current);
            if (ctx.Cmd != nullptr && src.IsValid() && dst.IsValid())
                ctx.Cmd->CopyBuffer(src, dst, sizeBytes);
        });
}

Rendering::RenderGraph::RGTexture RenderPipelineInstance::GetOutputRG(Rendering::ViewId viewId,
                                                              const std::string& outputName) const
{
    const std::string* output = m_Outputs.Find(outputName);
    const std::string_view ref = output ? std::string_view(*output) : Names::View::Resolve;
    return TableTexture(viewId, ref);
}

const char* RenderPipelineInstance::ViewClearPassState(ViewClearPass pass)
{
    switch (pass)
    {
    case ViewClearPass::Hidden:
        return "WorldHidden";
    case ViewClearPass::Paused:
        return "WorldPaused";
    }
    return "?";
}

uint64_t RenderPipelineInstance::ViewClearPassKey(ViewClearPass pass)
{
    constexpr uint64_t kAboveEveryNodeIndex = uint64_t{1} << 32;
    return kAboveEveryNodeIndex | static_cast<uint32_t>(pass);
}

const std::string& RenderPipelineInstance::ViewClearPassName(ViewClearPass pass, Rendering::ViewId viewId)
{
    return m_PassNames.GetOrBuild(viewId, {ViewClearPassKey(pass), kNoSuffixId},
                                  [this, viewId, pass](std::string& name)
                                  {
                                      BuildPipelinePassName(name, m_Blueprint.pipelineName, ViewClearPassState(pass),
                                                            viewId, {});
                                  });
}

void RenderPipelineInstance::AddViewClearPass(Rendering::RenderGraph::RGFrame& frame, const std::string& name,
                                              Rendering::RenderGraph::RGTexture target, const ColorLinear& clear)
{
    frame.AddPass(name.c_str(), Rendering::PassPhase::kDefault,
        [&](Rendering::RenderGraph::RGPassBuilder& p)
        {
            Rendering::RenderGraph::RGAttachmentOps ops{};
            ops.Load = Rendering::RenderGraph::RGLoadOp::Clear;
            ops.Store = Rendering::RenderGraph::RGStoreOp::Store;
            ops.Clear.Color = clear;
            p.AttachColor(0, target, ops);
        }, [](Rendering::RenderGraph::RGContext&) {});
}

void RenderPipelineInstance::DeclareHiddenView(Rendering::RenderGraph::RGFrame& frame, const Rendering::ViewDesc& view)
{
    const Rendering::RenderGraph::RGTexture shown = GetOutputRG(view.id, "FinalColor");
    // With no valid FinalColor the host presents no pipeline output either. The engine's hosts give a
    // view their own targets, never the backbuffer.
    if (!shown.IsValid() || frame.IsBackbuffer(shown))
        return;
    // The world chain is kept as on a shown frame (FrameOrchestrator marks FinalColor the same way), so
    // its work and its pipeline requests run, and Reveal changes nothing for that texture.
    frame.MarkOutput(shown, Rendering::RenderGraph::RGImageLayout::ShaderReadOnly);
    frame.RequireTransferUsage(shown, Rendering::TextureUsage::TransferSrc);

    const std::string& name = ViewClearPassName(ViewClearPass::Hidden, view.id);
    // The presented target has the format and size of the FinalColor that the host composites on.
    const Rendering::RenderGraph::RGResourceDesc& shownDesc = frame.Graph().ResourceDesc(shown.Id);
    Rendering::TextureDesc td{};
    td.width = shownDesc.Width;
    td.height = shownDesc.Height;
    td.depth = 1;
    td.mipLevels = 1;
    td.arrayLayers = 1;
    td.sampleCount = 1;
    td.format = shownDesc.Format;
    td.usage = static_cast<uint32_t>(Rendering::TextureUsage::RenderTarget) |
               static_cast<uint32_t>(Rendering::TextureUsage::ShaderResource) |
               static_cast<uint32_t>(Rendering::TextureUsage::TransferSrc);
    td.debugName = name.c_str();
    const Rendering::RenderGraph::RGTexture hidden = frame.ImportPersistentTexture(name.c_str(), td);
    if (!hidden.IsValid())
        return;
    AddViewClearPass(frame, name, hidden, view.targets.clearColorValue);
    for (const auto& [output, ref] : m_Outputs)
        m_FrameResources.Textures[{view.id, ref}] = hidden;
    if (!m_Outputs.Find("FinalColor"))
        m_FrameResources.Textures[{view.id, Names::View::Resolve}] = hidden;
}

void RenderPipelineInstance::DeclarePausedView(Rendering::RenderGraph::RGFrame& frame,
                                               const Rendering::ViewDesc& view, const ViewTargetsRG& vt)
{
    const Rendering::RenderGraph::RGTexture target = vt.Resolve.IsValid() ? vt.Resolve : vt.Color;
    if (!target.IsValid())
        return;
    AddViewClearPass(frame, ViewClearPassName(ViewClearPass::Paused, view.id), target, view.targets.clearColorValue);
    m_FrameResources.Textures[{view.id, Names::View::Color}] = target;
    m_FrameResources.Textures[{view.id, Names::View::Resolve}] = target;
    for (const auto& [output, ref] : m_Outputs)
        m_FrameResources.Textures[{view.id, ref}] = target;
    RecordPausedViewWarmKeys(frame, view, vt);
    if (BuildsRequestedPipelinesOffThread(m_Rs))
        RequestPipelinesAhead(frame, view, vt);
}

void RenderPipelineInstance::RequestPipelinesAhead(const Rendering::RenderGraph::RGFrame& frame,
                                                   const Rendering::ViewDesc& view, const ViewTargetsRG& vt)
{
    // The live frame renders at the split extent when the split's target imports succeed.
    const ViewRasterExtent extent = FindViewRasterExtent(frame, view, vt, m_SplitNodes);
    const ViewPipelinesAhead ahead(m_Rs, view, extent.SplitWidth, extent.SplitHeight, extent.Width, extent.Height,
                                   frame, vt, *this);
    for (uint32_t nodeIdx = 0; nodeIdx < static_cast<uint32_t>(m_Blueprint.passes.size()); ++nodeIdx)
    {
        if (!m_Blueprint.passes[nodeIdx].enabled)
            continue;
        if (IRenderPipelineNode* node = nodeIdx < m_NodePtrs.size() ? m_NodePtrs[nodeIdx] : nullptr)
            node->RequestPipelinesAhead(ahead);
    }
}

void RenderPipelineInstance::RequestPipelinesOfNewPassSets(const Rendering::RenderGraph::RGFrame& frame,
                                                           std::span<const ViewTargetsRG> targets,
                                                           std::span<const Rendering::ViewDesc> views)
{
    // A few sets per view cover passes that alternate between frames; one more starts the list again.
    constexpr size_t kRequestedPassSetLimit = 8;
    // A Declare may name only some views, so only a view that left the registry is dropped. Each
    // Declare drops every such view, also when another view came in the same frame.
    m_RequestedPassSets.EraseIf(
        [views](Rendering::ViewId id, const std::vector<uint64_t>&)
        { return std::ranges::find(views, id, &Rendering::ViewDesc::id) == views.end(); });
    if (!BuildsRequestedPipelinesOffThread(m_Rs))
        return;
    for (size_t index = 0; index < targets.size(); ++index)
    {
        const ViewTargetsRG& vt = targets[index];
        const auto view = std::ranges::find(views, vt.View, &Rendering::ViewDesc::id);
        if (view == views.end() || view->worldPaused || !view->RenderedByPipeline())
            continue;
        std::vector<uint64_t>& requested = m_RequestedPassSets.GetOrInsert(vt.View);
        if (std::ranges::find(requested, m_DeclaredPassSets[index]) != requested.end())
            continue;
        if (requested.size() == kRequestedPassSetLimit)
            requested.clear();
        requested.push_back(m_DeclaredPassSets[index]);
        RequestPipelinesAhead(frame, *view, vt);
    }
}

RenderPipelineInstance::RenderScaleSplitNodes RenderPipelineInstance::FindRenderScaleSplitNodes() const
{
    RenderScaleSplitNodes nodes{};
    // m_Nodes also holds disabled passes; only a pass that Declare runs counts.
    for (uint32_t nodeIdx = 0; nodeIdx < static_cast<uint32_t>(m_Blueprint.passes.size()); ++nodeIdx)
    {
        if (!m_Blueprint.passes[nodeIdx].enabled)
            continue;
        IRenderPipelineNode* node = nodeIdx < m_NodePtrs.size() ? m_NodePtrs[nodeIdx] : nullptr;
        if (!node)
            continue;
        const char* typeName = node->GetTypeName();
        nodes.HasRenderScaleUpscale = nodes.HasRenderScaleUpscale || std::strcmp(typeName, "RenderScaleUpscale") == 0;
        nodes.HasDepthResolve = nodes.HasDepthResolve || std::strcmp(typeName, "DepthResolve") == 0;
        nodes.HasPixelPerfectUpscale = nodes.HasPixelPerfectUpscale || std::strcmp(typeName, "PixelPerfectUpscale") == 0;
    }
    return nodes;
}

RenderPipelineInstance::ViewRasterExtent
RenderPipelineInstance::FindViewRasterExtent(const Rendering::RenderGraph::RGFrame& frame, const Rendering::ViewDesc& view,
                                             const ViewTargetsRG& vt, const RenderScaleSplitNodes& splitNodes) const
{
    ViewRasterExtent extent{};
    if (vt.Color.IsValid())
    {
        const auto& cd = frame.Graph().ResourceDesc(vt.Color.Id);
        extent.Samples = cd.SampleCount > 0 ? cd.SampleCount : 1;
        extent.Width = cd.Width;
        extent.Height = cd.Height;
    }
    else if (vt.Depth.IsValid())
    {
        const auto& dd = frame.Graph().ResourceDesc(vt.Depth.Id);
        extent.Width = dd.Width;
        extent.Height = dd.Height;
    }
    extent.SplitWidth = extent.Width;
    extent.SplitHeight = extent.Height;

    // Internal-resolution split: an unletterboxed view at a render scale other than 1.0 draws (and, under MSAA,
    // resolves) at the internal extent. One pass crosses to the display extent: the TAA resolve or RenderScaleUpscale.
    // A letterboxed view does not split. At scale 1.0 the extent equals the unsplit one.
    extent.Scale = m_Rs.ResolveViewRenderScale(view.id);
    // Eligibility is everything EXCEPT the scale test: a view can be able to split and
    // sit at native. Dynamic resolution must know whether the lever is connected at all
    // (eligible) or only idle (eligible at 1.0), else it freezes at native.
    extent.CrossingAvailable =
        splitNodes.HasRenderScaleUpscale || m_Rs.Views().FindViewAntiAliasing(view.id) != nullptr;
    extent.MsaaBlocker = extent.Samples > 1 ? MultisampledSplitBlocker(frame, vt.Resolve, extent.Width, extent.Height,
                                                                       splitNodes.HasDepthResolve)
                                            : nullptr;
    extent.SplitEligible = extent.Width > 0 && extent.Height > 0 && vt.Depth.IsValid() &&
                           extent.MsaaBlocker == nullptr && !m_Blueprint.worldColorResolveTargetRef.empty() &&
                           extent.CrossingAvailable && !m_Rs.Views().GetViewLetterbox(view.id).active &&
                           !(splitNodes.HasPixelPerfectUpscale && m_Rs.Views().GetViewPixelPerfect(view.id).Active);
    // Both directions split: below 1.0 renders reduced and upscales, above 1.0 renders
    // supersampled and the crossing filters back down.
    if (!extent.SplitEligible || std::abs(extent.Scale - 1.0f) <= kRenderScaleNativeEpsilon)
        return extent;
    // Even-snapped floor: the half and quarter chains divide cleanly, and the extent is
    // stable for one display extent and scale.
    extent.SplitWidth = ScaledEvenExtent(extent.Width, extent.Scale);
    extent.SplitHeight = ScaledEvenExtent(extent.Height, extent.Scale);
    return extent;
}

uint32_t RenderPipelineInstance::ScaledEvenExtent(uint32_t extent, float scale)
{
    const uint32_t scaled = static_cast<uint32_t>(std::floor(static_cast<float>(extent) * scale)) & ~1u;
    return std::max(2u, scaled);
}

Rendering::RenderGraph::RGAttachmentKeyInput
RenderPipelineInstance::LiveColorTargetInput(const Rendering::RenderGraph::RGFrame& frame, const ViewTargetsRG& vt,
                                             std::string_view ref) const
{
    namespace RenderGraph = Rendering::RenderGraph;
    if (ref != Names::View::Color && ref != Names::View::Resolve)
        return DescribedColorInput(FindResourceDescription(ref));
    if (!vt.Color.IsValid())
        return {};
    const RenderGraph::RGResourceDesc& color = frame.Graph().ResourceDesc(vt.Color.Id);
    const RenderGraph::RGAttachmentKeyInput resolveTarget =
        DescribedColorInput(FindResourceDescription(m_Blueprint.worldColorResolveTargetRef));
    const bool hasResolveTarget = resolveTarget.Format != Rendering::TextureFormat{};
    if (ref == Names::View::Color && !(hasResolveTarget && color.SampleCount <= 1 && resolveTarget.SampleCount <= 1))
        return {0u, false, static_cast<Rendering::TextureFormat>(color.Format), std::max(color.SampleCount, 1u)};
    if (hasResolveTarget)
        return resolveTarget;
    const RenderGraph::RGResourceDesc& resolve = frame.Graph().ResourceDesc(vt.Resolve.IsValid() ? vt.Resolve.Id : vt.Color.Id);
    return {0u, false, static_cast<Rendering::TextureFormat>(resolve.Format), std::max(resolve.SampleCount, 1u)};
}

Rendering::RenderGraph::RGAttachmentKeyInput
RenderPipelineInstance::DescribedColorInput(const ResourceDescription* description)
{
    if (!description || description->Type != ResourceDescription::Kind::Texture)
        return {};
    return {0u, false, static_cast<Rendering::TextureFormat>(description->Texture.format),
            std::max(description->Texture.sampleCount, 1u)};
}

std::optional<Rendering::PipelineFormatKey> ViewPipelinesAhead::SingleColorTargetKey(std::string_view ref) const
{
    const Rendering::RenderGraph::RGAttachmentKeyInput input = m_Instance.LiveColorTargetInput(m_Frame, m_Targets, ref);
    if (input.Format == Rendering::TextureFormat{})
        return std::nullopt;
    const IDevice* device = Services.GetDevice();
    return Rendering::RenderGraph::DeriveFormatKey(&input, 1u, device ? device->GetSwapchainTextureFormat()
                                                                      : Rendering::TextureFormat{});
}

std::optional<Rendering::PipelineFormatKey> ViewPipelinesAhead::WorldColorTargetsKey() const
{
    return m_Instance.WorldColorTargetsFormatKey(m_Frame, m_Targets);
}

uint32_t ViewPipelinesAhead::DepthSampleCount() const
{
    // The view's own depth target, which a paused view also has. The live View.Depth is that target or
    // the split depth at the colour's sample count.
    return m_Targets.Depth.IsValid() ? std::max(m_Frame.Graph().ResourceDesc(m_Targets.Depth.Id).SampleCount, 1u)
                                     : 1u;
}

Rendering::TextureFormat ViewPipelinesAhead::DepthFormat() const
{
    return m_Targets.Depth.IsValid() ? static_cast<Rendering::TextureFormat>(m_Frame.Graph().ResourceDesc(m_Targets.Depth.Id).Format)
                                     : Rendering::TextureFormat::D32_FLOAT;
}

bool ViewPipelinesAhead::PublishesBuffer(std::string_view name) const
{
    return m_Instance.TableBuffer(View.id, name).IsValid();
}

bool ViewPipelinesAhead::PublishesTexture(std::string_view name) const
{
    return m_Instance.TableTexture(View.id, name).IsValid();
}

void ViewPipelinesAhead::RequestMsaaColorResolvePipeline() const
{
    IDevice* device = Services.GetDevice();
    if (!device || !m_Targets.Color.IsValid())
        return;
    // The resolve's gate in the world pass and the fullscreen node, on View.Resolve as the live frame
    // declares it.
    const Rendering::RenderGraph::RGResourceDesc& color = m_Frame.Graph().ResourceDesc(m_Targets.Color.Id);
    const Rendering::RenderGraph::RGAttachmentKeyInput resolve =
        m_Instance.LiveColorTargetInput(m_Frame, m_Targets, Names::View::Resolve);
    if (!Rendering::Passes::CanResolveMsaaColor(static_cast<Rendering::TextureFormat>(color.Format), color.SampleCount,
                                                resolve.Format, resolve.SampleCount))
        return;
    Rendering::Passes::RequestMsaaColorResolvePipeline(*device, resolve.Format,
                                                       m_Instance.DeclaresBloomSampleDelta(View, color.SampleCount));
}

bool ViewPipelinesAhead::ReservesOcclusionSliceOnceUnpaused() const
{
    // The terms of RenderServices::ScheduleViewCullingDispatches and of the slice layout in
    // GPUCullingPipeline::EndFrameRG, with the layers the view has once unpaused.
    const Rendering::GPUScene* scene = Services.GetGPUScene();
    if (!scene || !Services.GetGPUCullingPipeline() || scene->GetInstanceCount() == 0u)
        return false;
    if (View.cameraId == 0 || View.UnpausedRenderLayerMask() == Rendering::RenderLayerMask::None() ||
        !Services.Views().FindCameraData(View.cameraId))
        return false;
    return View.cullingStrategy && View.cullingStrategy->ReservesOcclusionSlice();
}

std::optional<Rendering::PipelineFormatKey>
RenderPipelineInstance::WorldColorTargetsFormatKey(const Rendering::RenderGraph::RGFrame& frame,
                                                   const ViewTargetsRG& vt) const
{
    namespace RenderGraph = Rendering::RenderGraph;
    if (!vt.Color.IsValid())
        return std::nullopt;
    // The attachments of WorldColorFormatKey. With MSAA off the world pass draws into the pipeline's
    // resolve target (the collapse in Declare).
    const RenderGraph::RGResourceDesc& color = frame.Graph().ResourceDesc(vt.Color.Id);
    std::array<RenderGraph::RGAttachmentKeyInput, 2> inputs{};
    uint32_t count = 0;
    inputs[count++] = {0u, false, static_cast<Rendering::TextureFormat>(color.Format), color.SampleCount};
    const ResourceDescription* resolve = FindResourceDescription(m_Blueprint.worldColorResolveTargetRef);
    if (resolve && resolve->Type == ResourceDescription::Kind::Texture && color.SampleCount <= 1 &&
        resolve->Texture.sampleCount <= 1)
        inputs[0] = {0u, false, static_cast<Rendering::TextureFormat>(resolve->Texture.format), 1u};
    if (vt.Depth.IsValid())
    {
        const RenderGraph::RGResourceDesc& depth = frame.Graph().ResourceDesc(vt.Depth.Id);
        inputs[count++] = {0u, true, static_cast<Rendering::TextureFormat>(depth.Format), depth.SampleCount};
    }
    // A formatless import has no key, as in WorldColorFormatKey.
    if (std::any_of(inputs.begin(), inputs.begin() + count,
                    [](const RenderGraph::RGAttachmentKeyInput& in) { return in.Format == Rendering::TextureFormat{}; }))
        return std::nullopt;
    return RenderGraph::DeriveFormatKey(inputs.data(), count, Rendering::TextureFormat{});
}

void RenderPipelineInstance::RecordPausedViewWarmKeys(Rendering::RenderGraph::RGFrame& frame,
                                                      const Rendering::ViewDesc& view, const ViewTargetsRG& vt)
{
    if (!m_WorldRenderPassKeywords || !vt.Color.IsValid())
        return;
    // A view that drew keeps its format key, its reflection slices and the shadow keywords that its world
    // pass added (ray-traced and screen-space). The other keywords of the view's state follow its settings.
    if (m_Rs.Views().GetViewWorldColorSampleCount(view.id) != 0)
    {
        auto* drawn = m_Rs.Views().FindPerView(view.id);
        if (drawn && drawn->DeclaredWorldPassKeywords)
        {
            const Rendering::MaterialKeyword declared = *drawn->DeclaredWorldPassKeywords;
            const Rendering::MaterialKeyword pass = declared & ~Rendering::kWorldPassViewStateKeywords;
            Rendering::WorldPassViewState state =
                Nodes::ReadWorldPassViewState(m_Rs, view, pass, m_HeightFogParamsBeforeWorldRender);
            state.Reflections = HasKeyword(declared, Rendering::MaterialKeyword::SSSRNormalRoughness);
            drawn->DeclaredWorldPassKeywords = Rendering::ComposeWorldPassViewKeywords(pass, state);
        }
        return;
    }
    const std::optional<Rendering::PipelineFormatKey> formats = WorldColorTargetsFormatKey(frame, vt);
    if (!formats)
        return;
    // The keys leave out what other passes add: the reflection slices and their keywords, the
    // ray-traced shadow keyword and the relief depth source. The screen-space shadow mask needs the
    // prepass depth, so it follows the shadow settings when a DepthPrepass runs ahead of the world pass.
    auto& perView = m_Rs.Views().PerView(view.id);
    perView.WorldColorFormatKey = *formats;
    Rendering::MaterialKeyword keywords = Rendering::ComposeWorldPassViewKeywords(
        *m_WorldRenderPassKeywords, Nodes::ReadWorldPassViewState(m_Rs, view, *m_WorldRenderPassKeywords,
                                                                   m_HeightFogParamsBeforeWorldRender));
    if (m_DepthPrepassBeforeWorldRender &&
        (TakesScreenSpaceShadowMask(m_Rs, view.worldId, m_Rs.GetWorldShadowSettings(view.worldId), false, keywords) ||
         TakesDistanceFieldShadowMask(m_Rs, view.worldId, m_Rs.GetWorldShadowSettings(view.worldId), false, keywords)))
        keywords = keywords | Rendering::MaterialKeyword::ScreenSpaceShadows;
    perView.DeclaredWorldPassKeywords = keywords;
}

const PipelineFrameResources*
RenderPipelineInstance::FrameResourcesFor(const Rendering::RenderGraph::RGFrame* frame) const
{
    // (Frame, FrameIndex) — pointer equality alone validates a stale
    // incarnation when the frame was re-begun (passive RenderSingle) or a
    // new RGFrame landed at a recycled address.
    return (frame && m_FrameResources.Frame == frame &&
            m_FrameResources.FrameIndex == frame->FrameIndex())
               ? &m_FrameResources
               : nullptr;
}

Rendering::RenderGraph::RGTexture ViewDeclare::FindPublishedViewTexture(Rendering::ViewId view, std::string_view ref) const
{
    if (!m_Instance || !m_Instance->FrameResourcesFor(&Frame))
        return {};
    return m_Instance->TableTexture(view, ref);
}

void RenderPipelineInstance::WarnOnceOfAnUnresolvedDepthRead(Rendering::RenderGraph::RGFrame& frame,
                                                             const Rendering::ViewDesc& view,
                                                             Rendering::RenderGraph::RGTexture viewDepth,
                                                             const char* reader)
{
    if (m_WarnedMsaaWithoutDepthResolve || !viewDepth.IsValid())
        return;
    const uint32_t samples = frame.Graph().ResourceDesc(viewDepth.Id).SampleCount;
    if (samples <= 1u)
        return;
    m_WarnedMsaaWithoutDepthResolve = true;
    Logger::Log::Warning("RenderPipeline '{}': view {} draws at {}x MSAA and has no View.DepthResolved when '{}' "
                         "reads it. Add an enabled DepthResolve node that publishes View.DepthResolved before '{}'.",
                         m_Blueprint.pipelineName, static_cast<uint32_t>(view.id), samples, reader, reader);
}

Rendering::RenderGraph::RGTexture ViewDeclare::ResolveTexture(std::string_view ref) const
{
    if (ref == Names::View::Color)
        return ViewColor;
    if (ref == Names::View::Depth)
        return ViewDepth;
    if (ref == Names::View::Resolve)
        return ViewResolve;
    if (ref == Names::View::DepthResolved)
    {
        if (!ViewDepthResolved.IsValid() && m_Instance)
            m_Instance->WarnOnceOfAnUnresolvedDepthRead(Frame, View, ViewDepth, NodeId);
        return ViewDepthResolved;
    }
    if (!m_Instance)
        return {};
    if (auto t = m_Instance->TableTexture(View.id, ref); t.IsValid())
        return t;
    return m_Instance->MaterializeTexture(Frame, View.id, ref, RenderWidth, RenderHeight,
                                          OutputWidth, OutputHeight, NodeId ? NodeId : "");
}

bool ViewDeclare::IsVersionedTexture(std::string_view ref) const
{
    if (!m_Instance || ref.find('@') == std::string::npos)
        return false;
    const auto* resource = m_Instance->FindResourceDescription(ref);
    return resource && !resource->VersionProducer.empty();
}

PipelineBufferBindingRG ViewDeclare::ResolveBuffer(std::string_view ref) const
{
    if (!m_Instance)
        return {};
    if (auto b = m_Instance->TableBuffer(View.id, ref); b.Buffer.IsValid() || b.Graph.IsValid())
        return b;
    return m_Instance->MaterializeBuffer(Frame, View.id, ref, RenderWidth, RenderHeight);
}

void ViewDeclare::PublishTexture(std::string_view name, Rendering::RenderGraph::RGTexture t)
{
    if (!m_Instance)
        return;
    if (name.find('@') != std::string::npos)
        if (const auto* resource = m_Instance->FindResourceDescription(name);
            resource && !resource->VersionProducer.empty() && resource->VersionProducer != (NodeId ? NodeId : ""))
            return;
    m_Instance->m_FrameResources.Textures[{View.id, name}] = t;
    ++m_Instance->m_TextureTableGen;
}

void ViewDeclare::MarkPreExposed(Rendering::RenderGraph::RGTexture t)
{
    if (m_Instance && t.IsValid())
        m_Instance->m_FrameResources.PreExposedTextures[t.Id] = View.id;
}

bool ViewDeclare::IsPreExposed(Rendering::RenderGraph::RGTexture t) const
{
    if (!m_Instance || !t.IsValid())
        return false;
    const auto it = m_Instance->m_FrameResources.PreExposedTextures.find(t.Id);
    return it != m_Instance->m_FrameResources.PreExposedTextures.end() && it->second == View.id;
}

void ViewDeclare::PublishBufferForView(Rendering::ViewId viewId, std::string_view name,
                                       const PipelineBufferBindingRG& b)
{
    if (m_Instance)
        m_Instance->m_FrameResources.Buffers[{viewId, name}] = b;
}

void ViewDeclare::PublishBuffer(std::string_view name, const PipelineBufferBindingRG& b)
{
    PublishBufferForView(View.id, name, b);
}

void ViewDeclare::DeferDeclare(
    std::function<void(Rendering::RenderGraph::RGFrame&, RenderPipelineInstance&)> fn) const
{
    if (m_Instance)
        m_Instance->DeferDeclare(std::move(fn));
}

std::span<const Rendering::ViewId> ViewDeclare::DeclaredViews() const
{
    if (!m_Instance)
        return {};
    return m_Instance->m_DeclaredViews;
}

const std::string& ViewDeclare::PassName(const char* suffix) const
{
    static const std::string kUnowned = "Pipeline.Unowned";
    if (!m_Instance)
        return kUnowned;
    return m_Instance->DeclarePassName(m_NodeIdx, View.id, suffix);
}

const std::string& ViewDeclare::ViewName(std::string_view prefix, std::string_view suffix) const
{
    assert(m_Instance && "ViewName needs a declare that a RenderPipelineInstance made");
    return m_Instance->KeptViewName(View.id, prefix, suffix);
}

} // namespace GameEngine::Engine::Renderer::Pipeline
