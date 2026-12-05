#pragma once

#include <memory>

namespace GameEngine::Physics
{
class IPhysicsBackend;
std::unique_ptr<IPhysicsBackend> CreateBox2DBackend();
std::unique_ptr<IPhysicsBackend> CreateBox3DBackend();
}
