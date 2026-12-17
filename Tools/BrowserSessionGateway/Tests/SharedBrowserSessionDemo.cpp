#include "Logger/Logger.h"
#include "Networking/NetworkSession.h"
#include "Pathfinding/GridMap.h"
#include "Pathfinding/PathBuffer.h"
#include "Physics/PhysicsWorld.h"
#include "Types/ParseNumber.h"

#include <chrono>
#include <cmath>
#include <iostream>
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
constexpr uint32 kActivate = 1;
constexpr float32 kTimeStep = 1.0f / 60.0f;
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

        Physics::BodySettings cube{};
        cube.position = {-2, 0.5, -2};
        cube.shape = m_Physics.CreateShape(Physics::BoxShapeDef{});
        m_Cube = m_Physics.CreateBody(cube);

        for (uint32 z = 8; z < 12; ++z)
            m_Map.SetCellBlocked(8, z, true);
    }

    bool IsReady() const
    {
        return m_Physics.IsBodyValid(m_Floor) && m_Physics.IsBodyValid(m_Cube);
    }

    void Activate(uint64 id)
    {
        if (id == kCube && !m_CubeLaunched)
        {
            m_CubeLaunched = true;
            m_Physics.AddImpulse(m_Cube, {0, 7, 0});
            return;
        }

        if (id == kSphere && !m_Path.IsValid())
        {
            Pathfinding::PathRequest request{};
            request.Start = m_Sphere;
            request.End = kSphereGoal;
            request.AgentRadius = 0.45f;
            request.SmoothPath = true;
            if (m_Map.FindPath(request, m_PathBuffer, m_Path) == Pathfinding::PathStatus::Complete)
                m_NextPoint = 1;
            else
            {
                m_PathBuffer.FreePath(m_Path);
                m_Path = {};
            }
        }
    }

    void Step()
    {
        m_Physics.Step(kTimeStep);
        if (!m_Path.IsValid() || m_NextPoint >= m_PathBuffer.GetPointCount(m_Path))
            return;

        auto target = m_PathBuffer.GetPoint(m_Path, m_NextPoint);
        target.Y = kSphereStart.Y;
        const Vector3 offset = target - m_Sphere;
        constexpr float32 step = 3.0f * kTimeStep;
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
    Physics::BodyHandle m_Cube{};
    WorldPosition m_Sphere = kSphereStart;
    uint32 m_NextPoint = 0;
    bool m_CubeLaunched = false;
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
            if (event.MethodHash != kActivate || !event.Payload.empty())
                continue;
            if (event.TargetNetId != kCube && event.TargetNetId != kSphere)
                continue;
            world.Activate(event.TargetNetId);
            std::cout << "Command peer=" << event.SenderPeerId << " entity=" << event.TargetNetId
                      << " peers=" << host.PeerCount() << std::endl;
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

    bool sent = false;
    bool sawJump = false;
    bool sawDetour = false;
    auto deadline = std::chrono::steady_clock::now();
    for (uint32 step = 0; client.IsRunning() && step < 2400; ++step)
    {
        client.Update(kTimeStep);
        const auto* cube = client.FindEntity(kCube);
        const auto* sphere = client.FindEntity(kSphere);
        if (cube && sphere)
        {
            if (!sent && sphere->Position.x > -4.25f)
                sent = client.SendRpc(kCube, kActivate, {});
            sawJump |= cube->Position.y > 1.25f;
            sawDetour |= std::abs(sphere->Position.z - 1.5f) > 0.75f;
            if (sent && sawJump && sawDetour && std::abs(cube->Position.y - 0.5f) < 0.02f &&
                sphere->Position.x > 4.4f)
            {
                std::cout << "Native peer=" << client.LocalPeerId() << " saw jump and detour. Cube y="
                          << cube->Position.y << ", sphere x=" << sphere->Position.x << std::endl;
                return 0;
            }
        }
        WaitForNextStep(deadline);
    }
    std::cerr << "Native session did not complete. sent=" << sent << " jump=" << sawJump
              << " detour=" << sawDetour << '\n';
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
