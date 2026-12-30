#include "EngineClient.h"
#include "ClientProgram.h"
#include "Trace.h"
#include "VolumeKeys.h"

#include <coemain.h>
#include <hal.h>

using namespace EngineProtocol;

// An engine that dies this often within a minute is not started again.
const TInt KMaximumRestarts = 3;
const TInt KRestartWindowSeconds = 60;
_LIT(KEngineProgram, "brwebkit.exe");

static CEngineClient* gClient;

class CEngineClient::CWatcher : public CActive
    {
public:
    ENGINE_CHANNEL_DELETE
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
        client->iVolumeKeys = CVolumeKeys::NewL(*client);
        client->StartL();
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
    delete iVolumeKeys;
    if (iChannel)
        iChannel->Send(EExit, 0);
    Shutdown();
    delete iWatcher;
    iViews.Close();
    iPageGroup.Close();
    }

RWindowGroup& CEngineClient::PageGroupL()
    {
    if (!iPageGroup.WsHandle())
        {
        iPageGroup = RWindowGroup(CCoeEnv::Static()->WsSession());
        User::LeaveIfError(iPageGroup.Construct(reinterpret_cast<TUint32>(&iPageGroup), EFalse));
        iPageGroup.AutoForeground(EFalse);
        iPageGroup.EnableReceiptOfFocus(EFalse);
        }
    return iPageGroup;
    }

// The browser's window is transparent where the page is.
void CEngineClient::PlacePageGroup(TBool aInFront)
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
        if (other >= 0 && aInFront)
            iPageGroup.SetOrdinalPosition(own >= 0 && own < other ? other - 1 : other, priority);
        else if (other >= 0 && own != other + 1)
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

// The engine and this can come from different packages.
static TInt CheckEngine()
    {
    TFileName path(_L("c:\\sys\\bin\\"));
    path.Append(KEngineProgram);
    RLibrary::TInfoBuf info;
    const TInt error = RLibrary::GetInfo(path, info);
    if (error)
        return error;
    return TInt(info().iModuleVersion & 0xFFFF) == KVersion ? KErrNone : KErrNotSupported;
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

    TInt error = CheckEngine();
    if (!error)
        error = iProcess.Create(KEngineProgram, KNullDesC);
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
        error = iProcess.SetParameter(EClientKindSlot, ClientKind());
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
    if (iFilter)
        iFilter->EngineDied();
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

void CEngineClient::MessageSent(const TMessage& aMessage)
    {
    if (!LeavesPage(aMessage.iType))
        return;
    TTouch touch;
    Mem::FillZ(&touch, sizeof(touch));
    touch.iType = KLeaveTouch;
    touch.iView = aMessage.iView;
    AddTouch(touch);
    }

void CEngineClient::HandleMessageL(const TMessage& aMessage, const CEngineTexts& aTexts)
    {
    if (aMessage.iType == EReady)
        {
        iReady = ETrue;
        return;
        }
    if (iFilter && iFilter->HandleEngineEventL(*iChannel, aMessage, aTexts, reinterpret_cast<const TUint8*>(iState + 1)))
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

TBool CEngineClient::Sync(TInt aTimeout)
    {
    if (!iReady || !iState)
        return EFalse;
    iChannel->Send(ESync, 0, ++iSyncSequence);
    while (iState->iSynced != iSyncSequence)
        {
        if (iSync.Wait(aTimeout) != KErrNone)
            return EFalse;
        }
    return ETrue;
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
