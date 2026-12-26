#include "PluginAPI/EnginePlugin.h"

namespace GameEngine::VoxelWorld
{
namespace
{

class VoxelWorldEnginePlugin final : public Plugins::IEnginePlugin
{
public:
    const Plugins::PluginDescriptor& GetDescriptor() const override
    {
        static const Plugins::PluginDescriptor kDescriptor{
            "voxel-world",
            "Voxel World",
            "0.1.0",
            true};
        return kDescriptor;
    }
};

VoxelWorldEnginePlugin& GetPlugin()
{
    static VoxelWorldEnginePlugin plugin;
    return plugin;
}

struct VoxelWorldRuntimeRegistrar
{
    VoxelWorldRuntimeRegistrar()
    {
        Plugins::EnginePluginRegistry::Get().RegisterPlugin(GetPlugin());
    }
};

VoxelWorldRuntimeRegistrar s_Registrar;

} // namespace
} // namespace GameEngine::VoxelWorld
