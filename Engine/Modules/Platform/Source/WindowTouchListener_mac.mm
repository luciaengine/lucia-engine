#include "WindowTouchListener.h"

#include "Platform/TouchEvent.h"

#import <AppKit/AppKit.h>

#include <utility>

@interface LuciaDirectTouchRecognizer : NSGestureRecognizer
{
  @public
    GameEngine::Platform::WindowTouchListener::Callback Handler;
    NSMutableDictionary<id<NSObject, NSCopying>, NSNumber*>* Fingers;
    std::uint64_t NextFinger;
}
@end

@implementation LuciaDirectTouchRecognizer

- (void)reportTouches:(NSEvent*)event phase:(NSTouchPhase)phase
{
    using GameEngine::Platform::TouchPhase;
    NSView* view = self.view;
    const NSRect bounds = view.bounds;
    if (bounds.size.width <= 0 || bounds.size.height <= 0)
        return;

    for (NSTouch* touch in [event touchesMatchingPhase:phase inView:view])
    {
        if (touch.type != NSTouchTypeDirect)
            continue;
        NSNumber* finger = Fingers[touch.identity];
        if (phase == NSTouchPhaseBegan)
        {
            if (finger)
                continue;
            finger = @(++NextFinger);
            Fingers[touch.identity] = finger;
        }
        else if (!finger)
            continue;

        const NSPoint position = [touch locationInView:view];
        const float x = static_cast<float>((position.x - bounds.origin.x) / bounds.size.width);
        float y = static_cast<float>((position.y - bounds.origin.y) / bounds.size.height);
        if (!view.isFlipped)
            y = 1.0f - y;
        const auto inputPhase = phase == NSTouchPhaseBegan ? TouchPhase::Began
            : phase == NSTouchPhaseMoved ? TouchPhase::Moved
            : phase == NSTouchPhaseEnded ? TouchPhase::Ended : TouchPhase::Canceled;
        Handler({{0, finger.unsignedLongLongValue}, inputPhase, {x, y}}, false);

        if (phase == NSTouchPhaseEnded || phase == NSTouchPhaseCancelled)
            [Fingers removeObjectForKey:touch.identity];
    }
}

- (void)touchesBeganWithEvent:(NSEvent*)event
{
    [self reportTouches:event phase:NSTouchPhaseBegan];
}

- (void)touchesMovedWithEvent:(NSEvent*)event
{
    [self reportTouches:event phase:NSTouchPhaseMoved];
}

- (void)touchesEndedWithEvent:(NSEvent*)event
{
    [self reportTouches:event phase:NSTouchPhaseEnded];
}

- (void)touchesCancelledWithEvent:(NSEvent*)event
{
    [self reportTouches:event phase:NSTouchPhaseCancelled];
}

@end

namespace GameEngine::Platform
{
class WindowTouchListener::Impl
{
  public:
    Impl(void* nativeWindow, Callback handler)
    {
        NSWindow* window = (__bridge NSWindow*)nativeWindow;
        m_Recognizer = [[LuciaDirectTouchRecognizer alloc] initWithTarget:nil action:nullptr];
        m_Recognizer.allowedTouchTypes = NSTouchTypeMaskDirect;
        m_Recognizer->Handler = std::move(handler);
        m_Recognizer->Fingers = [[NSMutableDictionary alloc] init];
        [window.contentView addGestureRecognizer:m_Recognizer];
    }

    ~Impl() { [m_Recognizer.view removeGestureRecognizer:m_Recognizer]; }

  private:
    LuciaDirectTouchRecognizer* m_Recognizer = nil;
};

WindowTouchListener::WindowTouchListener(void* nativeWindow, Callback handler)
    : m_Impl(std::make_unique<Impl>(nativeWindow, std::move(handler)))
{
}

WindowTouchListener::~WindowTouchListener() = default;
void WindowTouchListener::Poll() {}
}
