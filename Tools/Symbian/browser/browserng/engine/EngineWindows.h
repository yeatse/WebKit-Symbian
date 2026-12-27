// The engine process's own window group. The browser cuts a hole into its
// window where the page is; the views' windows are behind it, so that the
// engine shows its EGL surfaces and gets pointer events by itself.
#pragma once

#include "NativeHeapDelete.h"

#include <e32base.h>
#include <w32std.h>

class MEngineWindowOwner {
public:
    virtual void HandlePointer(const TPointerEvent& aEvent) = 0;
    // Between BeginRedraw() and EndRedraw() of the window, which are its own.
    virtual void Redraw(CWindowGc& aGc, const TRect& aRect) = 0;

protected:
    ~MEngineWindowOwner() = default;
};

class CEngineWindows final : public CBase {
public:
    SYMBIAN_BROWSER_NATIVE_DELETE
    static CEngineWindows* NewL();
    ~CEngineWindows();

    RWsSession& Session() { return iWs; }
    CWsScreenDevice& Device() { return *iDevice; }
    TInt Construct(RWindow& aWindow, MEngineWindowOwner& aOwner);
    // Moves the group to just behind another one of the same priority.
    void PlaceBehind(TInt aWindowGroup);

private:
    class CEvents;
    CEngineWindows() = default;
    void ConstructL();
    void HandleEvent();
    void HandleRedraw();

    RWsSession iWs;
    RWindowGroup iGroup;
    CWsScreenDevice* iDevice { nullptr };
    CWindowGc* iGc { nullptr };
    CEvents* iEvents { nullptr };
    CEvents* iRedraws { nullptr };
};
