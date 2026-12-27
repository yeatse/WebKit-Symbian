#include "EngineWindows.h"

#include "BrowserLog.h"

#include <apgwgnam.h>

namespace {
// As CONE's: redraws only when nothing else wants to run.
const TInt KEventPriority = 100;
const TInt KRedrawPriority = 50;
}

class CEngineWindows::CEvents final : public CActive {
public:
    SYMBIAN_BROWSER_NATIVE_DELETE
    CEvents(CEngineWindows& aWindows, TBool aRedraws)
        : CActive(aRedraws ? KRedrawPriority : KEventPriority)
        , iWindows(aWindows)
        , iRedraws(aRedraws)
    {
        CActiveScheduler::Add(this);
    }
    ~CEvents() { Cancel(); }
    void Start()
    {
        if (iRedraws)
            iWindows.iWs.RedrawReady(&iStatus);
        else
            iWindows.iWs.EventReady(&iStatus);
        SetActive();
    }

private:
    void RunL()
    {
        // The next request first: handling the event can run a nested loop.
        const TInt error = iStatus.Int();
        if (iRedraws) {
            if (error == KErrNone)
                iWindows.HandleRedraw();
            Start();
            return;
        }
        TWsEvent event;
        if (error == KErrNone)
            iWindows.iWs.GetEvent(event);
        Start();
        if (error == KErrNone && event.Type() == EEventPointer && event.Handle() != reinterpret_cast<TUint32>(&iWindows))
            reinterpret_cast<MEngineWindowOwner*>(event.Handle())->HandlePointer(*event.Pointer());
    }
    void DoCancel()
    {
        if (iRedraws)
            iWindows.iWs.RedrawReadyCancel();
        else
            iWindows.iWs.EventReadyCancel();
    }

    CEngineWindows& iWindows;
    TBool iRedraws;
};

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
    User::LeaveIfError(iDevice->CreateContext(iGc));
    iGroup = RWindowGroup(iWs);
    User::LeaveIfError(iGroup.Construct(reinterpret_cast<TUint32>(this), EFalse));
    iGroup.EnableReceiptOfFocus(EFalse);
    iGroup.AutoForeground(EFalse);
    CApaWindowGroupName* name = CApaWindowGroupName::NewLC(iWs);
    name->SetHidden(ETrue);
    name->SetSystem(ETrue);
    User::LeaveIfError(name->SetWindowGroupName(iGroup));
    CleanupStack::PopAndDestroy(name);
    iEvents = new (ELeave) CEvents(*this, EFalse);
    iRedraws = new (ELeave) CEvents(*this, ETrue);
    iEvents->Start();
    iRedraws->Start();
    iWs.Flush();
}

CEngineWindows::~CEngineWindows()
{
    delete iEvents;
    delete iRedraws;
    iGroup.Close();
    delete iGc;
    delete iDevice;
    iWs.Close();
}

TInt CEngineWindows::Construct(RWindow& aWindow, MEngineWindowOwner& aOwner)
{
    aWindow = RWindow(iWs);
    return aWindow.Construct(iGroup, reinterpret_cast<TUint32>(&aOwner));
}

void CEngineWindows::PlaceBehind(TInt aWindowGroup)
{
    if (!aWindowGroup)
        return;
    CArrayFixFlat<TInt>* groups = new CArrayFixFlat<TInt>(16);
    if (!groups)
        return;
    const TInt priority = iWs.GetWindowGroupOrdinalPriority(aWindowGroup);
    if (iWs.WindowGroupList(priority, groups) == KErrNone) {
        TInt own = KErrNotFound;
        TInt other = KErrNotFound;
        for (TInt i = 0; i < groups->Count(); ++i) {
            if (groups->At(i) == iGroup.Identifier())
                own = i;
            else if (groups->At(i) == aWindowGroup)
                other = i;
        }
        if (other >= 0 && own != other + 1) {
            iGroup.SetOrdinalPosition(own >= 0 && own < other ? other : other + 1, priority);
            iWs.Flush();
        }
    }
    delete groups;
}

void CEngineWindows::HandleRedraw()
{
    TWsRedrawEvent event;
    iWs.GetRedraw(event);
    if (!event.Handle() || event.Handle() == reinterpret_cast<TUint32>(this))
        return;
    reinterpret_cast<MEngineWindowOwner*>(event.Handle())->Redraw(*iGc, event.Rect());
    iWs.Flush();
}
