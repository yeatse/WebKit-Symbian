// The touches that the facade shares, for the thread that scrolls the page.
#ifndef BROWSERNG_ENGINE_TOUCHES_H
#define BROWSERNG_ENGINE_TOUCHES_H

#include "client/EngineProtocol.h"

#include <WebKitSymbian.h>

class TEngineTouches final : public WebKitSymbian::TouchSource {
public:
    TInt Open(TUint8* aShared);
    // A number for a gesture of a view that no other view uses.
    static unsigned Gesture(TInt aView, TInt aGesture) { return (static_cast<unsigned>(aView) << 16) | (aGesture & 0xFFFF); }

private:
    void wait(int aMilliseconds) final;
    bool next(WebKitSymbian::TouchSample&) final;
    void wake() final { iSemaphore.Signal(); }

    RSemaphore iSemaphore;
    EngineProtocol::TTouches* iTouches { nullptr };
    TUint32 iRead { 0 };
};

#endif
