#include "EngineClient.h"
#include "Trace.h"

#include <coemain.h>
#include <hal.h>

using namespace EngineProtocol;

_LIT(KEngineName, "brwebkit.exe");

// An engine that dies this often within a minute is not started again.
const TInt KMaximumRestarts = 3;
const TInt KRestartWindowSeconds = 60;
const TInt KSyncTimeout = 400000;

static CEngineClient* gClient;

class CEngineClient::CWatcher : public CActive
    {
public:
    CWatcher(CEngineClient& aClient)
        : CActive(EPriorityHigh), iClient(aClient)
        {
        CActiveScheduler::Add(this);
        }
    ~CWatcher() { Cancel(); }
    void Start()
        {
        iClient.iProcess.Logon(iStatus);
        SetActive();
        }

private:
    void RunL() { iClient.EngineDied(); }
    void DoCancel() { iClient.iProcess.LogonCancel(iStatus); }
    CEngineClient& iClient;
    };

CEngineClient* CEngineClient::OpenL()
    {
    if (!gClient)
        {
        CEngineClient* client = new (ELeave) CEngineClient;
        CleanupStack::PushL(client);
        client->ConstructL();
        CleanupStack::Pop(client);
        gClient = client;
        }
    ++gClient->iUsers;
    return gClient;
    }

void CEngineClient::Close()
    {
    if (--iUsers)
        return;
    gClient = NULL;
    delete this;
    }

CEngineClient::CEngineClient()
    {
    }

CEngineClient::~CEngineClient()
    {
    if (iChannel)
        iChannel->Send(EExit, 0);
    Shutdown();
    delete iWatcher;
    iViews.Close();
    iPageGroup.Close();
    }

void CEngineClient::ConstructL()
    {
    iPageGroup = RWindowGroup(CCoeEnv::Static()->WsSession());
    User::LeaveIfError(iPageGroup.Construct(reinterpret_cast<TUint32>(&iPageGroup), EFalse));
    iPageGroup.AutoForeground(EFalse);
    iPageGroup.EnableReceiptOfFocus(EFalse);
    StartL();
    }

// The browser makes a hole in its own window where the page is.
void CEngineClient::PlacePageGroup()
    {
    RWsSession& ws = CCoeEnv::Static()->WsSession();
    const TInt browser = CCoeEnv::Static()->RootWin().Identifier();
    const TInt priority = ws.GetWindowGroupOrdinalPriority(browser);
    CArrayFixFlat<TInt>* groups = new CArrayFixFlat<TInt>(16);
    if (!groups)
        return;
    if (ws.WindowGroupList(priority, groups) == KErrNone)
        {
        TInt own = KErrNotFound;
        TInt other = KErrNotFound;
        for (TInt i = 0; i < groups->Count(); ++i)
            {
            if (groups->At(i) == iPageGroup.Identifier())
                own = i;
            else if (groups->At(i) == browser)
                other = i;
            }
        if (other >= 0 && own != other + 1)
            iPageGroup.SetOrdinalPosition(own >= 0 && own < other ? other : other + 1, priority);
        }
    delete groups;
    }

TDrag* CEngineClient::Drags() const
    {
    return iState ? reinterpret_cast<TDrag*>(iStateChunk.Base() + KDragsOffset) : NULL;
    }

void CEngineClient::AddTouch(const TTouch& aTouch)
    {
    if (!iState || !iTouch.Handle())
        return;
    TTouches& touches = *reinterpret_cast<TTouches*>(iStateChunk.Base() + KTouchesOffset);
    touches.iTouches[touches.iWritten % KTouchSlots] = aTouch;
    // The members are volatile, which is enough on one core.
    ++touches.iWritten;
    iTouch.Signal();
    }

void CEngineClient::Shutdown()
    {
    if (iWatcher)
        iWatcher->Cancel();
    delete iChannel;
    iChannel = NULL;
    iProcess.Close();
    iStateChunk.Close();
    iSync.Close();
    iTouch.Close();
    iState = NULL;
    iReady = EFalse;
    }

void CEngineClient::StartL()
    {
    iLastStart = User::NTickCount();
    iChannel = new (ELeave) CEngineChannel(*this);
    iChannel->ConstructL();
    // Without a name, but global: only such objects pass to another process.
    User::LeaveIfError(iChannel->Outgoing().CreateGlobal(KNullDesC, KQueueSlots, sizeof(TMessage)));
    User::LeaveIfError(iChannel->Incoming().CreateGlobal(KNullDesC, KQueueSlots, sizeof(TMessage)));
    User::LeaveIfError(iStateChunk.CreateGlobal(KNullDesC, KSharedLength, KSharedLength));
    iState = reinterpret_cast<TState*>(iStateChunk.Base());
    User::LeaveIfError(iSync.CreateGlobal(KNullDesC, 0));
    User::LeaveIfError(iTouch.CreateGlobal(KNullDesC, 0));

    TInt error = iProcess.Create(KEngineName, KNullDesC);
    Trace("engine process created:", error);
    User::LeaveIfError(error);
    error = iProcess.SetParameter(ECommandQueueSlot, iChannel->Outgoing());
    if (!error)
        error = iProcess.SetParameter(EEventQueueSlot, iChannel->Incoming());
    if (!error)
        error = iProcess.SetParameter(EStateChunkSlot, iStateChunk);
    if (!error)
        error = iProcess.SetParameter(ESyncSemaphoreSlot, iSync);
    if (!error)
        error = iProcess.SetParameter(ETouchSemaphoreSlot, iTouch);
    TPckgBuf<TProcessId> identifier(RProcess().Id());
    if (!error)
        error = iProcess.SetParameter(EClientProcessSlot, identifier);
    if (!error)
        error = iProcess.SetParameter(EVersionSlot, KVersion);
    if (error)
        {
        Trace("engine parameters:", error);
        iProcess.Kill(error);
        User::Leave(error);
        }
    if (!iWatcher)
        iWatcher = new (ELeave) CWatcher(*this);
    iWatcher->Start();
    iChannel->StartReceiving();
    iProcess.Resume();
    }

void CEngineClient::EngineDied()
    {
    TBuf8<80> text;
    text.Copy(iProcess.ExitCategory());
    text.Insert(0, _L8("engine died, "));
    text.AppendFormat(_L8(", type %d, reason"), iProcess.ExitType());
    Trace(reinterpret_cast<const char*>(text.PtrZ()), iProcess.ExitReason());
    TInt period = 1000;
    HAL::Get(HAL::ENanoTickPeriod, period);
    TInt seconds = TInt(TInt64(User::NTickCount() - iLastStart) * period / 1000000);
    if (seconds > KRestartWindowSeconds)
        iRestarts = 0;
    iDownloads.EngineDied();
    Shutdown();
    TInt error = KErrGeneral;
    if (++iRestarts <= KMaximumRestarts)
        {
        TRAP(error, StartL());
        if (error)
            Shutdown();
        }
    if (error)
        {
        // The controls keep a channel to send to, with nobody at its end.
        iChannel = new CEngineChannel(*this);
        if (iChannel)
            iChannel->Stop();
        }
    for (TInt i = iViews.Count() - 1; i >= 0; --i)
        {
        if (i >= iViews.Count())
            continue;
        if (error)
            iViews[i].iView->EngineFailed();
        else
            iViews[i].iView->EngineRestarted();
        }
    }

TInt CEngineClient::AddViewL(MEngineView& aView)
    {
    TView view;
    view.iIdentifier = ++iLastView;
    view.iView = &aView;
    iViews.AppendL(view);
    return view.iIdentifier;
    }

TBool CEngineClient::HasView(TInt aIdentifier) const
    {
    for (TInt i = 0; i < iViews.Count(); ++i)
        {
        if (iViews[i].iIdentifier == aIdentifier)
            return ETrue;
        }
    return EFalse;
    }

void CEngineClient::RemoveView(TInt aIdentifier)
    {
    for (TInt i = 0; i < iViews.Count(); ++i)
        {
        if (iViews[i].iIdentifier == aIdentifier)
            {
            iViews.Remove(i);
            return;
            }
        }
    }

TBool CEngineClient::CanHandleMessage(const TMessage&) const
    {
    return ETrue;
    }

void CEngineClient::HandleMessageL(const TMessage& aMessage, const CEngineTexts& aTexts)
    {
    if (aMessage.iType == EReady)
        {
        iReady = ETrue;
        return;
        }
    if (iDownloads.HandleEngineEventL(*iChannel, aMessage, aTexts, reinterpret_cast<const TUint8*>(iState + 1)))
        return;
    for (TInt i = 0; i < iViews.Count(); ++i)
        {
        if (iViews[i].iIdentifier == aMessage.iView)
            {
            iViews[i].iView->HandleEngineEventL(aMessage, aTexts);
            return;
            }
        }
    }

void CEngineClient::Sync()
    {
    if (!iReady || !iState)
        return;
    iChannel->Send(ESync, 0, ++iSyncSequence);
    while (iState->iSynced != iSyncSequence)
        {
        if (iSync.Wait(KSyncTimeout) != KErrNone)
            return;
        }
    }

void CEngineClient::ReadState(TState& aState) const
    {
    if (!iState)
        {
        Mem::FillZ(&aState, sizeof(aState));
        return;
        }
    for (TInt attempt = 0; attempt < 20; ++attempt)
        {
        TInt before = iState->iSequence;
        if (!(before & 1))
            {
            Mem::Copy(&aState, iState, sizeof(aState));
            if (iState->iSequence == before)
                return;
            }
        User::After(1000);
        }
    Mem::Copy(&aState, iState, sizeof(aState));
    }
