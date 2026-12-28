// The engine process: carries out a browser's commands on its WebViews.
#pragma once

#include "client/EngineChannel.h"
#include "EngineTouches.h"
#include "EngineDownloads.h"
#include "NativeHeapDelete.h"
#include "NetworkConnection.h"

#include <WebKitSymbian.h>
#include <e32base.h>

class CEngineView;
class CEngineWindows;
class CRunLoopDriver;

// The texts of a dialog's reply.
class CDialogReply {
public:
    CDialogReply() = default;
    CDialogReply(const CDialogReply&) = delete;
    ~CDialogReply();
    void AddL(const TDesC& aText);
    TPtrC Text(TInt aIndex) const { return aIndex < iTexts.Count() ? TPtrC(*iTexts[aIndex]) : TPtrC(); }

private:
    RPointerArray<HBufC> iTexts;
};

class CEngineProcess final : public CBase, private MEngineChannelObserver, private MNetworkConnectionObserver {
public:
    SYMBIAN_BROWSER_NATIVE_DELETE
    static CEngineProcess* NewL();
    ~CEngineProcess();

    CEngineChannel& Channel() { return *iChannel; }
    CEngineWindows& Windows() { return *iWindows; }
    CEngineDownloads& Downloads() { return *iDownloads; }
    EngineProtocol::TClient Client() const { return iClient; }
    // For a dialog; WebCore must not be entered again until it closes.
    TBool IsWaiting() const { return iDialog != nullptr; }
    CEngineView* View(TInt aIdentifier) const;
    const TDesC& ConnectionName() const { return iNetwork->Name(); }
    const CEngineView* FocusedView() const { return iFocused; }
    void UpdateState(const CEngineView& aView);
    // Replaces the position of a drag by the latest one of the same gesture.
    void TakeDrag(TInt aPointer, TInt aGesture, TInt32& aPosition);

    TInt NextDialog() const { return iLastDialog + 1; }
    // Shows a dialog in the browser and runs a nested loop until it closes.
    // Returns its result: positive if accepted, zero if cancelled.
    TInt RunDialog(TInt aView, EngineProtocol::TDialog aKind, const WebKitSymbian::Text* aTexts, TInt aCount,
        TInt a0, TInt a1, CDialogReply& aReply);
    void CancelDialog(TInt aDialog);

private:
    class CClientWatcher;
    struct TPendingDialog {
        TInt iIdentifier;
        TInt iResult;
        TBool iDone;
        CDialogReply* iReply;
        CActiveSchedulerWait* iWait;
        TPendingDialog* iOuter;
    };

    CEngineProcess() = default;
    void ConstructL();
    void LoadL(CEngineView& aView, const TDesC& aUrl);
    void FinishDialog(TInt aDialog, TInt aResult, const CEngineTexts* aTexts);

    void HandleMessageL(const EngineProtocol::TMessage& aMessage, const CEngineTexts& aTexts) final;
    TBool CanHandleMessage(const EngineProtocol::TMessage& aMessage) const final;
    void NetworkConnectionReady(TInt aError) final;

    EngineProtocol::TClient iClient { EngineProtocol::EPhoneBrowser };
    CEngineChannel* iChannel { nullptr };
    CEngineWindows* iWindows { nullptr };
    CEngineDownloads* iDownloads { nullptr };
    RChunk iStateChunk;
    EngineProtocol::TState* iState { nullptr };
    RSemaphore iSync;
    TEngineTouches iTouches;
    CClientWatcher* iWatcher { nullptr };
    CRunLoopDriver* iRunLoop { nullptr };
    CNetworkConnection* iNetwork { nullptr };
    RPointerArray<CEngineView> iViews;
    CEngineView* iFocused { nullptr };
    // Loads that wait for the connection.
    struct TPendingLoad {
        TInt iView;
        HBufC* iUrl;
    };
    RArray<TPendingLoad> iPendingLoads;
    TPendingDialog* iDialog { nullptr };
    TInt iLastDialog { 0 };
};
