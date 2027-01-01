// Adapted from xikhar/shadeland, MIT, Copyright 2026 Shikhar. See ../Licenses/LICENSE.txt.
#include "IslandRenderer.h"
#include "IslandData.h"
#include "IslandGround.h"
#include "IslandLight.h"
#include "IslandMeadow.h"
#include "IslandPatches.h"
#include "IslandRoutes.h"
#include "IslandShore.h"
#include "Logger/Logger.h"
#include "Rendering/Core/CommandList.h"
#include "Rendering/Core/DescriptorWriter.h"
#include <bit>
#include <glm/ext/matrix_clip_space.hpp>
#include <glm/ext/matrix_transform.hpp>
#include <glm/gtc/type_ptr.hpp>
#include <map>
#include <nlohmann/json.hpp>
#include <set>

namespace GameEngine::Shadeland
{
namespace
{
using namespace Rendering;
using namespace Rendering::RenderGraph;
using Json = nlohmann::json;
bool UploadTextureBytes(Rendering::RenderGraph::RGFrame& frame,
                        const char* passName,
                        Rendering::TextureHandle handle,
                        const char* importName,
                        const std::uint8_t* data,
                        std::uint32_t width,
                        std::uint32_t height,
                        std::uint32_t bytesPerPixel,
                        const TextureDesc& desc, bool initialized,
                        Rendering::RenderGraph::RGTexture& outRgTex)
{
    if (!handle.IsValid() || !data || width == 0u || height == 0u || bytesPerPixel == 0u)
        return false;

    const std::uint32_t srcPitch = width * bytesPerPixel;
    const std::uint32_t rowPitch = (srcPitch + 255u) & ~255u;
    const std::size_t totalBytes = static_cast<std::size_t>(rowPitch) * height;
    const auto upload = frame.AllocUpload(totalBytes, 256u);
    if (!upload.Valid())
        return false;

    auto* dst = static_cast<std::uint8_t*>(upload.Ptr);
    if (rowPitch == srcPitch)
    {
        std::memcpy(dst, data, totalBytes);
    }
    else
    {
        for (std::uint32_t y = 0; y < height; ++y)
        {
            std::memcpy(dst + static_cast<std::size_t>(y) * rowPitch,
                        data + static_cast<std::size_t>(y) * srcPitch,
                        srcPitch);
        }
    }

    outRgTex = frame.ImportExternalTexture(
        importName, handle,
        initialized ? Rendering::ResourceState::ShaderResource : Rendering::ResourceState::Undefined,
        static_cast<TextureFormat>(desc.format), desc.mipLevels);
    if (!outRgTex.IsValid())
        return false;

    frame.AddPass(
        passName,
        Rendering::PassPhase::kEarlySetup,
        [outRgTex](Rendering::RenderGraph::RGPassBuilder& p)
        {
            p.Write(outRgTex, Rendering::RenderGraph::RGTextureWrite::CopyDst);
        },
        [outRgTex, upload, width, height, rowPitch](Rendering::RenderGraph::RGContext& ctx)
        {
            if (!ctx.Cmd)
                return;
            ctx.Cmd->CopyBufferToTextureSubresource(
                upload.Buffer, ctx.GetTexture(outRgTex), 0u, 0u, width, height,
                upload.Offset, rowPitch, 1u, 0u, 0u, 0u, Rendering::ResourceState::CopyDest);
        });
    return true;
}

struct Image
{
    TextureHandle Handle{};
    SamplerHandle Sampler{};
    TextureDesc Desc{};
    int Resolve = -1;
    bool Depth = false;
    bool Screen = false;
    std::vector<uint8_t> Initial;
};
struct VertexStream
{
    uint32_t Slot;
    BufferHandle Buffer;
    std::vector<float> Data{};
    uint32_t Size = 0;
    BufferHandle Edited{};
    std::array<BufferHandle, IDevice::kMaxSupportedFramesInFlight> Dynamic{};

    std::array<size_t, IDevice::kMaxSupportedFramesInFlight> Capacity{};
    void Upload(IDevice& device, uint32_t slot, std::span<const float> data)
    {
        auto& handle = Dynamic.at(slot);
        if (data.empty())
            return;
        if (handle.IsValid() && Capacity[slot] < data.size_bytes())
        {
            device.DestroyBuffer(handle);
            handle = {};
        }
        if (!handle.IsValid())
        {
            BufferDesc desc{};
            desc.usage = static_cast<uint32_t>(BufferUsage::Vertex);
            desc.memoryUsage = BufferMemoryUsage::Upload;
            desc.flags = BufferCreateFlags::FrameSlotted;
            desc.debugName = "Island dynamic instances";
            desc.size = Capacity[slot] = std::bit_ceil(data.size_bytes());
            handle = device.CreateBuffer(desc);
            if (!handle.IsValid())
                throw std::runtime_error("Cannot allocate island dynamic instances");
        }
        device.UpdateBuffer(handle, 0, data.size_bytes(), data.data());
    }

    BufferHandle Active(uint32_t slot) const
    {
        if (Dynamic[slot].IsValid())
            return Dynamic[slot];
        return Edited.IsValid() ? Edited : Buffer;
    }
};
struct Material
{
    GraphicsPipelineDesc Pipeline{};
    DescriptorSetDesc Set{};
};
struct Batch
{
    std::string Name;
    GraphicsPipelineId Pipeline{};
    const Material* Shader = nullptr;
    std::vector<VertexStream> Vertices;
    BufferHandle Index{};
    IndexType Type = IndexType::Uint16;
    uint32_t Count = 0, Instances = 0;
    std::vector<std::pair<uint32_t, int>> Textures;
    std::vector<uint8_t> Constants;
    std::vector<int> Props;
    uint32_t OriginalCount = 0;
    int Vegetation = -1, Patch = -1;
};
struct Layer
{
    std::string Name;
    std::vector<int> Colors;
    int Depth = -1;
    int Mips = -1;
    uint32_t Level = 0;
    int Source = -1, Destination = -1;
    RGAttachmentOps ColorOps{}, DepthOps{};
    std::set<int> Reads;
    std::vector<Batch> Batches;
};
TextureFormat FormatOf(const std::string& value)
{
    static const std::map<std::string, TextureFormat> formats{
        {"R8", TextureFormat::R8_UNORM}, {"RG8", TextureFormat::R8G8_UNORM}, {"RGBA8", TextureFormat::RGBA8_UNORM}, {"RGBA16F", TextureFormat::R16G16B16A16_FLOAT}, {"R16F", TextureFormat::R16_FLOAT}, {"R32F", TextureFormat::R32_FLOAT}, {"RG32F", TextureFormat::R32G32_FLOAT}, {"RGBA32F", TextureFormat::R32G32B32A32_FLOAT}, {"DEPTH_COMPONENT32F", TextureFormat::D32_FLOAT}, {"Display", TextureFormat::RGBA8_SRGB}};
    return formats.at(value);
}
BlendFactor Factor(const Json& name)
{
    if (name == "ZERO")
        return BlendFactor::Zero;
    if (name == "ONE")
        return BlendFactor::One;
    if (name == "DST_ALPHA")
        return BlendFactor::DstAlpha;
    if (name == "DST_COLOR")
        return BlendFactor::DstColor;
    if (name == "SRC_ALPHA")
        return BlendFactor::SrcAlpha;
    return BlendFactor::OneMinusSrcAlpha;
}
BlendOp Equation(const Json& value)
{
    return value == "MAX" ? BlendOp::Max : value == "FUNC_REVERSE_SUBTRACT" ? BlendOp::ReverseSubtract
                                                                            : BlendOp::Add;
}
glm::vec3 Vector(const Json& a)
{
    return {a.at(0).get<float>(), a.at(1).get<float>(), a.at(2).get<float>()};
}
} // namespace

struct IslandRenderer::Resources
{
    IDevice& Device;
    std::vector<Image> Images;
    std::map<std::string, Material> Materials;
    std::vector<Layer> Layers;
    std::map<size_t, BufferHandle> Buffers;
    IslandGround Ground;
    World::Cascades Falls;
    bool SpringBanksVisible = false;
    World::Field Lakes;
    float Fill = -1;
    uint64_t WaterRevision = 0;
    std::array<uint64_t, IDevice::kMaxSupportedFramesInFlight> WaterUploaded{};
    World::Meadow Meadow;
    World::ShoreAccess Access;
    World::Ripples Ripples;
    int AccessIndex = -1, RippleFront = -1, RippleBack = -1;
    World::Patches Patches;
    int HeightIndex = -1, CoverIndex = -1;
    size_t FieldStart = 0;
    struct FishData : World::FishRoute
    {
        std::vector<double> Habits;
        double Speed, Phase, Start, Visibility;
        bool Fixed;
    };
    std::vector<FishData> Schools;
    std::vector<World::FishRoute> OriginalRoutes;
    std::vector<glm::vec3> Boulders;
    uint32_t FishSeed = 0;
    double PreviousTime = 0;
    std::array<std::vector<float>, 3> Swimming;

    void SettleSchools(bool dirty, double time)
    {
        const uint32_t habitatSeed = Ground.Seed + (Ground.Alpine ? 1000000 : 0);
        const bool changed = habitatSeed != FishSeed;
        World::Lagoon lagoon{Ground.Surface(), Boulders};
        const double dt = changed ? 0 : std::max(0., time - PreviousTime);
        PreviousTime = time;
        FishSeed = habitatSeed;
        bool planned = false;
        uint32_t id = 0;
        for (size_t i = 0; i < Schools.size(); ++i)
        {
            auto& g = Schools[i];
            if (g.Fixed)
                continue;
            if (changed)
            {
                static_cast<World::FishRoute&>(g) = OriginalRoutes[i];
                if (FishSeed != 1)
                    g.Path.clear();
                g.Visibility = 1;
            }
            if (dirty || changed)
                g.Search = g.Blocked = !lagoon.Clear(g);
            if (g.Blocked)
            {
                g.Visibility = dt > 0 ? std::max(0., g.Visibility - .8 * dt) : 0;
                if (g.Visibility == 0 && g.Search && (!planned || !dt))
                {
                    std::vector<glm::dvec2> occupied;
                    for (const auto& other : Schools)
                        if (!other.Fixed && &other != &g && !other.Path.empty())
                            occupied.push_back(other.Center);
                    g.Search = false;
                    planned = true;
                    g.Blocked = !lagoon.Plan(g, FishSeed, id, occupied);
                    if (!g.Blocked && !dt)
                        g.Visibility = 1;
                }
            }
            else
                g.Visibility = dt > 0 ? std::min(1., g.Visibility + .5 * dt) : 1;
            ++id;
        }
    }
    struct Prop
    {
        std::string Kind;
        float X, Z, Size;
        float ShapeHeight, High;
        int Variant;
        float Squash;
        bool Traced;
    };
    struct Placement
    {
        int Source;
        float X, Z, Size, Yaw;
        bool Visible = true;
        const World::CliffRock* Cliff = nullptr;
        float Hue = -1, Squash = 0;
        bool Dark = false;
    };
    std::vector<Prop> Props;
    std::map<std::string, std::vector<int>> Variants;
    using Position = std::pair<float, float>;
    std::map<Position, int> PropIds;
    int DepthIndex = -1, InfoIndex = -1, SurfaceIndex = -1;
    size_t DynamicStart = 0;
    bool Ready = false;
    explicit Resources(IDevice& device) : Device(device) {}
    ~Resources()
    {
        for (auto& image : Images)
        {
            if (image.Handle.IsValid())
                Device.DestroyTexture(image.Handle);
            if (image.Sampler.IsValid())
                Device.DestroySampler(image.Sampler);
        }
        for (auto& layer : Layers)
            for (auto& batch : layer.Batches)
                for (auto& stream : batch.Vertices)
                {
                    if (stream.Edited.IsValid())
                        Device.DestroyBuffer(stream.Edited);
                    for (auto handle : stream.Dynamic)
                        if (handle.IsValid())
                            Device.DestroyBuffer(handle);
                }
        for (auto& [offset, buffer] : Buffers)
            if (buffer.IsValid())
                Device.DestroyBuffer(buffer);
    }

    // The same prop participates in several batches (shadow, footprint, wood, foliage).
    // Link all of them to the same source, including variants with distinct materials.
    void IndexProps(Batch& batch)
    {
        const auto& name = batch.Name;
        if (!name.starts_with("trees-") && !name.starts_with("palms") &&
            !name.starts_with("beach") && !name.starts_with("rocks"))
            return;
        auto place = std::ranges::find(batch.Vertices, 8u, &VertexStream::Slot);
        if (place == batch.Vertices.end() || place->Size != 4)
            return;
        for (const auto& stream : batch.Vertices)
            if (stream.Size && stream.Data.size() != size_t(stream.Size) * batch.Instances)
                throw std::runtime_error("Incorrect instance count in " + name);
        batch.OriginalCount = batch.Instances;
        for (uint32_t i = 0; i < batch.Instances; ++i)
        {
            const auto* row = place->Data.data() + 4 * i;
            const auto found = PropIds.find({row[0], row[name == "rocks-stain" ? 1 : 2]});
            const int id = found == PropIds.end() ? -1 : found->second;
            batch.Props.push_back(id);
            if (id >= 0 && (name == "trees-solid" || name == "palms" || name == "rocks" || name == "beach"))
                Variants[Props[id].Kind].push_back(id);
        }
    }

    void UpdateProps()
    {
        std::vector<bool> visible(Props.size(), Ground.Authored());
        const auto soil = Ground.Surface();
        const auto covered = [&](const std::string& kind, float x, float z, bool natural)
        {
            if (kind != "palm" && kind != "tree" && kind != "bush" && kind != "plant")
                return false;
            return Ground.Height(x, z) < Ground.SavedTide + (natural ? .35f : .15f) || (natural && soil.rockAt(x, z) > .6);
        };
        if (Ground.Authored())
            for (size_t i = 0; i < Props.size(); ++i)
                visible[i] = Props[i].Kind != "slab" && !covered(Props[i].Kind, Props[i].X, Props[i].Z, true);
        std::vector<Placement> placed;
        for (const auto& op : Ground.Objects)
        {
            const float x = op.at("x"), z = op.at("z");
            const auto kind = op.at("tool").get<std::string>();
            if (kind == "erase")
            {
                const auto type = op.value("type", "");
                const float radius = op.at("radius");
                const auto erase = [&](const Prop& source, float px, float pz)
                {
                    return (type.empty() || type == source.Kind) &&
                           (px - x) * (px - x) + (pz - z) * (pz - z) < radius * radius;
                };
                for (size_t i = 0; i < Props.size(); ++i)
                    if (erase(Props[i], Props[i].X, Props[i].Z))
                        visible[i] = false;
                for (auto& item : placed)
                    if (erase(Props[item.Source], item.X, item.Z))
                        item.Visible = false;
                continue;
            }
            if (covered(kind, x, z, op.value("natural", false)))
                continue;
            if (!Variants.contains(kind))
                throw std::runtime_error("Missing native island prop " + kind);
            const auto& variants = Variants.at(kind);
            const float yaw = op.value("lean", op.at("yaw").get<float>());
            const size_t index = size_t(std::abs(x * 13 + z * 31 + yaw * 97)) % variants.size();
            int source = variants[index];
            const int shape = op.value("variant", 0);
            const float size = op.at("scale");
            if (kind == "rock" || shape)
            {
                for (size_t n = 0; n < variants.size(); n++)
                {
                    int id = variants[(index + n) % variants.size()];
                    const auto& candidate = Props[id];
                    if (candidate.Traced || candidate.Variant != shape)
                        continue;
                    if (kind == "rock" && ((candidate.Size < .9f) != (size < .9f)))
                        continue;
                    source = id;
                    break;
                }
            }
            auto& item = placed.emplace_back(Placement{source, x, z, size, yaw});
            item.Hue = op.value("tint", -1.f);
            item.Squash = op.value("squash", 0.f);
            item.Dark = op.value("dark", false);
        }
        if (SpringBanksVisible)
        {
            const auto& rocks = Variants.at("rock");
            const auto bank = [&](glm::dvec2 p, double size, double height, double yaw)
            {
                if (Ground.Height(p.x, p.y) <= Ground.SavedTide || soil.beachAt(p.x, p.y))
                    return;
                const size_t start = size_t(std::abs(p.x * 13 + p.y * 31 + yaw * 97)) % rocks.size();
                for (size_t i = 0; i < rocks.size(); ++i)
                {
                    const auto id = rocks[(start + i) % rocks.size()];
                    const auto& rock = Props[id];
                    if (rock.Traced || (rock.Size < .9f) != (size < .9))
                        continue;
                    auto& item = placed.emplace_back(Placement{id, float(p.x), float(p.y), float(size), float(yaw)});
                    item.Squash = float(height);
                    item.Dark = true;
                    break;
                }
            };
            const auto plant = [&](glm::dvec2 p, double size, double yaw, bool bush)
            {
                if (Ground.Height(p.x, p.y) <= Ground.SavedTide + .15 || soil.beachAt(p.x, p.y))
                    return;
                const auto& variants = Variants.at(bush ? "bush" : "plant");
                const size_t index = size_t(std::abs(p.x * 13 + p.y * 31 + yaw * 97)) % variants.size();
                placed.push_back({variants[index], float(p.x), float(p.y), float(size), float(yaw)});
            };
            for (const auto& stream : Ground.Streams)
            {
                stream.SpringBanks(bank);
                stream.SpringPlants(plant);
            }
        }
        // Keep authored rows byte-for-byte for unchanged faces. Generated
        // cliffs reuse the same mesh pool with a new slope and footprint.
        for (const auto& rock : Ground.Cliffs)
        {
            auto original = PropIds.find({float(rock.x + std::sin(rock.yaw) * rock.out), float(rock.z + std::cos(rock.yaw) * rock.out)});
            if (Ground.Authored() && original != PropIds.end())
            {
                const auto& prop = Props[original->second];
                if (prop.Kind == "slab" && prop.Size == float(rock.scale) && prop.High == float(rock.high) && Ground.Height(prop.X, prop.Z) == Ground.BaseHeight(prop.X, prop.Z))
                {
                    visible[original->second] = true;
                    continue;
                }
            }
            auto& choices = Variants.at("slab");
            size_t start = size_t(std::abs(rock.x * 13 + rock.z * 31 + rock.yaw * 97)) % choices.size();
            for (size_t n = 0; n < choices.size(); n++)
            {
                int source = choices[(start + n) % choices.size()];
                const auto& prop = Props[source];
                if ((prop.High > 0) != (rock.high > 0) || (!rock.high && (prop.Size < .9f) != (rock.scale < .9)))
                    continue;
                placed.push_back({source, float(rock.x), float(rock.z), float(rock.scale), float(rock.yaw), true, &rock});
                break;
            }
        }
        Boulders.clear();
        const auto obstacle = [&](const std::string& kind, float x, float z, float scale)
        {
            if (scale <= .8f || (kind != "rock" && kind != "stack" && kind != "slab"))
                return;
            const float h = Ground.Height(x, z) - Ground.SavedTide;
            if (h < 0 && h + scale * .5f > -.6f)
                Boulders.emplace_back(x, z, scale * .5f + .6f);
        };
        for (size_t i = 0; i < Props.size(); ++i)
            if (visible[i])
                obstacle(Props[i].Kind, Props[i].X, Props[i].Z, Props[i].Size);
        for (const auto& item : placed)
            if (item.Visible)
                obstacle(Props[item.Source].Kind, item.X, item.Z, item.Size);
        std::vector<std::vector<const Placement*>> additions(Props.size());
        for (const auto& item : placed)
            if (item.Visible)
                additions[item.Source].push_back(&item);
        for (auto& layer : Layers)
            for (auto& batch : layer.Batches)
            {
                if (batch.Props.empty())
                    continue;
                struct Row
                {
                    uint32_t Index;
                    const Placement* Item;
                };
                std::vector<Row> rows;
                for (uint32_t i = 0; i < batch.OriginalCount; ++i)
                {
                    const int id = batch.Props[i];
                    if (id < 0 ? Ground.Authored() : visible[id])
                        rows.push_back({i, nullptr});
                    if (id >= 0)
                        for (auto item : additions[id])
                            rows.push_back({i, item});
                }
                batch.Instances = static_cast<uint32_t>(rows.size());
                const bool stain = batch.Name == "rocks-stain";
                const bool rock = batch.Name.starts_with("rocks");
                const bool tree = batch.Name.starts_with("trees-");
                for (auto& stream : batch.Vertices)
                {
                    if (!stream.Size || rows.empty())
                        continue;
                    std::vector<float> output;
                    output.reserve(rows.size() * stream.Size);
                    for (const auto& [index, item] : rows)
                    {
                        const auto* data = stream.Data.data() + index * stream.Size;
                        output.insert(output.end(), data, data + stream.Size);
                        auto* row = output.data() + output.size() - stream.Size;
                        const int id = batch.Props[index];
                        if (id < 0)
                            continue;
                        const auto& prop = Props[id];
                        if (!item)
                        {
                            if (!stain && (stream.Slot == 8 || (tree && stream.Slot == 10)))
                                row[1] += Ground.Height(prop.X, prop.Z) - Ground.BaseHeight(prop.X, prop.Z);
                            continue;
                        }
                        const float scale = item->Size / prop.Size;
                        const float y = item->Cliff ? float(item->Cliff->y) : Ground.Height(item->X, item->Z);
                        if (rock && !stain && item->Cliff && item->Cliff->high)
                        {
                            const auto& cliff = *item->Cliff;
                            const float size = item->Size;
                            if (stream.Slot == 8)
                            {
                                row[0] = static_cast<float>(cliff.x + std::sin(cliff.yaw) * cliff.out);
                                row[1] = y;
                                row[2] = static_cast<float>(cliff.z + std::cos(cliff.yaw) * cliff.out);
                            }
                            else if (stream.Slot == 9)
                            {
                                row[2] = static_cast<float>(cliff.run / (size * prop.ShapeHeight));
                                row[3] = static_cast<float>(cliff.skew * size / cliff.high);
                            }
                            else if (stream.Slot == 10)
                            {
                                row[0] = row[2] = size;
                                row[1] = static_cast<float>(cliff.high / prop.ShapeHeight);
                            }
                            else if (stream.Slot == 11)
                            {
                                row[0] = static_cast<float>(std::cos(cliff.yaw));
                                row[1] = static_cast<float>(std::sin(cliff.yaw));
                                row[3] = size;
                            }
                            continue;
                        }
                        if (stream.Slot == 8)
                        {
                            if (stain)
                            {
                                row[0] = item->X;
                                row[1] = item->Z;
                                row[2] *= scale;
                                row[3] *= scale;
                            }
                            else
                            {
                                row[0] = item->X;
                                row[1] = y;
                                row[2] = item->Z;
                                if (!rock)
                                    row[3] *= scale;
                            }
                        }
                        if (stream.Slot == 9 && !rock)
                            row[0] = item->Yaw;
                        if (stream.Slot == 9 && tree && item->Hue >= 0)
                            row[1] = item->Hue;
                        if (stream.Slot == 9 && rock && !stain && prop.Kind != "stack")
                        {
                            const float x = item->X, z = item->Z, e = std::clamp(item->Size * .4f, .25f, 2.f);
                            const auto normal = glm::normalize(glm::vec3(Ground.Height(x - e, z) - Ground.Height(x + e, z), 2 * e, Ground.Height(x, z - e) - Ground.Height(x, z + e)));
                            const auto up = glm::normalize(glm::mix(glm::vec3(0, 1, 0), normal, .6f));
                            const float len = std::sqrt(2 + 2 * up.y);
                            row[0] = up.z / len;
                            row[1] = -up.x / len;
                        }
                        if (stream.Slot == 9 && stain)
                            row[0] *= scale;
                        if (stream.Slot == 10 && tree)
                        {
                            row[0] = item->X;
                            row[1] = y + item->Size * .55f;
                            row[2] = item->Z;
                        }
                        if (stream.Slot == 11 && tree)
                            row[2] *= scale;
                        if (stream.Slot == 10 && rock)
                            for (int i = 0; i < 3; ++i)
                                row[i] *= scale;
                        if (stream.Slot == 10 && rock && prop.Kind == "rock")
                        {
                            row[1] = item->Squash > 0 ? item->Squash * item->Size / prop.ShapeHeight : item->Size;
                            const float dry = std::floor(row[3] / 16);
                            row[3] = 16 * dry + (item->Squash > 0 ? (item->Dark ? 7 : 0) : dry);
                        }
                        if (stream.Slot == 11 && rock)
                        {
                            row[0] = std::cos(item->Yaw);
                            row[1] = std::sin(item->Yaw);
                            row[3] *= scale;
                        }
                    }
                    if (stream.Edited.IsValid())
                        Device.DestroyBuffer(stream.Edited);
                    stream.Edited = {};
                    if (output == stream.Data)
                        continue;
                    BufferDesc desc{};
                    desc.usage = static_cast<uint32_t>(BufferUsage::Vertex);
                    desc.memoryUsage = BufferMemoryUsage::Upload;
                    desc.size = output.size() * sizeof(float);
                    desc.debugName = "Island edited instances";
                    stream.Edited = Device.CreateBuffer(desc);
                    if (!stream.Edited.IsValid())
                        throw std::runtime_error("Cannot allocate island instances");
                    Device.UpdateBuffer(stream.Edited, 0, desc.size, output.data());
                }
            }
    }

    void Load()
    {
        std::string description;
        std::vector<uint8_t> bytes;
        LoadIslandData(description, bytes);
        auto data = Json::parse(description);
        const auto block = [&](const Json& range)
        {
            const size_t start = range.at(0), length = range.at(1);
            if (start > bytes.size() || length > bytes.size() - start)
                throw std::runtime_error("Invalid island asset range");
            return std::vector<uint8_t>(bytes.begin() + start, bytes.begin() + start + length);
        };
        const auto buffer = [&](const Json& range, BufferUsage usage)
        {
            const size_t start = range.at(0);
            auto& handle = Buffers[start];
            if (handle.IsValid())
                return handle;
            const auto part = block(range);
            BufferDesc desc{};
            desc.usage = static_cast<uint32_t>(usage);
            desc.memoryUsage = BufferMemoryUsage::Upload;
            desc.size = part.size();
            desc.debugName = "Island geometry";
            handle = Device.CreateBuffer(desc);
            if (!handle.IsValid())
                throw std::runtime_error("Island geometry allocation failed");
            Device.UpdateBuffer(handle, 0, part.size(), part.data());
            return handle;
        };
        auto copyField = [&](auto& dest, const Json& range)
        {
            const auto part = block(range);
            if (part.size() % sizeof(dest[0]))
                throw std::runtime_error("Invalid island field");
            dest.resize(part.size() / sizeof(dest[0]));
            std::memcpy(dest.data(), part.data(), part.size());
        };
        for (const auto& item : data.at("scatter"))
        {
            Prop prop{item.at(0), item.at(1), item.at(2), item.at(3), item.at(6), item.at(7), item.at(8), item.at(9), item.at(10)};
            if (!(prop.Size > 0))
                throw std::runtime_error("Invalid prop size");
            PropIds.emplace(Position{item.at(4), item.at(5)}, static_cast<int>(Props.size()));
            Props.push_back(std::move(prop));
        }
        HeightIndex = data.at("height");
        CoverIndex = data.at("cover");
        AccessIndex = data.at("access");
        RippleFront = data.at("rippleFront");
        RippleBack = data.at("rippleBack");
        FieldStart = data.at("fields");
        copyField(Ground.Base, data["textures"].at(HeightIndex).at("range"));
        copyField(Ground.BasePaint, data["textures"].at(CoverIndex).at("range"));
        if (Ground.Base.size() != 1024 * 1024 || Ground.BasePaint.size() != 512 * 512 * 4)
            throw std::runtime_error("Invalid island dimensions");
        Ground.Reset();
        size_t fish = 0;
        for (auto& school : data.at("schools"))
        {
            auto& g = Schools.emplace_back();
            copyField(g.Path, school.at("path"));
            copyField(g.Bend, school.at("bend"));
            copyField(g.Habits, school.at("habits"));
            g.Length = school.at("length");
            g.Speed = school.at("speed");
            g.Phase = school.at("phase");
            g.Start = school.at("start");
            g.Visibility = school.at("visibility");
            g.Fixed = school.at("fixed").get<int>() != 0;
            if (g.Path.size() != 2 * School::Samples || g.Bend.size() != School::Samples || g.Habits.size() % School::Fields || g.Length <= 0)
                throw std::runtime_error("Invalid island fish path");
            for (int i = 0; i < School::Samples; i++)
                g.Center += glm::dvec2(g.Path[2 * i], g.Path[2 * i + 1]) / double(School::Samples);
            OriginalRoutes.push_back(g);
            fish += g.Habits.size() / School::Fields;
        }
        Swimming[0].resize(fish * 4);
        Swimming[1].resize(fish * 4);
        Swimming[2].resize(fish * 2);
        DepthIndex = data.at("depth");
        InfoIndex = data.at("info");
        SurfaceIndex = data.at("surfaceInfo");
        for (const auto& source : data.at("textures"))
        {
            auto& image = Images.emplace_back();
            auto& desc = image.Desc;
            desc.width = source.at("w");
            desc.height = source.at("h");
            desc.depth = desc.arrayLayers = 1;
            desc.sampleCount = source.value("samples", 1u);
            desc.mipLevels = source.value("levels", 1u);
            image.Resolve = source.value("resolve", -1);
            image.Screen = source.value("screen", false);
            const auto format = FormatOf(source.value("internal", "Display"));
            image.Depth = format == TextureFormat::D32_FLOAT;
            desc.format = static_cast<uint32_t>(format);
            desc.usage = static_cast<uint32_t>((image.Depth ? TextureUsage::DepthStencil : TextureUsage::RenderTarget) |
                                               TextureUsage::ShaderResource | TextureUsage::TransferSrc | TextureUsage::TransferDst);
            desc.debugName = "Island texture";
            if (source.contains("range"))
                image.Initial = block(source.at("range"));
            auto sampler = source.value("TEXTURE_WRAP_S", "") == "REPEAT" ? SamplerDesc::MaterialLinearRepeat()
                                                                          : SamplerDesc::MaterialLinearClamp();
            if (source.value("TEXTURE_MAG_FILTER", "") == "NEAREST")
                sampler.minFilter = sampler.magFilter = sampler.mipFilter = 0;
            if (source.contains("TEXTURE_COMPARE_MODE"))
            {
                sampler.compareEnable = true;
                sampler.compareOp = CompareOp::LessOrEqual;
            }
            sampler.maxLod = float(source.value("TEXTURE_MAX_LEVEL", desc.mipLevels - 1));
            image.Sampler = Device.CreateSampler(sampler);
        }
        // The sleeping ocean still binds a valid initial front buffer.
        auto& ripple = Images.at(RippleFront);
        ripple.Initial.assign(size_t(ripple.Desc.width) * ripple.Desc.height * (ripple.Desc.format == uint32_t(TextureFormat::R32G32_FLOAT) ? 8 : 4), 0);
        for (const auto& [name, source] : data.at("programs").items())
        {
            auto& material = Materials[name];
            material.Set.transient = true;
            auto& gd = material.Pipeline;
            gd.VertexShader = std::make_shared<std::vector<uint8_t>>(block(source.at("vert")));
            gd.PixelShader = std::make_shared<std::vector<uint8_t>>(block(source.at("frag")));
            for (const auto& binding : source.at("layout"))
            {
                const uint32_t slot = binding[0], stages = binding[1];
                material.Set.layout.bindings.push_back({slot, slot < 2 ? DescriptorType::UniformBuffer : DescriptorType::CombinedImageSampler,
                                                        1u, (stages & 1 ? kShaderStageVertex : 0u) | (stages & 2 ? kShaderStageFragment : 0u)});
            }
            gd.DescriptorSetLayouts.push_back(Device.InternDescriptorSetLayout(material.Set.layout));
            gd.DebugName = name;
            gd.DynamicState = DynamicStateInfo{{DynamicState::Viewport, DynamicState::Scissor}};
        }
        // The native graph owns the ordering and resolve of the world surfaces.
        auto& passes = data.at("passes");
        auto ink = passes.back();
        passes.erase(passes.end() - 1);
        auto edges = passes.back();
        passes.erase(passes.end() - 1);
        auto& opaque = data.at("opaque");
        passes.push_back(opaque);
        auto resolve = data.at("final");
        resolve["colors"] = {data.at("paint"), data.at("info")};
        resolve["depth"] = data.at("opaqueDepth");
        resolve["clearDepth"] = true;
        resolve["clear"] = {0, 0, 0, 0};
        auto& material = resolve.at("draws")[0];
        material["name"] = "island-resolve";
        material["textures"] = {{2, opaque.at("colors")[0]}, {3, opaque.at("colors")[1]}, {4, opaque.at("depth")}};
        passes.push_back(std::move(resolve));
        passes.push_back(std::move(edges));
        passes.push_back(std::move(ink));
        passes.push_back({{"copy", {data.at("scene"), data.at("composite")}}});
        passes.push_back({{"copy", {data.at("opaqueDepth"), data.at("depth")}}});
        passes.push_back({{"copy", {InfoIndex, SurfaceIndex}}});
        passes.push_back(data.at("ocean"));
        for (const auto& pass : data.at("inland"))
            passes.push_back(pass);
        passes.push_back(data.at("cursor"));
        passes.push_back(data.at("final"));
        int blade = 2, flower = 8, herb = 14, terrain = 0, shadow = 3;
        for (const auto& source : passes)
        {
            auto& layer = Layers.emplace_back();
            if (source.contains("copy"))
            {
                layer.Source = source["copy"][0];
                layer.Destination = source["copy"][1];
                continue;
            }
            if (source.contains("mips"))
            {
                layer.Mips = source["mips"];
                continue;
            }
            layer.Level = source.value("mip", 0u);
            layer.Depth = source["depth"];
            layer.Colors = source["colors"].get<std::vector<int>>();
            for (const int image : layer.Colors)
                if (layer.Level >= Images.at(image).Desc.mipLevels)
                    throw std::runtime_error("Invalid island render target mip " + std::to_string(layer.Level) +
                                             " for texture " + std::to_string(image));
            if (source.contains("clear"))
            {
                const auto& c = source["clear"];
                layer.ColorOps.Load = RGLoadOp::Clear;
                layer.ColorOps.Clear.Color = ColorLinear(c[0], c[1], c[2], c[3]);
            }
            if (source.value("clearDepth", false))
            {
                layer.DepthOps.Load = RGLoadOp::Clear;
                layer.DepthOps.Clear.Depth = 1;
            }
            for (const auto& item : source["draws"])
            {
                const auto name = item.at("name").get<std::string>();
                if (name == "caustic-tile")
                    DynamicStart = Layers.size() - 1;
                if (layer.Name.empty())
                    layer.Name = "Island." + name;
                const auto& mesh = data.at("meshes").at(item["mesh"].get<size_t>());
                auto& batch = layer.Batches.emplace_back();
                batch.Name = name;
                if (name == "grass-place")
                    batch.Vegetation = 0;
                if (name == "grass-blades")
                    batch.Vegetation = blade++;
                if (name == "grass-flowers")
                    batch.Vegetation = flower++;
                if (name == "grass-herbs")
                    batch.Vegetation = herb++;
                if (name == "grass-shadow")
                    batch.Vegetation = 17;
                if (name == "grass-stain")
                    batch.Vegetation = 18;
                if (name == "terrain")
                    batch.Patch = terrain++;
                if (name == "terrain-shadow")
                    batch.Patch = shadow++;
                batch.Shader = &Materials.at(name);
                auto gd = batch.Shader->Pipeline;
                batch.Count = mesh.at("count");
                batch.Instances = mesh.at("instances");
                if (mesh.contains("indices"))
                {
                    batch.Index = buffer(mesh.at("indices"), BufferUsage::Index);
                    batch.Type = mesh.at("wide").get<bool>() ? IndexType::Uint32 : IndexType::Uint16;
                }
                if (mesh.value("strip", false))
                    gd.Topology = PrimitiveTopology::TriangleStrip;
                if (mesh.value("points", false))
                    gd.Topology = PrimitiveTopology::PointList;
                for (const auto& attr : mesh.at("attributes"))
                {
                    const uint32_t slot = attr["location"], size = attr["size"];
                    const auto fmt = size == 4 ? Format::R32G32B32A32_FLOAT : size == 3 ? Format::R32G32B32_FLOAT
                                                                                        : Format::R32G32_FLOAT;
                    batch.Vertices.push_back({slot, buffer(attr["range"], BufferUsage::Vertex)});
                    if (attr["divisor"].get<uint32_t>())
                    {
                        auto& stream = batch.Vertices.back();
                        stream.Size = size;
                        copyField(stream.Data, attr.at("range"));
                    }
                    gd.VertexBindings.push_back({slot, size * 4, attr["divisor"].get<uint32_t>()});
                    gd.VertexAttributes.push_back({slot, slot, fmt, 0});
                }
                IndexProps(batch);
                for (const auto& binding : item["textures"])
                {
                    const int index = binding[1];
                    layer.Reads.insert(index);
                    batch.Textures.emplace_back(binding[0].get<uint32_t>(), index);
                }
                if (item.contains("params"))
                    batch.Constants = block(item.at("params"));
                const auto& state = item.at("raster");
                gd.Rasterization.frontFace = FrontFace::Clockwise;
                gd.Rasterization.cullMode = state["cull"] == "BACK" ? CullModeFlagBits::Back : state["cull"] == "FRONT" ? CullModeFlagBits::Front
                                                                                                                        : CullModeFlagBits::None;
                gd.DepthStencil.depthTestEnable = layer.Depth >= 0 && state["depth"] != "";
                gd.DepthStencil.depthWriteEnable = layer.Depth >= 0 && state["write"].get<bool>();
                gd.DepthStencil.depthCompareOp = state["depth"] == "ALWAYS" ? CompareOp::Always : state["depth"] == "LESS" ? CompareOp::Less
                                                                                              : state["depth"] == "EQUAL"  ? CompareOp::Equal
                                                                                                                           : CompareOp::LessOrEqual;
                if (!state["bias"].is_null())
                {
                    gd.Rasterization.depthBiasEnable = true;
                    gd.Rasterization.depthBiasSlopeFactor = state["bias"][0];
                    gd.Rasterization.depthBiasConstantFactor = state["bias"][1];
                }
                ColorBlendAttachmentState blend{};
                blend.colorWriteMask = state["mask"];
                if (!state["blend"].is_null())
                {
                    const auto& factors = state["blend"];
                    blend.blendEnable = true;
                    blend.srcColorBlendFactor = Factor(factors[0]);
                    blend.dstColorBlendFactor = Factor(factors[1]);
                    blend.srcAlphaBlendFactor = Factor(factors[2]);
                    blend.dstAlphaBlendFactor = Factor(factors[3]);
                    blend.colorBlendOp = Equation(state["equation"][0]);
                    blend.alphaBlendOp = Equation(state["equation"][1]);
                }
                gd.ColorBlend.attachments.assign(layer.Colors.size(), blend);
                batch.Pipeline = Device.InternGraphicsPipeline(std::move(gd));
            }
        }
        if (blade != 8 || flower != 14 || herb != 17 || terrain != 3 || shadow != 5)
            throw std::runtime_error("Incomplete native grass or terrain meshes");
        for (const auto* kind : {"tree", "palm", "rock", "stack", "plant", "bush", "shell", "driftwood", "pebble", "slab"})
            if (Variants[kind].empty())
                throw std::runtime_error(std::string("Missing island mesh for ") + kind);
        Logger::Log::Info("[Shadeland] Native island loaded {} shader pairs and {} mesh batches", Materials.size(), data["meshes"].size());
    }
};

IslandRenderer::IslandRenderer(IDevice& device) : m_Resources(std::make_shared<Resources>(device))
{
    m_Resources->Load();
}

IslandRenderer::~IslandRenderer() = default;

bool IslandRenderer::Render(RGFrame& graph, uint32_t width, uint32_t height, const Json& camera, const Json& settings,
                            float time, float beat, IslandOutput& output)
{
    const auto r = m_Resources;
    auto& ground = r->Ground;
    const bool ocean = settings.at("ocean"), sky = settings.at("sky");
    const bool banks = ocean && !ground.Streams.empty();
    const bool updateBanks = banks != r->SpringBanksVisible || (banks && ground.WaterDirty);
    r->SpringBanksVisible = banks;
    const bool dirty = updateBanks || ground.Dirty || ground.Tide != settings.at("tide").get<float>();
    if (dirty)
    {
        ground.SavedTide = settings.at("savedTide");
        if (updateBanks || ground.PropsDirty || ground.Tide != settings.at("tide").get<float>())
            r->UpdateProps();
        auto& heightData = r->Images[r->HeightIndex].Initial;
        std::memcpy(heightData.data(), ground.Heights.data(), heightData.size());
        r->Images[r->CoverIndex].Initial = ground.Paint;
    }
    const bool updateAccess = dirty && r->Access.Update(ground.Heights, ground.SavedTide, r->Images.at(r->AccessIndex).Initial);
    std::vector<RGTexture> textures(r->Images.size());
    for (size_t i = 0; i < textures.size(); ++i)
    {
        auto& image = r->Images[i];
        auto& desc = image.Desc;
        if (image.Screen && (desc.width != width || desc.height != height))
        {
            if (image.Handle.IsValid())
                r->Device.DestroyTexture(image.Handle);
            image.Handle = {};
            desc.width = width;
            desc.height = height;
        }
        const bool exists = image.Handle.IsValid();
        if (!exists)
            image.Handle = r->Device.CreateTexture(desc);
        if (!image.Handle.IsValid())
            throw std::runtime_error("Cannot allocate island texture " + std::to_string(i));
        if ((!r->Ready || (updateAccess && int(i) == r->AccessIndex) || (ground.Dirty && (int(i) == r->HeightIndex || int(i) == r->CoverIndex))) && !image.Initial.empty())
        {
            if (!UploadTextureBytes(graph, "Island.Field", image.Handle, "Island field", image.Initial.data(),
                                    desc.width, desc.height, static_cast<uint32_t>(image.Initial.size() / (desc.width * desc.height)), desc, exists, textures[i]))
                return false;
        }
        else
            textures[i] = graph.ImportExternalTexture("Island surface", image.Handle,
                                                      exists ? ResourceState::ShaderResource : ResourceState::Undefined, static_cast<TextureFormat>(desc.format), desc.mipLevels);
    }
    const int surface = ocean ? r->SurfaceIndex : r->InfoIndex;
    output.InfoTarget = textures.at(surface);
    output.Info = r->Images[surface].Handle;
    output.ColorTarget = textures.at(0);
    output.DepthTarget = textures.at(r->DepthIndex);
    output.Color = r->Images[0].Handle;
    output.Depth = r->Images[r->DepthIndex].Handle;
    const auto value = [&](const char* key)
    { return settings.at(key).get<float>(); };
    const auto eye = Vector(camera.at("eye")), fwd = Vector(camera.at("fwd"));
    const float nearPlane = camera.at("near"), farPlane = camera.at("far"), aspect = camera.at("aspect"), tangent = camera.at("tanHalf");
    // Build the rotation before applying translation. Adding a unit direction
    // to the eye and subtracting it again changed the sky rays during a dolly.
    const auto rotation = glm::lookAtRH(glm::vec3(0.f), fwd, Vector(camera.at("up")));
    const auto view = glm::translate(rotation, -eye);
    const auto proj = glm::perspectiveRH_NO(2.0f * std::atan(tangent), aspect, nearPlane, farPlane);
    ground.Eye = eye;
    ground.Forward = fwd;
    ground.Up = Vector(camera.at("up"));
    ground.Right = Vector(camera.at("right"));
    ground.Tangent = tangent;
    ground.Aspect = aspect;
    const auto wind = Vector(camera.at("wind"));
    ground.Bearing = glm::length(glm::vec2(wind)) > 0 ? std::atan2(wind.y, wind.x) : ground.BaseBearing;
    if (ground.WaterDirty || ground.Tide != value("tide") || r->Fill != value("lakes"))
    {
        r->Falls = {};
        for (const auto& path : ground.Streams)
            r->Falls.Append(path, [&](double x, double z)
                            { return ground.Height(x, z); }, value("savedTide"));
        // Settle lake basins once the streambed stroke is complete.
        if (ground.LakesDirty || ground.Tide != value("tide") || r->Fill != value("lakes"))
        {
            r->Fill = value("lakes");
            r->Lakes.clear();
            if (r->Fill > 0)
            {
                World::Drainage map(ground.Heights);
                map.Basins(ground.Paint);
                r->Lakes = map.Lakes(r->Fill);
            }
            ground.LakesDirty = false;
        }
        ++r->WaterRevision;
        ground.WaterDirty = false;
    }
    ground.Tide = value("tide");
    ground.SavedTide = value("savedTide");
    ground.Wild = value("wild");
    ground.Distance = std::max(.8f, ground.Intersect(fwd, 420));
    const float distance = ground.FocusDistance();
    const auto focus = eye + fwd * distance;
    const float radius = std::clamp(distance * .78f, 13.f, 150.f), texel = radius / 1024.f;
    const float az = glm::radians(value("sunAzimuth")), el = glm::radians(value("sunElevation"));
    const auto sun = camera.contains("sun") ? Vector(camera["sun"]) : glm::vec3(sin(az) * cos(el), sin(el), -cos(az) * cos(el));
    auto shadow = glm::lookAtRH(focus + sun * 200.f, focus, std::abs(sun.y) > .99f ? glm::vec3(0, 0, 1) : glm::vec3(0, 1, 0));
    for (int i = 0; i < 2; ++i)
        shadow[3][i] = std::round(shadow[3][i] / texel) * texel;
    glm::mat4 bias(.5f);
    bias[3] = {.5f, .5f, .5f, 1};
    const float low = 1 - glm::smoothstep(14.f, 46.f, glm::degrees(std::asin(std::clamp(sun.y, -1.f, 1.f))));
    const float zoom = glm::smoothstep(24.f, 170.f, distance);
    struct FrameData
    {
        glm::mat4 Matrices[5];
        glm::vec4 Fields[26];
    };
    static_assert(sizeof(FrameData) == 736);
    FrameData uniforms{{view, proj, proj * view, glm::inverse(proj * view), bias * glm::orthoRH_NO(-radius, radius, -radius, radius, 20.f, 400.f) * shadow},
                       {{eye, time}, {fwd, tangent}, {focus, distance}, {float(width), float(height), 1.f / width, 1.f / height}, {nearPlane, farPlane, aspect, 2 * distance * tangent / height}, {sun, texel}, {1.02f, 1 - .09f * low, .965f - .27f * low, 1}, {.7f - .06f * low, .72f - .08f * low, .88f - .04f * low, 1}, {Vector(camera.at("wind")), time * .9f}, {value("tide"), value("wavePeriod"), .3f * value("waveSize") * (1 + .7f * zoom), .42f * value("breakers") * value("waveSize")}, {beat, value("driftX"), value("driftZ"), float(ocean)}, {value("foam"), value("caustics"), value("clarity"), value("clouds")}, {value("ink"), value("wash"), value("grain"), zoom}, ground.Cursor, {256, 1.f / 256, 1024, -9.5f}}};
    const auto light = World::LightAt(value("hour"), value("rain"), value("mist"), time);
    std::copy_n(light.Tints, 10, uniforms.Fields + 15);
    uniforms.Fields[11].y *= light.Caustics;
    uniforms.Fields[25] = {value("snowLine"), value("highlands"), value("lakes"), float(ground.DuneStrokes > 0)};
    const auto frame = graph.AllocUpload(sizeof(uniforms), 256);
    if (!frame.Valid())
        return false;
    std::memcpy(frame.Ptr, &uniforms, sizeof(uniforms));
    if (dirty || !r->Ready)
    {
        const auto area = (!r->Ready || ground.Changed.x1 < ground.Changed.x0) ? World::Extent{0, 0, 1023, 1023} : ground.Changed;
        r->Meadow.Invalidate(area);
        r->Patches.Measure(ground.Heights, area);
    }
    r->Meadow.Gather(ground.Surface(), proj * view, eye, fwd, ground.Right, ground.Up, tangent, aspect);
    r->Patches.Gather(proj * view, focus, distance, false, ground.Tide);
    r->Patches.Gather(uniforms.Matrices[4], focus, distance, true, ground.Tide);
    r->SettleSchools(dirty, time);
    size_t first = 0;
    for (auto& g : r->Schools)
    {
        if (!ocean || (g.Fixed && !ground.Authored()) || g.Path.empty() || !g.Visibility)
            continue;
        School school{g.Path, g.Bend, g.Habits, g.Length, g.Speed, g.Phase, g.Start, g.Visibility, g.Fixed};
        school.Swim(time, std::span(r->Swimming[0]).subspan(4 * first),
                    std::span(r->Swimming[1]).subspan(4 * first), std::span(r->Swimming[2]).subspan(2 * first));
        first += g.Habits.size() / School::Fields;
    }
    School::Separate(std::span(r->Swimming[0]).first(first * 4));
    int rippleSteps = r->Ripples.Advance(time, ocean);
    const uint32_t frameSlot = r->Device.GetFrameIndex();
    const auto complete = std::make_shared<std::atomic_bool>(true);
    for (size_t index = r->Ready ? (dirty ? r->FieldStart : r->DynamicStart) : 0; index < r->Layers.size(); ++index)
    {
        auto& layer = r->Layers[index];
        const bool simulate = layer.Name == "Island.ripples";
        if (simulate && !rippleSteps)
            continue;
        // A step reads the preceding surface and writes the other one. Freeze the
        // mapping for this pass so recording and graph declarations agree.
        const auto imageIndex = [front = r->RippleFront, back = r->RippleBack, swap = r->Ripples.Swap](int i)
        {
            if (!swap)
                return i;
            return i == front ? back : i == back ? front
                                                 : i;
        };
        const bool falls = layer.Name == "Island.waterfalls";
        if (falls || layer.Name == "Island.lakes")
        {
            const auto& positions = falls ? r->Falls.Data[0] : r->Lakes;
            if (!ocean || positions.empty())
                continue;
            for (auto& batch : layer.Batches)
            {
                batch.Count = static_cast<uint32_t>(positions.size() / 3);
                if (r->WaterUploaded.at(frameSlot) != r->WaterRevision)
                    for (auto& stream : batch.Vertices)
                        stream.Upload(r->Device, frameSlot, falls ? r->Falls.Data.at(stream.Slot) : positions);
            }
        }
        if (!ocean && (layer.Name == "Island.water" || layer.Destination == r->SurfaceIndex))
            continue;
        if (layer.Name == "Island.brush-ring" && (ground.Cursor.z <= 0 || !settings.at("editing").get<bool>()))
            continue;
        if (layer.Source >= 0)
        {
            const auto src = textures.at(layer.Source), dst = textures.at(layer.Destination);
            graph.AddPass("Island.Copy", PassPhase::kEarlySetup, [=](RGPassBuilder& p)
                          {
                p.Read(src,RGTextureRead::CopySrc);
                p.Write(dst,RGTextureWrite::CopyDst); }, [=](RGContext& ctx)
                          { ctx.Cmd->CopyTexture(ctx.GetTexture(src), ctx.GetTexture(dst)); });
            continue;
        }
        if (layer.Mips >= 0)
        {
            const auto texture = textures.at(layer.Mips);
            const auto levels = r->Images[layer.Mips].Desc.mipLevels;
            graph.AddPass("Island.Mips", PassPhase::kEarlySetup, [=](RGPassBuilder& p)
                          {
                p.Read(texture,RGTextureRead::Sampled);
                p.PreventCulling(); }, [=](RGContext& ctx)
                          {
                for (uint32_t mip=1;mip<levels;++mip) ctx.Cmd->BlitImageMip(ctx.GetTexture(texture),mip-1,mip,0); });
            continue;
        }
        const auto& target = r->Images.at(layer.Colors.empty() ? layer.Depth : layer.Colors.front()).Desc;
        const auto w = std::max(1u, target.width >> layer.Level), h = std::max(1u, target.height >> layer.Level);
        size_t size = 0;
        for (auto& batch : layer.Batches)
            size += (batch.Constants.size() + 255) & ~size_t(255);
        const auto draw = size ? graph.AllocUpload(size, 256) : decltype(frame){};
        if (size && !draw.Valid())
            return false;
        size_t offset = 0;
        for (auto& batch : layer.Batches)
        {
            if (batch.Constants.empty())
                continue;
            auto* values = static_cast<uint8_t*>(draw.Ptr) + offset;
            std::memcpy(values, batch.Constants.data(), batch.Constants.size());
            if (batch.Name == "caustic-tile")
            {
                static_assert(offsetof(World::CausticTile, Clock) == 1024);
                constexpr size_t bytes = offsetof(World::CausticTile, Clock) + sizeof(float);
                if (batch.Constants.size() < bytes)
                    throw std::runtime_error("Missing island caustic sites");
                const World::CausticTile tile(time);
                std::memcpy(values, &tile, bytes);
            }
            if (batch.Name == "water")
            {
                const float cell = std::exp2(std::round(std::log2(distance * .0085f)));
                const auto center = focus + fwd * (distance * .35f);
                const float grid[] = {cell * std::round(center.x / cell), cell * std::round(center.z / cell), cell};
                if (batch.Constants.size() < 32)
                    throw std::runtime_error("Missing island water window");
                std::memcpy(values, grid, sizeof(grid));
                std::memcpy(values + 16, &r->Ripples.Window, sizeof(glm::vec4));
            }
            if (simulate)
            {
                const auto step = r->Ripples.Step(focus, distance);
                static_assert(offsetof(World::Ripples::Parameters, Count) == 224);
                if (batch.Constants.size() < 228)
                    throw std::runtime_error("Missing island ripple uniforms");
                std::memcpy(values, &step, 228);
            }
            if (batch.Name.starts_with("trees-cards-"))
                std::memcpy(values, glm::value_ptr(sun), sizeof(float) * 3);
            offset += (batch.Constants.size() + 255) & ~size_t(255);
        }
        for (auto& batch : layer.Batches)
        {
            if (batch.Vegetation >= 0 || batch.Patch >= 0)
            {
                for (auto& stream : batch.Vertices)
                {
                    if (!stream.Size)
                        continue;
                    const auto& instances = batch.Patch >= 0 ? r->Patches.Streams.at(batch.Patch) : r->Meadow.Streams.at(batch.Vegetation == 0 ? stream.Slot : batch.Vegetation);
                    batch.Instances = static_cast<uint32_t>(instances.size() / stream.Size);
                    stream.Upload(r->Device, frameSlot, instances);
                }
            }
            if (batch.Name == "fish" || batch.Name == "fish-shadow")
            {
                for (auto& stream : batch.Vertices)
                {
                    if (stream.Slot < 8 || stream.Slot > 10)
                        continue;
                    auto& data = r->Swimming[stream.Slot - 8];
                    if (data.size() != stream.Data.size())
                        throw std::runtime_error("Invalid fish instance stream");
                    batch.Instances = static_cast<uint32_t>(first);
                    stream.Upload(r->Device, frameSlot, std::span(data).first(first * (stream.Slot == 10 ? 2 : 4)));
                }
            }
            if (batch.Name == "brush-ring")
            {
                const auto& c = ground.Cursor;
                const float rings[] = {c.x, c.y, c.z, .13f, c.x, c.y, c.z, .13f, c.x, c.y, c.z * .5f, .61f};
                for (auto& stream : batch.Vertices)
                    if (stream.Slot == 8)
                        stream.Upload(r->Device, frameSlot, rings);
            }
        }
        graph.AddPass(layer.Name.c_str(), PassPhase::kEarlySetup, [&](RGPassBuilder& p)
                      {
            for (int i:layer.Reads) p.Read(textures.at(imageIndex(i)),RGTextureRead::SampledVertex);
            uint32_t slot=0;
            for (int i:layer.Colors)
            {
                i=imageIndex(i);
                const int resolve=r->Images[i].Resolve;
                if (resolve>=0) p.AttachColorResolve(slot,textures[i],textures[resolve],layer.ColorOps);
                else p.AttachColor(slot,textures[i],layer.ColorOps,{layer.Level,1,0,1});
                ++slot;
            }
            if (layer.Depth>=0)
            {
                const int resolve=r->Images[layer.Depth].Resolve;
                if (resolve>=0) p.AttachDepthResolve(textures[layer.Depth],textures[resolve],layer.DepthOps);
                else p.AttachDepth(textures[layer.Depth],layer.DepthOps);
            }
            for (auto& batch:layer.Batches) p.UsePipeline(batch.Pipeline);
            p.PreventCulling();
            if (!r->Ready && index+1==r->Layers.size()) p.OnSubmitted([r,complete]{r->Ready=complete->load();}); }, [r, &layer, w, h, frame, draw, complete, ocean, sky, frameSlot, imageIndex](RGContext& ctx)
                      {
            auto& cmd=*ctx.Cmd;
            cmd.SetViewport(0.0f, 0.0f, static_cast<float>(w), static_cast<float>(h));
            cmd.SetScissor(0,0,w,h);
            size_t base=draw.Offset;
            for (auto& batch:layer.Batches)
            {
                const auto pipe=ctx.GetOrCreatePipelineVariant(batch.Pipeline);
                const auto start=base;
                base+=(batch.Constants.size()+255)&~size_t(255);
                if ((!sky && batch.Name == "sky") ||
                    (!ocean && (batch.Name == "sea-share" || batch.Name == "fish" || batch.Name == "fish-shadow")))
                    continue;
                if (!pipe.IsValid()) { *complete=false; continue; }
                if (!batch.Instances) continue;
                cmd.SetPipeline(pipe);
                for (auto& stream : batch.Vertices)
                    cmd.SetVertexBuffer(stream.Active(frameSlot), stream.Slot);
                const auto& layout=batch.Shader->Set;
                if (!layout.layout.bindings.empty())
                {
                    const auto ds=r->Device.CreateDescriptorSet(layout);
                    DescriptorWriter writer(&r->Device,ds);
                    if (layout.layout.bindings.front().binding==0) writer.AddUniformBuffer(0u,frame.Buffer,frame.Offset,sizeof(FrameData));
                    if (!batch.Constants.empty()) writer.AddUniformBuffer(1u,draw.Buffer,start,batch.Constants.size());
                    for (auto [slot,id]:batch.Textures)
                        writer.AddCombinedImageSampler(slot,r->Images[imageIndex(id)].Handle,r->Images[id].Sampler);
                    writer.Flush();
                    cmd.BindDescriptorSet(0u,ds,pipe);
                }
                if (batch.Index.IsValid())
                {
                    cmd.SetIndexBuffer(batch.Index,batch.Type);
                    cmd.DrawIndexed(batch.Count,batch.Instances);
                }
                else cmd.Draw(batch.Count,batch.Instances);
            } });
        if (simulate)
        {
            r->Ripples.Swap = !r->Ripples.Swap;
            if (--rippleSteps > 0)
                --index;
        }
    }
    ground.Changed.reset();
    if (ocean)
        r->WaterUploaded.at(frameSlot) = r->WaterRevision;
    ground.Dirty = false;
    ground.PropsDirty = false;
    return true;
}

std::string IslandRenderer::Paint(const Brush& brush, std::string_view phase, float x, float y, bool shift)
{
    auto& ground = m_Resources->Ground;
    auto edit = ground.Input(brush, phase, x, y, shift);
    const auto& cursor = ground.Cursor;
    const std::string_view tool = brush.Tool;
    if ((phase == "down" || phase == "work" || phase == "move") && cursor.z > 0 && cursor.w > 0 &&
        ground.Height(cursor.x, cursor.y) < ground.Tide && !tool.starts_with("paint-") && tool != "erase")
        m_Resources->Ripples.Splash(cursor, phase == "down" && (tool == "rock" || tool == "stack"));
    return edit;
}

void IslandRenderer::CommitStroke(uint64_t parent, uint64_t revision)
{
    m_Resources->Ground.CommitStroke(parent, revision);
}

void IslandRenderer::Restore(uint32_t seed, uint64_t from, uint64_t to, bool seedChanged, bool alpine, float bearing, float tide)
{
    auto& ground = m_Resources->Ground;
    if (!seedChanged && ground.Step(from, to))
        return;
    m_Resources->Ripples = {};
    ground.Generate(seed, alpine, bearing, tide);
    const auto edits = Json::parse(SerializeStrokes(to));
    for (const auto& stroke : edits)
        ground.Replay(stroke);
}
} // namespace GameEngine::Shadeland
