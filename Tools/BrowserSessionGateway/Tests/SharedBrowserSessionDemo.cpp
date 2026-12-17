#include "Logger/Logger.h"
#include "Networking/NetworkSession.h"
#include "Pathfinding/GridMap.h"
#include "Pathfinding/PathBuffer.h"
#include "Physics/PhysicsWorld.h"
#include "Types/ParseNumber.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <iostream>
#include <limits>
#include <optional>
#include <string_view>
#include <thread>

namespace
{
using namespace GameEngine;
using namespace Networking;
using namespace Mathematics;
using namespace std::chrono_literals;

constexpr uint64 kCube = 1;
constexpr uint64 kSphere = 2;
constexpr uint32 kStartSimulation = 1;
constexpr float32 kTimeStep = 1.0f / 60.0f;
constexpr float32 kSphereRadius = 0.45f;
constexpr float32 kSphereSpeed = 3.0f;
constexpr float32 kCubeStartHeight = 3.0f;
constexpr float32 kCubeFloorHeight = 0.5f;
constexpr float32 kPositionTolerance = 0.02f;
constexpr WorldPosition kWallCenter{0.5, 1, 2};
constexpr Vector3 kWallHalfExtents{0.5f, 1.0f, 2.0f};
constexpr WorldPosition kSphereStart{-4.5, 0.45, 1.5};
constexpr WorldPosition kSphereGoal{4.5, 0.45, 1.5};

class DemoWorld
{
  public:
    DemoWorld() : m_Physics(PhysicsSettings(), nullptr), m_Map(GridSettings())
    {
        Physics::BodySettings floor{};
        floor.position = {0, -0.5, 0};
        floor.motionType = Physics::MotionType::Static;
        floor.layer = Physics::Layers::Static;
        floor.shape = m_Physics.CreateShape(Physics::BoxShapeDef{{8, 0.5f, 8}});
        m_Floor = m_Physics.CreateBody(floor);

        Physics::BodySettings wall = floor;
        wall.position = kWallCenter;
        wall.shape = m_Physics.CreateShape(Physics::BoxShapeDef{kWallHalfExtents});
        m_Wall = m_Physics.CreateBody(wall);

        Physics::BodySettings cube{};
        cube.position = {-2, kCubeStartHeight, -2};
        cube.shape = m_Physics.CreateShape(Physics::BoxShapeDef{});
        m_Cube = m_Physics.CreateBody(cube);

        const auto& grid = m_Map.GetSettings();
        const auto wallCenter = grid.ToLocal(kWallCenter);
        const float32 margin = kSphereRadius + grid.CellSize * 0.5f;
        for (uint32 z = 0; z < grid.Depth; ++z)
        {
            for (uint32 x = 0; x < grid.Width; ++x)
            {
                const auto offset = m_Map.CellCenter(x, z) - wallCenter;
                if (std::abs(offset.x) < kWallHalfExtents.x + margin &&
                    std::abs(offset.z) < kWallHalfExtents.z + margin)
                {
                    m_Map.SetCellBlocked(x, z, true);
                }
            }
        }
    }

    bool IsReady() const
    {
        return m_Physics.IsBodyValid(m_Floor) && m_Physics.IsBodyValid(m_Wall) &&
               m_Physics.IsBodyValid(m_Cube);
    }

    bool StartSimulation()
    {
        if (m_Path.IsValid())
            return false;

        Pathfinding::PathRequest request{};
        request.Start = m_Sphere;
        request.End = kSphereGoal;
        request.AgentRadius = kSphereRadius;
        request.SmoothPath = true;
        if (m_Map.FindPath(request, m_PathBuffer, m_Path) == Pathfinding::PathStatus::Complete)
        {
            m_NextPoint = 1;
            return true;
        }

        m_PathBuffer.FreePath(m_Path);
        m_Path = {};
        return false;
    }

    void Step()
    {
        if (!m_Path.IsValid())
            return;
        m_Physics.Step(kTimeStep);
        if (m_NextPoint >= m_PathBuffer.GetPointCount(m_Path))
            return;

        auto target = m_PathBuffer.GetPoint(m_Path, m_NextPoint);
        target.Y = kSphereStart.Y;
        const Vector3 offset = target - m_Sphere;
        constexpr float32 step = kSphereSpeed * kTimeStep;
        const float32 distance = offset.Length();
        if (distance <= step)
        {
            m_Sphere = target;
            ++m_NextPoint;
        }
        else
            m_Sphere = m_Sphere + offset * (step / distance);
    }

    ReplicatedEntityRecord Cube() const
    {
        const auto pose = m_Physics.GetBodyTransform(m_Cube);
        return {.NetId = kCube, .AlwaysRelevant = true, .Position = pose.position - WorldPosition{},
                .Rotation = pose.rotation, .CustomState = {}};
    }

    ReplicatedEntityRecord Sphere() const
    {
        return {.NetId = kSphere, .AlwaysRelevant = true, .Position = m_Sphere - WorldPosition{}, .CustomState = {}};
    }

  private:
    static Physics::PhysicsWorldSettings PhysicsSettings()
    {
        Physics::PhysicsWorldSettings settings;
        settings.backend = Physics::PhysicsBackend::Jolt;
        return settings;
    }

    static Pathfinding::GridSettings GridSettings()
    {
        Pathfinding::GridSettings settings;
        settings.Origin = {-8, 0, -8};
        settings.Width = 16;
        settings.Depth = 16;
        settings.CellSize = 1.0f;
        return settings;
    }

    Physics::PhysicsWorld m_Physics;
    Pathfinding::GridMap m_Map;
    Pathfinding::PathBuffer m_PathBuffer;
    Pathfinding::PathHandle m_Path{};
    Physics::BodyHandle m_Floor{};
    Physics::BodyHandle m_Wall{};
    Physics::BodyHandle m_Cube{};
    WorldPosition m_Sphere = kSphereStart;
    uint32 m_NextPoint = 0;
};

void WaitForNextStep(std::chrono::steady_clock::time_point& deadline)
{
    deadline += std::chrono::nanoseconds{16'666'667};
    std::this_thread::sleep_until(deadline);
}

int RunHost(uint16 port)
{
    NetworkSessionConfig config;
    config.Role = NetworkRole::DedicatedServer;
    config.Transport = NetworkTransportKind::Udp;
    config.Port = port;
    config.ListenOnLoopback = true;
    NetworkSession host;
    DemoWorld world;
    if (!world.IsReady() || !host.StartHost(config))
        return 1;

    host.RegisterReplicatedEntity(world.Cube());
    host.RegisterReplicatedEntity(world.Sphere());
    std::cout << "Host listening on UDP " << port << std::endl;
    auto deadline = std::chrono::steady_clock::now();
    for (;;)
    {
        NetRpcEvent event;
        while (host.PollRpc(event))
        {
            if (event.MethodHash == kStartSimulation && event.TargetNetId == kSphere &&
                event.Payload.empty() && world.StartSimulation())
            {
                std::cout << "Started simulation from peer=" << event.SenderPeerId
                          << " peers=" << host.PeerCount() << std::endl;
            }
        }
        world.Step();
        host.UpdateEntityState(kCube, world.Cube());
        host.UpdateEntityState(kSphere, world.Sphere());
        host.Update(kTimeStep);
        WaitForNextStep(deadline);
    }
}

int RunClient(std::string_view address)
{
    NetworkSessionConfig config;
    config.Role = NetworkRole::Client;
    config.Transport = NetworkTransportKind::Udp;
    config.ConnectAddress = address;
    NetworkSession client;
    if (!client.Connect(config))
        return 1;

    bool sawStart = false;
    bool sawFall = false;
    std::optional<float32> crossingZ;
    float32 closestToWall = std::numeric_limits<float32>::infinity();
    auto deadline = std::chrono::steady_clock::now();
    for (uint32 step = 0; client.IsRunning() && step < 2400; ++step)
    {
        client.Update(kTimeStep);
        const auto* cube = client.FindEntity(kCube);
        const auto* sphere = client.FindEntity(kSphere);
        if (cube && sphere)
        {
            if (!sawStart && std::abs(cube->Position.y - kCubeStartHeight) < kPositionTolerance &&
                std::abs(sphere->Position.x - kSphereStart.X) < kPositionTolerance)
            {
                sawStart = true;
                std::cout << "Native peer=" << client.LocalPeerId() << " saw initial poses." << std::endl;
            }
            sawFall |= sawStart && cube->Position.y > 1.0f && cube->Position.y < 2.0f;
            if (sawStart && !crossingZ && sphere->Position.x >= kWallCenter.X)
                crossingZ = sphere->Position.z;
            const auto offset = sphere->Position - (kWallCenter - WorldPosition{});
            const float32 wallDistance = std::hypot(
                std::max(0.0f, std::abs(offset.x) - kWallHalfExtents.x),
                std::max(0.0f, std::abs(offset.z) - kWallHalfExtents.z));
            closestToWall = std::min(closestToWall, wallDistance);
            if (wallDistance < kSphereRadius)
            {
                std::cerr << "Native sphere overlapped the wall: distance=" << wallDistance << '\n';
                return 1;
            }
            if (sawFall && crossingZ && std::abs(cube->Position.y - kCubeFloorHeight) < kPositionTolerance &&
                (sphere->Position - (kSphereGoal - WorldPosition{})).Length() < kPositionTolerance)
            {
                std::cout << "Native peer=" << client.LocalPeerId() << " saw fall and detour. Cube y="
                          << cube->Position.y << ", sphere=" << sphere->Position.x << ',' << sphere->Position.y
                          << ',' << sphere->Position.z << ", crossing z=" << *crossingZ
                          << ", closest to wall=" << closestToWall << std::endl;
                return 0;
            }
        }
        WaitForNextStep(deadline);
    }
    std::cerr << "Native session did not complete. start=" << sawStart << " fall=" << sawFall
              << " wall crossing=" << crossingZ.has_value() << '\n';
    return 1;
}
} // namespace

int main(int argc, char** argv)
{
    Logger::Log::Config config{};
    config.ConsoleUseStderr = true;
    Logger::Log::Initialize(config);
    if (argc != 3)
    {
        std::cerr << "Usage: SharedBrowserSessionDemo host PORT | client udp://HOST:PORT\n";
        return 1;
    }
    try
    {
        if (std::string_view(argv[1]) == "host")
        {
            const auto port = ParseUnsigned(argv[2]);
            return port && *port > 0 && *port <= UINT16_MAX ? RunHost(static_cast<uint16>(*port)) : 1;
        }
        if (std::string_view(argv[1]) == "client")
            return RunClient(argv[2]);
    }
    catch (const std::exception& error)
    {
        std::cerr << error.what() << '\n';
    }
    return 1;
}
