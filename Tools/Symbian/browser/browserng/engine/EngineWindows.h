// The engine process's session with the window server, which registers its
// surfaces. The browser shows them.
#pragma once

#include "NativeHeapDelete.h"
#include "ScreenPlayWindowServer.h"

#include <e32base.h>
#include <w32std.h>

class CEngineWindows final : public CBase {
public:
    SYMBIAN_BROWSER_NATIVE_DELETE
    static CEngineWindows* NewL();
    ~CEngineWindows();

    RWsSession& Session() { return iWs; }
    CWsScreenDevice& Device() { return *iDevice; }
    // Of TSurfaceId.
    TInt RegisterSurface(const TUint32* aIdentifier);
    void UnregisterSurface(const TUint32* aIdentifier);

private:
    CEngineWindows() = default;
    void ConstructL();

    RWsSession iWs;
    RWindowGroup iGroup;
    CWsScreenDevice* iDevice { nullptr };
    RScreenPlayWindowServer iSurfaces;
    TInt iSurfacesError { KErrNotReady };
};
