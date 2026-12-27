#include "EngineWindows.h"

#include "../EngineProtocol.h"
#include "BrowserLog.h"

#include <apgwgnam.h>

CEngineWindows* CEngineWindows::NewL()
{
    CEngineWindows* self = new (ELeave) CEngineWindows;
    CleanupStack::PushL(self);
    self->ConstructL();
    CleanupStack::Pop(self);
    return self;
}

void CEngineWindows::ConstructL()
{
    User::LeaveIfError(iWs.Connect());
    iDevice = new (ELeave) CWsScreenDevice(iWs);
    User::LeaveIfError(iDevice->Construct());
    iGroup = RWindowGroup(iWs);
    User::LeaveIfError(iGroup.Construct(reinterpret_cast<TUint32>(this), EFalse));
    iGroup.EnableReceiptOfFocus(EFalse);
    iGroup.AutoForeground(EFalse);
    CApaWindowGroupName* name = CApaWindowGroupName::NewLC(iWs);
    name->SetHidden(ETrue);
    name->SetSystem(ETrue);
    User::LeaveIfError(name->SetWindowGroupName(iGroup));
    CleanupStack::PopAndDestroy(name);
    iWs.Flush();
    iSurfacesError = iSurfaces.Open();
    if (iSurfacesError != KErrNone)
        BrowserLog("window server's surface calls unavailable (%d)", iSurfacesError);
}

CEngineWindows::~CEngineWindows()
{
    if (iSurfacesError == KErrNone)
        iSurfaces.Close();
    iGroup.Close();
    delete iDevice;
    iWs.Close();
}

TInt CEngineWindows::ConstructHidden(RWindow& aWindow, const TSize& aSize)
{
    aWindow = RWindow(iWs);
    const TInt error = aWindow.Construct(iGroup, reinterpret_cast<TUint32>(&aWindow));
    if (error != KErrNone)
        return error;
    aWindow.SetExtent(TPoint(), aSize);
    aWindow.SetVisible(EFalse);
    aWindow.Activate();
    return KErrNone;
}

TInt CEngineWindows::RegisterSurface(const TUint32* aIdentifier)
{
    if (iSurfacesError != KErrNone)
        return iSurfacesError;
    return iSurfaces.RegisterSurface(iWs, 0, *reinterpret_cast<const TSurfaceId*>(aIdentifier));
}

void CEngineWindows::UnregisterSurface(const TUint32* aIdentifier)
{
    if (iSurfacesError == KErrNone)
        iSurfaces.UnregisterSurface(iWs, 0, *reinterpret_cast<const TSurfaceId*>(aIdentifier));
}

TBool CEngineWindows::GetBackgroundSurface(const RWindow& aWindow, EngineProtocol::TSurface& aSurface) const
{
    Mem::FillZ(&aSurface, sizeof(aSurface));
    aSurface.iSize = sizeof(aSurface);
    return iSurfacesError == KErrNone
        && iSurfaces.GetBackgroundSurface(aWindow, reinterpret_cast<TSurfaceConfiguration&>(aSurface)) == KErrNone;
}
