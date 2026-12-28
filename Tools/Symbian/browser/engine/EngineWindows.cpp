#include "EngineWindows.h"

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
