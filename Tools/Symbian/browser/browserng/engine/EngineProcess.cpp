#include "EngineProcess.h"

#include "BrowserLog.h"
#include "BrowserProfiler.h"
#include "BrowserSettings.h"
#include "ClipboardNative.h"
#include "EngineView.h"
#include "EngineWindows.h"
#include "RunLoopDriver.h"

#include <f32file.h>
#include <fbs.h>
#include <hal.h>
#include <hal_data.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

using namespace EngineProtocol;
using namespace WebKitSymbian;

namespace {

struct TDirectories {
    const char* iData; // What a person may read or edit: the settings and the log.
    const char* iResources;
};

// The engine of the phone's own browser, and that of the separate copy of it.
const TDirectories KIntegrated = { "C:/Data/BrowserEngine", "C:/resource/brwebkit" };
const TDirectories KStandalone = { "C:/Data/WebKitBrowser", "C:/resource/wkbrowserengine" };
const TUint32 KStandaloneUid = 0xE1A5C005;

const TDirectories& Directories()
{
    return RProcess().SecureId().iId == KStandaloneUid ? KStandalone : KIntegrated;
}

TBool IsNetworkUrl(const TDesC& aUrl)
{
    if (aUrl.Length() >= 2 && aUrl[1] == ':')
        return EFalse; // A drive path, C:/Data/...
    for (const TDesC& scheme : { TPtrC(_S("file:")), TPtrC(_S("about:")), TPtrC(_S("data:")), TPtrC(_S("javascript:")) }) {
        if (!aUrl.Left(scheme.Length()).CompareF(scheme))
            return EFalse;
    }
    return ETrue;
}

TInt TouchPoints()
{
    TInt points = 0;
    return HAL::Get(HALData::EPointerNumberOfPointers, points) == KErrNone ? points : 1;
}

// The data directory is private: cookies, site data and caches.
void CreateDirectoriesL(char* aDataPath, TInt aSize)
{
    RFs fs;
    User::LeaveIfError(fs.Connect());
    TFileName data;
    data.Copy(TPtrC8(reinterpret_cast<const TUint8*>(Directories().iData)));
    for (TInt i = 0; i < data.Length(); ++i) {
        if (data[i] == '/')
            data[i] = '\\';
    }
    data.Append('\\');
    fs.MkDirAll(data);
    TInt error = fs.CreatePrivatePath(EDriveC);
    fs.Close();
    if (error != KErrNone && error != KErrAlreadyExists)
        User::Leave(error);
    snprintf(aDataPath, aSize, "C:/private/%08X", static_cast<unsigned>(RProcess().SecureId().iId));
}

void ApplySettings()
{
    BrowserSettingsLoad(Directories().iData);
    const char* tier = BrowserSettingText("js-tier");
    if (!strcmp(tier, "llint"))
        setenv("JSC_useJIT", "false", 1);
    else if (!strcmp(tier, "baseline"))
        setenv("JSC_useDFGJIT", "false", 1);
    BrowserSettingsForEachJSOption([](const char* aName, const char* aValue) {
        char variable[96];
        snprintf(variable, sizeof(variable), "JSC_%s", aName);
        setenv(variable, aValue, 1);
    });
}

} // namespace

CDialogReply::~CDialogReply()
{
    for (TInt i = 0; i < iTexts.Count(); ++i)
        User::Free(iTexts[i]);
    iTexts.Close();
}

void CDialogReply::AddL(const TDesC& aText)
{
    HBufC* text = aText.AllocLC();
    iTexts.AppendL(text);
    CleanupStack::Pop(text);
}

// The engine has no use without its browser.
class CEngineProcess::CClientWatcher final : public CActive {
public:
    SYMBIAN_BROWSER_NATIVE_DELETE
    explicit CClientWatcher(const CEngineProcess& aProcess)
        : CActive(EPriorityHigh)
        , iProcess(aProcess)
    {
        CActiveScheduler::Add(this);
    }
    ~CClientWatcher()
    {
        Cancel();
        iClient.Close();
    }
    void StartL()
    {
        TPckgBuf<TProcessId> identifier;
        User::LeaveIfError(User::GetDesParameter(EClientProcessSlot, identifier));
        User::LeaveIfError(iClient.Open(identifier()));
        iClient.Logon(iStatus);
        SetActive();
    }

private:
    void RunL()
    {
        BrowserLog("browser gone (%d), exiting", iStatus.Int());
        // With a dialog open there is WebCore on the stack to come back to.
        if (iProcess.IsWaiting())
            RProcess().Terminate(KErrNone);
        CActiveScheduler::Stop();
    }
    void DoCancel() { iClient.LogonCancel(iStatus); }
    const CEngineProcess& iProcess;
    RProcess iClient;
};

CEngineProcess* CEngineProcess::NewL()
{
    CEngineProcess* self = new (ELeave) CEngineProcess;
    CleanupStack::PushL(self);
    self->ConstructL();
    CleanupStack::Pop(self);
    return self;
}

void CEngineProcess::ConstructL()
{
    iChannel = new (ELeave) CEngineChannel(*this);
    iChannel->ConstructL();
    User::LeaveIfError(iChannel->Incoming().Open(ECommandQueueSlot));
    User::LeaveIfError(iChannel->Outgoing().Open(EEventQueueSlot));
    User::LeaveIfError(iStateChunk.Open(EStateChunkSlot));
    User::LeaveIfError(iSync.Open(ESyncSemaphoreSlot));
    iState = reinterpret_cast<TState*>(iStateChunk.Base());
    User::LeaveIfError(iTouches.Open(iStateChunk.Base()));
    iDownloads = new (ELeave) CEngineDownloads(*iChannel, reinterpret_cast<TUint8*>(iState + 1));
    iWatcher = new (ELeave) CClientWatcher(*this);
    iWatcher->StartL();
    User::LeaveIfError(RFbsSession::Connect());
    iWindows = CEngineWindows::NewL();

    char dataDirectory[32];
    CreateDirectoriesL(dataDirectory, sizeof(dataDirectory));
    setenv("TMPDIR", dataDirectory, 1);
    setenv("ICU_DATA", Directories().iResources, 1);
    char fonts[64];
    snprintf(fonts, sizeof(fonts), "%s/fonts.conf", Directories().iResources);
    setenv("FONTCONFIG_FILE", fonts, 1);
    ApplySettings();
    setClipboardClient(&NativeClipboard());
    WebView::initializeProcess(dataDirectory);
    BrowserLogOpen(Directories().iData);
    BrowserLog("engine process starting");
    BrowserSettingsDescribe([](const char* aLine) { BrowserLog("%s", aLine); });
    WebView::setTimersDeferredDuringInput(BrowserSetting("timer-deferral"));
    WebView::setCompilerThreadsShareUIPriority(BrowserSetting("jit-priority"));
    WebView::setPrefersReducedMotion(BrowserSetting("reduced-motion"));
#if SYMBIAN_BROWSER_COMPOSITING
    WebView::setBackdropFiltersEnabled(BrowserSetting("backdrop-filters"));
    WebView::setSkiaCompositionEnabled(BrowserSetting("skia-compositor"));
    WebView::setGPURasterizationEnabled(BrowserSetting("gpu-raster"));
    WebView::setSharedGLContextEnabled(BrowserSetting("shared-gl-context"));
    WebView::setTouchSource(&iTouches);
    WebView::setPresentationThreadEnabled(BrowserSetting("scroll-thread"));
#endif
#if SYMBIAN_BROWSER_MEDIA
    WebView::setMediaEnabled(true);
    WebView::setCompositedVideoEnabled(true);
#endif
    WebView::setFrameStatsEnabled(BrowserSetting("frame-stats"));
    if (BrowserSetting("profile"))
        BrowserProfilerStart();
    iRunLoop = CRunLoopDriver::NewL();
    iNetwork = CNetworkConnection::NewL(*this);
    iChannel->StartReceiving();
    iChannel->Send(EReady, 0, KVersion);
}

CEngineProcess::~CEngineProcess()
{
    BrowserProfilerDump();
    delete iWatcher;
    if (iChannel)
        iChannel->Stop();
    iFocused = nullptr;
    for (TInt i = 0; i < iViews.Count(); ++i)
        delete iViews[i];
    iViews.Close();
    delete iDownloads;
    delete iRunLoop;
    delete iNetwork;
    for (TInt i = 0; i < iPendingLoads.Count(); ++i)
        User::Free(iPendingLoads[i].iUrl);
    iPendingLoads.Close();
    delete iChannel;
    delete iWindows;
    iStateChunk.Close();
    iSync.Close();
    RFbsSession::Disconnect();
}

CEngineView* CEngineProcess::View(TInt aIdentifier) const
{
    for (TInt i = 0; i < iViews.Count(); ++i) {
        if (iViews[i]->Identifier() == aIdentifier)
            return iViews[i];
    }
    return nullptr;
}

void CEngineProcess::UpdateState(const CEngineView& aView)
{
    __atomic_add_fetch(&iState->iSequence, 1, __ATOMIC_SEQ_CST);
    aView.WriteState(*iState);
    __atomic_add_fetch(&iState->iSequence, 1, __ATOMIC_SEQ_CST);
}

void CEngineProcess::TakeDrag(TInt aPointer, TInt aGesture, TInt32& aPosition)
{
    if (aPointer < 0 || aPointer >= KMaximumPointers)
        return;
    TDrag& drag = reinterpret_cast<TDrag*>(iStateChunk.Base() + KDragsOffset)[aPointer];
    // First, so that a later drag sends a message again. The members are
    // volatile, which is enough on one core.
    drag.iPending = EFalse;
    if (drag.iGesture == aGesture)
        aPosition = drag.iPosition;
}

TBool CEngineProcess::CanHandleMessage(const TMessage& aMessage) const
{
    // WebCore must not be entered again while it waits for a dialog, except
    // for the view that a new window waits for.
    return !iDialog || aMessage.iType == EDialogReply || aMessage.iType == ECreateView || aMessage.iType == EPointer || aMessage.iType == ESync || aMessage.iType == EExit;
}

void CEngineProcess::HandleMessageL(const TMessage& aMessage, const CEngineTexts& aTexts)
{
    const TInt32* args = aMessage.iArgs;
    switch (aMessage.iType) {
    case EExit:
        if (iDialog)
            RProcess().Terminate(KErrNone);
        CActiveScheduler::Stop();
        return;
    case ESync:
        __atomic_store_n(&iState->iSynced, args[0], __ATOMIC_SEQ_CST);
        iSync.Signal();
        return;
    case EDownloadTaken:
        iDownloads->Taken();
        return;
    case EDownloadStop:
        iDownloads->Stop(args[0]);
        return;
    case EDialogReply:
        FinishDialog(args[0], args[1], &aTexts);
        return;
    case ECreateView: {
        CEngineView* view = CEngineView::NewL(*this, aMessage.iView, TRect(args[0], args[1], args[2], args[3]), TouchPoints());
        CleanupStack::PushL(view);
        iViews.AppendL(view);
        CleanupStack::Pop(view);
        return;
    }
    }
    CEngineView* view = View(aMessage.iView);
    if (!view)
        return;
    switch (aMessage.iType) {
    case EDestroyView:
        if (iFocused == view)
            iFocused = nullptr;
        for (TInt i = iPendingLoads.Count() - 1; i >= 0; --i) {
            if (iPendingLoads[i].iView == aMessage.iView) {
                User::Free(iPendingLoads[i].iUrl);
                iPendingLoads.Remove(i);
            }
        }
        iViews.Remove(iViews.Find(view));
        delete view;
        return;
    case ELoadUrl:
        if (!aMessage.iArgs[0] || !view->GoToHistoryL(aTexts.At(0)))
            LoadL(*view, aTexts.At(0));
        return;
    case EFocus:
        if (args[0])
            iFocused = view;
        else if (iFocused == view)
            iFocused = nullptr;
        break;
    }
    view->HandleMessageL(aMessage, aTexts);
    // A touch reports what it changes.
    if (aMessage.iType != EPointer)
        UpdateState(*view);
}

void CEngineProcess::LoadL(CEngineView& aView, const TDesC& aUrl)
{
    if (!IsNetworkUrl(aUrl) || iNetwork->IsReady()) {
        aView.LoadL(aUrl);
        return;
    }
    TPendingLoad load { aView.Identifier(), aUrl.AllocLC() };
    iPendingLoads.AppendL(load);
    CleanupStack::Pop(load.iUrl);
    TRAPD(error, iNetwork->StartL());
    if (error != KErrNone)
        NetworkConnectionReady(error);
}

void CEngineProcess::NetworkConnectionReady(TInt)
{
    // Without a connection the load fails and the page says why.
    while (iPendingLoads.Count()) {
        TPendingLoad load = iPendingLoads[0];
        iPendingLoads.Remove(0);
        if (CEngineView* view = View(load.iView))
            TRAP_IGNORE(view->LoadL(*load.iUrl));
        User::Free(load.iUrl);
    }
}

TInt CEngineProcess::RunDialog(TInt aView, TDialog aKind, const Text* aTexts, TInt aCount, TInt a0, TInt a1, CDialogReply& aReply)
{
    CActiveSchedulerWait* wait = new CActiveSchedulerWait;
    if (!wait)
        return 0;
    TPendingDialog dialog { ++iLastDialog, 0, EFalse, &aReply, wait, iDialog };
    iDialog = &dialog;
    for (TInt i = 0; i < aCount; ++i)
        iChannel->SendText(aView, TPtrC(reinterpret_cast<const TText*>(aTexts[i].characters), aTexts[i].length));
    iChannel->Send(EDialog, aView, dialog.iIdentifier, aKind, a0, a1);
    wait->Start();
    iDialog = dialog.iOuter;
    User::Free(wait);
    iChannel->Resume();
    return dialog.iResult;
}

void CEngineProcess::FinishDialog(TInt aDialog, TInt aResult, const CEngineTexts* aTexts)
{
    TPendingDialog* dialog = iDialog;
    while (dialog && dialog->iIdentifier != aDialog)
        dialog = dialog->iOuter;
    if (!dialog || dialog->iDone)
        return;
    dialog->iDone = ETrue;
    dialog->iResult = aResult;
    if (aTexts) {
        for (TInt i = 0; i < aTexts->Count(); ++i)
            TRAP_IGNORE(dialog->iReply->AddL(aTexts->At(i)));
    }
    dialog->iWait->AsyncStop();
}

void CEngineProcess::CancelDialog(TInt aDialog)
{
    FinishDialog(aDialog, 0, nullptr);
}

namespace {

void RunL()
{
    CActiveScheduler* scheduler = new (ELeave) CActiveScheduler;
    CleanupStack::PushL(scheduler);
    CActiveScheduler::Install(scheduler);
    CEngineProcess* process = CEngineProcess::NewL();
    CleanupStack::PushL(process);
    CActiveScheduler::Start();
    BrowserLog("engine process exiting");
    CleanupStack::PopAndDestroy(process);
    CleanupStack::PopAndDestroy(scheduler);
}

} // namespace

int main()
{
    CTrapCleanup* cleanup = CTrapCleanup::New();
    if (!cleanup)
        return KErrNoMemory;
    TRAPD(error, RunL());
    delete cleanup;
    return error;
}
