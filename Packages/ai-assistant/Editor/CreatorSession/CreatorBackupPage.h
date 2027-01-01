#pragma once

#include <cstdint>
#include <functional>
#include <string>

namespace GameEngine
{
class UIElement;
}

namespace GameEngine::CreatorSession
{
class CreatorBackupPage
{
public:
    void Bind(UIElement& owner, std::function<void()> browse);
    void Refresh();
    void Update();

private:
    void Warning(const std::string& text);
    void Configure(std::string destination, bool automatic);

    UIElement* m_Root = nullptr;
    uint64_t m_Version = UINT64_MAX;
    size_t m_Page = 0;
};
} // namespace GameEngine::CreatorSession
