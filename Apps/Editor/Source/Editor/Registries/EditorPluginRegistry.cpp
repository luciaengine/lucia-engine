#include "Editor/Registries/EditorPluginRegistry.h"

#include "ECS/Components.h"
#include "ECS/Entity.h"
#include "Editor/Registries/EditorModuleActivation.h"
#include "Logger/Logger.h"

#include <algorithm>
#include <utility>

namespace GameEngine::Editor
{

EditorPluginRegistry& EditorPluginRegistry::Get()
{
    static EditorPluginRegistry s_Instance;
    return s_Instance;
}

void EditorPluginRegistry::RegisterPlugin(IEditorPlugin& plugin)
{
    const Plugins::PluginDescriptor& descriptor = plugin.GetDescriptor();
    if (!descriptor.Id || descriptor.Id[0] == '\0')
        return;

    // Replace-forward: a module rebuild re-registers under the same id and the
    // NEW plugin instance wins. The previous instance's DLL stays mapped for
    // the process lifetime (editor-kind modules refuse the C12 unload), so
    // swapping the pointer is safe and stale code stops being dispatched.
    const auto sameId = [&](const Entry& existing) {
        return existing.Plugin && std::string_view(existing.Plugin->GetDescriptor().Id) == descriptor.Id;
    };
    const auto existing = std::find_if(m_Plugins.begin(), m_Plugins.end(), sameId);
    if (existing != m_Plugins.end())
    {
        if (existing->Plugin != &plugin)
            Logger::Log::Info("[Plugins] Editor plugin '{}' replaced by a new instance (module "
                              "re-registration): the previous instance is no longer dispatched",
                              descriptor.Id);
        IEditorPlugin* previous = existing->Attached ? existing->Plugin : nullptr;
        existing->Attached = false;
        existing->Plugin = &plugin;
        existing->PluginId = descriptor.Id;
        existing->Module = ECS::GetActiveRegistrationModule();
        // No iterator survives a hook: shutdown can register another package.
        if (previous)
            previous->OnEditorShutdown();
    }
    else
    {
        m_Plugins.push_back(Entry{&plugin, descriptor.Id, ECS::GetActiveRegistrationModule()});
    }

    // A (re-)registration may carry a different EnabledByDefault for this id,
    // and it changes the contributor set either way.
    m_EnabledCache.Erase(descriptor.Id);
    m_MaskContributorsDirty = true;

    // Editor-kind package modules register at project open — after the
    // editor's startup inspector pass. Replay it so their inspectors exist
    // without waiting for a pass that already ran.
    if (m_InspectorsRegistered && IsEnabled(descriptor))
        plugin.RegisterInspectors();
}

void EditorPluginRegistry::AttachHost(EditorHostServices services)
{
    Shutdown();
    m_HostServices = std::move(services);
    m_HostAttached = true;
}

void EditorPluginRegistry::Update()
{
    if (!m_HostAttached)
        return;
    // A hook may append registrations. Process those on the next frame and
    // retain no entry reference across callbacks. No per-frame snapshot allocation.
    const size_t count = m_Plugins.size();
    for (size_t index = 0; index < count; ++index)
    {
        IEditorPlugin* plugin = m_Plugins[index].Plugin;
        const auto& module = m_Plugins[index].Module;
        const bool available = !module.IsSet() ||
                               (IsEditorModuleActive(module) &&
                                (!m_HostServices.IsModuleAvailable ||
                                 m_HostServices.IsModuleAvailable(module.ModuleId)));
        const bool enabled = available && IsEnabled(plugin->GetDescriptor());
        const bool attached = m_Plugins[index].Attached;
        m_Plugins[index].Attached = enabled;
        if (attached && !enabled)
            plugin->OnEditorShutdown();
        else if (!attached && enabled)
            plugin->OnEditorAttach(m_HostServices);
        if (enabled && m_Plugins[index].Plugin == plugin && m_Plugins[index].Attached)
            plugin->OnEditorUpdate();
    }
}

void EditorPluginRegistry::InvalidateScene()
{
    const auto entries = m_Plugins;
    for (const Entry& entry : entries)
        if (entry.Attached)
            entry.Plugin->OnSceneInvalidated();
}

void EditorPluginRegistry::NotifyPlayModeStateChanged(EditorPlayModePhase phase)
{
    const auto entries = m_Plugins;
    for (const Entry& entry : entries)
        if (entry.Attached)
            entry.Plugin->OnPlayModeStateChanged(phase);
}

void EditorPluginRegistry::Shutdown()
{
    std::vector<IEditorPlugin*> attached;
    for (Entry& entry : m_Plugins)
    {
        if (entry.Attached)
            attached.push_back(entry.Plugin);
        entry.Attached = false;
    }
    m_HostAttached = false;
    for (IEditorPlugin* plugin : attached)
        plugin->OnEditorShutdown();
    m_HostServices = {};
}

bool EditorPluginRegistry::IsDispatchable(const Entry& entry) const
{
    return entry.Attached && IsEnabled(entry.Plugin->GetDescriptor()) &&
           (!entry.Module.IsSet() ||
            (IsEditorModuleActive(entry.Module) &&
             (!m_HostServices.IsModuleAvailable ||
              m_HostServices.IsModuleAvailable(entry.Module.ModuleId))));
}

bool EditorPluginRegistry::TryInvokeCommand(std::string_view method,
                                           const nlohmann::json& parameters,
                                           nlohmann::json& result)
{
    const auto entries = m_Plugins;
    for (const Entry& entry : entries)
        if (IsDispatchable(entry) && entry.Plugin->TryInvokeCommand(method, parameters, result))
            return true;
    return false;
}

bool EditorPluginRegistry::TryStartDeferredCommand(std::string_view method,
                                                  const nlohmann::json& parameters,
                                                  DeferredCommandPoll& poll)
{
    const auto entries = m_Plugins;
    for (const Entry& entry : entries)
        if (IsDispatchable(entry) && entry.Plugin->TryStartDeferredCommand(method, parameters, poll))
            return true;
    return false;
}

std::vector<IEditorPlugin*> EditorPluginRegistry::GetPlugins() const
{
    std::vector<IEditorPlugin*> out;
    out.reserve(m_Plugins.size());
    for (const Entry& entry : m_Plugins)
        out.push_back(entry.Plugin);
    return out;
}

std::vector<IEditorPlugin*> EditorPluginRegistry::GetEnabledPlugins() const
{
    std::vector<IEditorPlugin*> out;
    out.reserve(m_Plugins.size());
    for (const Entry& entry : m_Plugins)
    {
        if (entry.Plugin && IsEditorModuleActive(entry.Module) &&
            IsEnabled(entry.Plugin->GetDescriptor()))
            out.push_back(entry.Plugin);
    }
    return out;
}

void EditorPluginRegistry::DeactivateModulePlugins(std::string_view moduleId)
{
    if (moduleId.empty())
        return;
    std::vector<IEditorPlugin*> toShutdown;
    for (Entry& entry : m_Plugins)
    {
        if (entry.Module.ModuleId != moduleId)
            continue;
        if (entry.Attached && entry.Plugin)
            toShutdown.push_back(entry.Plugin);
        entry.Attached = false;
        m_EnabledCache.Erase(entry.PluginId);
    }
    m_MaskContributorsDirty = true;
    for (IEditorPlugin* plugin : toShutdown)
        plugin->OnEditorShutdown();
}

std::size_t EditorPluginRegistry::PurgeModulePlugins(std::string_view moduleId, std::uint64_t generation)
{
    if (moduleId.empty())
        return 0;
    std::size_t purged = 0;
    for (auto entryIt = m_Plugins.begin(); entryIt != m_Plugins.end();)
    {
        if (entryIt->Module.Matches(moduleId, generation))
        {
            Logger::Log::Warning("[Plugins] Editor plugin '{}' purged: its module '{}' (generation {}) "
                                 "failed to load and is being unmapped",
                                 entryIt->PluginId, entryIt->Module.ModuleId, generation);
            m_EnabledCache.Erase(entryIt->PluginId);
            entryIt = m_Plugins.erase(entryIt);
            ++purged;
        }
        else
        {
            ++entryIt;
        }
    }
    if (purged > 0)
    {
        m_MaskContributors.clear();
        m_MaskContributorsDirty = true;
    }
    return purged;
}

void EditorPluginRegistry::AppendModulePins(std::string_view moduleId,
                                            std::vector<std::string>& outPins) const
{
    if (moduleId.empty())
        return;
    for (const Entry& entry : m_Plugins)
    {
        if (entry.Plugin && entry.Module.ModuleId == moduleId)
            outPins.push_back(std::string("editor plugin '") + entry.Plugin->GetDescriptor().Id + "'");
    }
}

void EditorPluginRegistry::SetEnabledResolver(EnabledResolver resolver)
{
    m_EnabledResolver = std::move(resolver);
    InvalidateEnabledCache();
}

void EditorPluginRegistry::InvalidateEnabledCache()
{
    m_EnabledCache.Clear();
    m_MaskContributorsDirty = true;
}

bool EditorPluginRegistry::IsEnabled(const Plugins::PluginDescriptor& descriptor) const
{
    return IsEnabled(descriptor.Id ? std::string_view(descriptor.Id) : std::string_view{},
                     descriptor.EnabledByDefault);
}

bool EditorPluginRegistry::IsEnabled(std::string_view pluginId, bool defaultEnabled) const
{
    if (pluginId.empty())
        return false;
    if (!m_EnabledResolver)
        return defaultEnabled;
    // Memoized: the resolver reads the project settings file from disk, and
    // callers include per-entity editor paths. InvalidateEnabledCache is the
    // re-resolution point.
    const std::string key(pluginId);
    if (const bool* cached = m_EnabledCache.Find(key))
        return *cached;
    const bool enabled = m_EnabledResolver(pluginId, defaultEnabled);
    m_EnabledCache.InsertOrAssign(key, enabled);
    return enabled;
}

void EditorPluginRegistry::RegisterInspectors()
{
    m_InspectorsRegistered = true;
    for (IEditorPlugin* plugin : GetEnabledPlugins())
        plugin->RegisterInspectors();
}

void EditorPluginRegistry::BuildHierarchyContextMenu(ContextMenuBuilder& builder,
                                                     const HierarchyContextMenuContext& context)
{
    for (IEditorPlugin* plugin : GetEnabledPlugins())
        plugin->BuildHierarchyContextMenu(builder, context);
}

bool EditorPluginRegistry::HandleHierarchyCommand(uint32_t commandId,
                                                  const HierarchyCommandContext& context)
{
    for (IEditorPlugin* plugin : GetEnabledPlugins())
    {
        if (plugin->HandleHierarchyCommand(commandId, context))
            return true;
    }
    return false;
}

uint32_t EditorPluginRegistry::HierarchyCommandForKey(int key, int mods) const
{
    for (const IEditorPlugin* plugin : GetEnabledPlugins())
    {
        if (const uint32_t command = plugin->HierarchyCommandForKey(key, mods); command != 0)
            return command;
    }
    return 0;
}

const std::vector<IEditorPlugin*>& EditorPluginRegistry::MaskContributors() const
{
    if (m_MaskContributorsDirty)
    {
        m_MaskContributorsDirty = false;
        m_MaskContributors.clear();
        for (const Entry& entry : m_Plugins)
        {
            if (entry.Plugin && IsEditorModuleActive(entry.Module) &&
                entry.Plugin->ContributesSelectionMask() &&
                IsEnabled(entry.Plugin->GetDescriptor()))
                m_MaskContributors.push_back(entry.Plugin);
        }
    }
    return m_MaskContributors;
}

void EditorPluginRegistry::CollectSelectionMaskParts(ECS::World& world,
                                                     ECS::EntityHandle entity,
                                                     std::vector<SelectionMaskPart>& outParts)
{
    // Runs per hovered/selected entity: consult only the cached
    // enabled-and-contributing plugins, and bail before any component lookup
    // when there are none (the common all-static case).
    const std::vector<IEditorPlugin*>& contributors = MaskContributors();
    if (contributors.empty())
        return;

    // An entity that is not active in the hierarchy (switched off, or under a
    // switched-off parent) renders nothing, so it contributes no outline mask
    // parts. Enforced at the dispatch so every plugin inherits the contract
    // instead of re-implementing entity-enabled semantics.
    if (world.IsValid(entity) && !ECS::Entity(&world, entity).IsEnabledInHierarchy())
        return;

    for (IEditorPlugin* plugin : contributors)
        plugin->CollectSelectionMaskParts(world, entity, outParts);
}

} // namespace GameEngine::Editor
