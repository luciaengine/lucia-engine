#pragma once

#include <functional>
#include <memory>

namespace GameEngine::Platform
{
struct TouchEvent;

class WindowTouchListener
{
  public:
    using Callback = std::function<void(const TouchEvent&, bool emulatePointer)>;
    WindowTouchListener(void* nativeWindow, Callback handler);
    ~WindowTouchListener();
    void Poll();

  private:
    class Impl;
    std::unique_ptr<Impl> m_Impl;
};
}
