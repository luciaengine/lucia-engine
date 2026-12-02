#include "WindowTouchListener.h"

#include "Platform/TouchEvent.h"

#include <utility>

#if defined(_WIN32)
#include <windows.h>
#include <commctrl.h>
#elif defined(GE_HAVE_XINPUT_TOUCH)
#include <X11/Xlib.h>
#include <X11/extensions/XInput2.h>
#endif

namespace GameEngine::Platform
{
#if defined(_WIN32)
class WindowTouchListener::Impl
{
  public:
    Impl(void* nativeWindow, Callback handler)
        : m_Window(static_cast<HWND>(nativeWindow)), m_Handler(std::move(handler))
    {
        SetWindowSubclass(m_Window, Dispatch, kSubclassId, reinterpret_cast<DWORD_PTR>(this));
    }

    ~Impl() { RemoveWindowSubclass(m_Window, Dispatch, kSubclassId); }
    void Poll() {}

  private:
    static constexpr UINT_PTR kSubclassId = 1;

    static LRESULT CALLBACK Dispatch(HWND window, UINT message, WPARAM wParam, LPARAM lParam,
                                     UINT_PTR, DWORD_PTR data)
    {
        if (message == WM_POINTERDOWN || message == WM_POINTERUPDATE || message == WM_POINTERUP ||
            message == WM_POINTERCAPTURECHANGED)
        {
            auto& listener = *reinterpret_cast<Impl*>(data);
            listener.Report(message, GET_POINTERID_WPARAM(wParam));
        }
        return DefSubclassProc(window, message, wParam, lParam);
    }

    void Report(UINT message, UINT32 pointer)
    {
        POINTER_INFO info{};
        if (!GetPointerInfo(pointer, &info) || info.pointerType != PT_TOUCH)
        {
            if (message == WM_POINTERCAPTURECHANGED)
                m_Handler({{0, pointer}, TouchPhase::Canceled, {}}, false);
            return;
        }
        const bool canceled = (info.pointerFlags & POINTER_FLAG_CANCELED) != 0 ||
                              message == WM_POINTERCAPTURECHANGED;
        if (!canceled && message == WM_POINTERUPDATE && !(info.pointerFlags & POINTER_FLAG_INCONTACT))
            return;
        POINT position = info.ptPixelLocation;
        RECT bounds{};
        if (!ScreenToClient(m_Window, &position) || !GetClientRect(m_Window, &bounds) ||
            bounds.right <= 0 || bounds.bottom <= 0)
            return;
        const auto phase = canceled ? TouchPhase::Canceled : message == WM_POINTERDOWN ? TouchPhase::Began
            : message == WM_POINTERUP ? TouchPhase::Ended : TouchPhase::Moved;
        m_Handler({{0, pointer}, phase,
                   {static_cast<float>(position.x) / static_cast<float>(bounds.right),
                    static_cast<float>(position.y) / static_cast<float>(bounds.bottom)}}, false);
    }

    HWND m_Window;
    Callback m_Handler;
};
#elif defined(GE_HAVE_XINPUT_TOUCH)
class WindowTouchListener::Impl
{
  public:
    Impl(void* nativeWindow, Callback handler)
        : m_Handler(std::move(handler)), m_Window(reinterpret_cast<::Window>(nativeWindow))
    {
        if (!m_Window)
            return;
        m_Display = XOpenDisplay(nullptr);
        if (!m_Display)
            return;
        int event = 0;
        int error = 0;
        int major = 2;
        int minor = 2;
        if (!XQueryExtension(m_Display, "XInputExtension", &m_Opcode, &event, &error) ||
            XIQueryVersion(m_Display, &major, &minor) != Success || (major == 2 && minor < 2))
            return;

        XWindowAttributes bounds{};
        if (!XGetWindowAttributes(m_Display, m_Window, &bounds))
            return;
        m_Width = bounds.width;
        m_Height = bounds.height;
        XSelectInput(m_Display, m_Window, StructureNotifyMask);

        unsigned char mask[XIMaskLen(XI_TouchEnd)]{};
        XISetMask(mask, XI_TouchBegin);
        XISetMask(mask, XI_TouchUpdate);
        XISetMask(mask, XI_TouchEnd);
        XIEventMask events{XIAllMasterDevices, sizeof(mask), mask};
        m_Ready = XISelectEvents(m_Display, m_Window, &events, 1) == Success;
        XFlush(m_Display);
    }

    ~Impl()
    {
        if (m_Display)
            XCloseDisplay(m_Display);
    }

    void Poll()
    {
        if (!m_Ready)
            return;
        while (XPending(m_Display))
        {
            XEvent event;
            XNextEvent(m_Display, &event);
            if (event.type == ConfigureNotify)
            {
                m_Width = event.xconfigure.width;
                m_Height = event.xconfigure.height;
                continue;
            }
            auto& cookie = event.xcookie;
            if (event.type != GenericEvent || cookie.extension != m_Opcode ||
                !XGetEventData(m_Display, &cookie))
                continue;
            if (cookie.evtype == XI_TouchBegin || cookie.evtype == XI_TouchUpdate || cookie.evtype == XI_TouchEnd)
                Report(cookie.evtype, *static_cast<const XIDeviceEvent*>(cookie.data));
            XFreeEventData(m_Display, &cookie);
        }
    }

  private:
    void Report(int type, const XIDeviceEvent& event)
    {
        if (m_Width <= 0 || m_Height <= 0)
            return;
        const auto phase = type == XI_TouchBegin ? TouchPhase::Began
            : type == XI_TouchEnd ? TouchPhase::Ended : TouchPhase::Moved;
        m_Handler({{static_cast<std::uint64_t>(event.sourceid), static_cast<std::uint64_t>(event.detail)}, phase,
                   {static_cast<float>(event.event_x / m_Width), static_cast<float>(event.event_y / m_Height)}},
                  (event.flags & XITouchEmulatingPointer) != 0);
    }

    Callback m_Handler;
    ::Window m_Window = 0;
    ::Display* m_Display = nullptr;
    int m_Opcode = 0;
    int m_Width = 0;
    int m_Height = 0;
    bool m_Ready = false;
};
#else
class WindowTouchListener::Impl
{
  public:
    Impl(void*, Callback) {}
    void Poll() {}
};
#endif

WindowTouchListener::WindowTouchListener(void* nativeWindow, Callback handler)
    : m_Impl(std::make_unique<Impl>(nativeWindow, std::move(handler)))
{
}

WindowTouchListener::~WindowTouchListener() = default;

void WindowTouchListener::Poll()
{
    m_Impl->Poll();
}
}
