#include "Logger/Logger.h"
#include "Networking/NetworkSession.h"
#include "Types/ParseNumber.h"

#include <algorithm>
#include <chrono>
#include <iostream>
#include <stdexcept>
#include <string>
#include <string_view>

#include <nlohmann/json.hpp>

namespace
{
using namespace GameEngine;
using namespace Networking;
using Json = nlohmann::json;
using Clock = std::chrono::steady_clock;

constexpr size_t kMaxEntities = 512;
constexpr size_t kMaxCommands = 8;
constexpr uint32 kMaxCommandBytes = 256;

void SubmitCommand(NetworkSession& session, const Json& command)
{
    const auto id = ParseUnsigned(command.at("target").get<std::string>());
    if (!id)
        throw std::runtime_error("Invalid network entity ID");
    const auto method = command.at("method").get<uint64>();
    const auto& payload = command.at("payload");
    if (method > UINT32_MAX || !payload.is_array() || payload.size() > kMaxCommandBytes)
        throw std::runtime_error("Invalid session command");

    std::vector<uint8> bytes;
    bytes.reserve(payload.size());
    for (const auto& value : payload)
    {
        if (!value.is_number_unsigned() || value.get<uint64>() > UINT8_MAX)
            throw std::runtime_error("Invalid session command byte");
        bytes.push_back(value.get<uint8>());
    }
    if (!session.SendRpc(*id, static_cast<uint32>(method), bytes))
        throw std::runtime_error("Could not send session command");
}

Json ReadSnapshot(const NetworkSession& session)
{
    Json entities = Json::array();
    session.ForEachEntity([&](const ReplicatedEntityRecord& entity) {
        if (entities.size() == kMaxEntities)
            throw std::runtime_error("Browser session exceeds its entity limit");
        const auto& p = entity.Position;
        const auto& q = entity.Rotation.GetGLM();
        entities.push_back(Json{{"id", std::to_string(entity.NetId)},
                                {"archetype", entity.ArchetypeHash},
                                {"position", Json::array({p.x, p.y, p.z})},
                                {"rotation", Json::array({q.x, q.y, q.z, q.w})}});
    });
    return Json{{"type", "snapshot"}, {"peer", session.LocalPeerId()}, {"entities", std::move(entities)}};
}

int RunPeer(std::string_view address)
{
    NetworkSessionConfig config;
    config.Role = NetworkRole::Client;
    config.Transport = NetworkTransportKind::Udp;
    config.ConnectAddress = address;
    NetworkSession session;
    if (!session.Connect(config))
        throw std::runtime_error("Could not connect to the native UDP session");

    auto previous = Clock::now();
    for (std::string line; std::getline(std::cin, line);)
    {
        const auto now = Clock::now();
        session.Update(std::min(std::chrono::duration<float32>(now - previous).count(), 0.1f));
        previous = now;
        if (!session.IsRunning())
            throw std::runtime_error("Native session disconnected");

        NetRpcEvent rpc{};
        while (session.PollRpc(rpc)) {}
        PhysicsWorldSnapshot correction{};
        while (session.PollPhysicsCorrection(correction)) {}
        SimDesyncReport desync{};
        while (session.PollDesyncReport(desync)) {}

        const auto commands = Json::parse(line);
        if (!commands.is_array() || commands.size() > kMaxCommands)
            throw std::runtime_error("Invalid gateway request");
        if (session.LocalPeerId() != 0)
        {
            for (const auto& command : commands)
                SubmitCommand(session, command);
        }
        std::cout << ReadSnapshot(session).dump() << std::endl;
    }
    return 0;
}
} // namespace

int main(int argc, char** argv)
{
    Logger::Log::Config config{};
    config.ConsoleUseStderr = true;
    Logger::Log::Initialize(config);
    try
    {
        if (argc != 2)
            throw std::runtime_error("Usage: BrowserSessionPeer udp://HOST:PORT");
        const int result = RunPeer(argv[1]);
        Logger::Log::Shutdown();
        return result;
    }
    catch (const std::exception& error)
    {
        std::cerr << error.what() << '\n';
        Logger::Log::Shutdown();
        return 1;
    }
}
