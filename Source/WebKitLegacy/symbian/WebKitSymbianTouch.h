// Native/engine boundary types. No Symbian or WebCore types or allocations.
#pragma once

#include <cstdint>

namespace WebKitSymbian {

enum class TouchState { Pressed, Moved, Released, Stationary, Cancelled };

struct TouchPoint {
    unsigned identifier { 0 };
    TouchState state { TouchState::Stationary };
    int x { 0 };
    int y { 0 };
    int screenX { 0 };
    int screenY { 0 };
    float pressure { 0 };
    bool isPrimary { false };
};

// The embedding reports the smaller of its enabled native capacity and this
// storage bound. It never reports fabricated simultaneous contacts.
constexpr unsigned maximumSupportedTouchPoints = 32;

// A touch as the embedding got it, ahead of handleTouch() with the same.
struct TouchSample {
    // Leave is no touch: the user wants to leave the page, for which
    // WebView::leaveArrived() follows on the main thread.
    enum class Type { Down, Move, Up, Cancel, Leave };
    Type type { Type::Down };
    int view { 0 }; // of WebView::setTouchView()
    unsigned pointer { 0 }; // 0 is the first finger
    unsigned gesture { 0 }; // changes as the pointer goes down
    int x { 0 };
    int y { 0 };
    uint32_t time { 0 }; // ms
};

// Touches for the thread that scrolls, which reads them without waiting for
// the page.
class TouchSource {
public:
    virtual ~TouchSource() = default;
    // Until there is a touch, wake() is called or the time is over; negative
    // for no end.
    virtual void wait(int milliseconds) = 0;
    virtual bool next(TouchSample&) = 0;
    virtual void wake() = 0; // from any thread
};

} // namespace WebKitSymbian
