#include "PageSurface.h"

#include "client/EngineProtocol.h"
#include "BrowserLog.h"
#include "EngineWindows.h"

#include <initializer_list>

using EngineProtocol::TSurface;

namespace {

// REglStandAloneWindow's members in eglwindow.dll.
enum {
    KSetSizeInTwips = 6,
    KSetSizeInPixels = 7,
    KClose = 11,
    KCreate = 12,
    KConstructor = 13,
    KGetBackgroundSurface = 23
};
typedef TAny* (*TConstructor)(TAny*);
typedef TInt (*TCreate)(TAny*, const TSize& aPixels, const TSize& aTwips, TInt aScreen, MEglStandAloneWindowObserver&);
typedef void (*TClose)(TAny*);
typedef void (*TSetSize)(TAny*, const TSize&);
typedef TBool (*TGetBackgroundSurface)(const TAny*, TSurface&);

template<typename T> T Function(const RLibrary& aLibrary, TInt aOrdinal)
{
    return reinterpret_cast<T>(aLibrary.Lookup(aOrdinal));
}

} // namespace

CPageSurface* CPageSurface::NewL(CEngineWindows& aWindows, MPageSurfaceObserver& aObserver, const TSize& aSize)
{
    CPageSurface* self = new (ELeave) CPageSurface(aWindows, aObserver);
    CleanupStack::PushL(self);
    self->ConstructL(aSize);
    CleanupStack::Pop(self);
    return self;
}

CPageSurface::CPageSurface(CEngineWindows& aWindows, MPageSurfaceObserver& aObserver)
    : iWindows(aWindows)
    , iObserver(aObserver)
{
}

void CPageSurface::ConstructL(const TSize& aSize)
{
    User::LeaveIfError(iLibrary.Load(_L("eglwindow.dll")));
    for (TInt ordinal : { KSetSizeInTwips, KSetSizeInPixels, KClose, KCreate, KConstructor, KGetBackgroundSurface }) {
        if (!iLibrary.Lookup(ordinal))
            User::Leave(KErrNotSupported);
    }
    Function<TConstructor>(iLibrary, KConstructor)(iWindow);
    User::LeaveIfError(Function<TCreate>(iLibrary, KCreate)(iWindow, aSize, aSize, 0, *this));
    iCreated = ETrue;
}

CPageSurface::~CPageSurface()
{
    if (iCreated)
        Function<TClose>(iLibrary, KClose)(iWindow);
    Unregister();
    iLibrary.Close();
}

void CPageSurface::SetSize(const TSize& aSize)
{
    Function<TSetSize>(iLibrary, KSetSizeInPixels)(iWindow, aSize);
    Function<TSetSize>(iLibrary, KSetSizeInTwips)(iWindow, aSize);
}

TInt CPageSurface::SurfaceWasSetForWindow(const TAny* aWindow, TBool)
{
    TSurface surface;
    Mem::FillZ(&surface, sizeof(surface));
    surface.iSize = sizeof(surface);
    if (!Function<TGetBackgroundSurface>(iLibrary, KGetBackgroundSurface)(aWindow, surface))
        return KErrNotFound;
    Unregister();
    // Without it, updates before the browser shows the surface are lost.
    Mem::Copy(iSurface, surface.iId, sizeof(iSurface));
    const TInt error = iWindows.RegisterSurface(iSurface);
    iRegistered = error == KErrNone;
    BrowserLog("page surface %08x:%08x:%08x:%08x extent=%d,%d,%d,%d viewport=%d,%d,%d,%d orientation=%d registered=%d",
        unsigned(iSurface[0]), unsigned(iSurface[1]), unsigned(iSurface[2]), unsigned(iSurface[3]),
        int(surface.iExtent[0]), int(surface.iExtent[1]), int(surface.iExtent[2]), int(surface.iExtent[3]),
        int(surface.iViewport[0]), int(surface.iViewport[1]), int(surface.iViewport[2]), int(surface.iViewport[3]),
        int(surface.iOrientation), error);
    iObserver.PageSurfaceChanged(surface);
    return KErrNone;
}

void CPageSurface::SurfaceWillBeRemovedForWindow(const TAny*, TBool)
{
    Unregister();
}

void CPageSurface::Unregister()
{
    if (iRegistered)
        iWindows.UnregisterSurface(iSurface);
    iRegistered = EFalse;
}
