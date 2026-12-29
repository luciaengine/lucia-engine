#pragma once

#include "Core/NativeWebGL2Context.h"
#include "Core/QuickJsRuntime.h"

#include <span>

namespace GameEngine::Shadeland
{
class IslandSession
{
public:
    bool Initialize(std::string& error);
    bool Run(std::string_view script, std::string& error);
    bool ReadFrame(std::vector<uint8_t>& color, std::vector<uint8_t>& depth,
                   uint32_t& width, uint32_t& height);
    std::string LastEdit() const;
    static std::span<const uint8_t> VertexShader();
    static std::span<const uint8_t> FragmentShader();

private:
    ThreeJsRuntime::QuickJsRuntime m_Runtime;
    ThreeJsRuntime::NativeWebGL2Context m_Graphics;
};
}
