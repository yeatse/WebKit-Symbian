// The engine process's session with the window server: its surfaces, and
// windows that are never seen, for the video player utility to attach its
// surface to. The browser shows both.
#pragma once

#include "NativeHeapDelete.h"
#include "ScreenPlayWindowServer.h"

#include <e32base.h>
#include <w32std.h>

namespace EngineProtocol {
struct TSurface;
}

class CEngineWindows final : public CBase {
public:
    SYMBIAN_BROWSER_NATIVE_DELETE
    static CEngineWindows* NewL();
    ~CEngineWindows();

    RWsSession& Session() { return iWs; }
    CWsScreenDevice& Device() { return *iDevice; }
    TInt ConstructHidden(RWindow& aWindow, const TSize& aSize);
    // Of TSurfaceId.
    TInt RegisterSurface(const TUint32* aIdentifier);
    void UnregisterSurface(const TUint32* aIdentifier);
    // False if the window has none.
    TBool GetBackgroundSurface(const RWindow& aWindow, EngineProtocol::TSurface& aSurface) const;

private:
    CEngineWindows() = default;
    void ConstructL();

    RWsSession iWs;
    RWindowGroup iGroup;
    CWsScreenDevice* iDevice { nullptr };
    RScreenPlayWindowServer iSurfaces;
    TInt iSurfacesError { KErrNotReady };
};
