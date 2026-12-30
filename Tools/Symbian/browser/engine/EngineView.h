// A WebView whose pictures the browser shows, with its client calls sent over
// the channel.
#pragma once

#include "client/EngineChannel.h"
#include "DamageRegion.h"
#include "EngineWindows.h"
#include "PageSurface.h"
#if SYMBIAN_BROWSER_MEDIA
#include "MediaPlayers.h"
#endif
#include "NativeHeapDelete.h"
#include "TouchTracker.h"

#include <WebKitSymbian.h>
#include <e32base.h>

class CEngineProcess;
class CFbsBitmap;

class CEngineView final : public CBase
    , public WebKitSymbian::WebViewClient
#if SYMBIAN_BROWSER_MEDIA
    , private MNativeVideoWindow
#endif
    , private MPageSurfaceObserver {
public:
    SYMBIAN_BROWSER_NATIVE_DELETE
    static CEngineView* NewL(CEngineProcess& aProcess, TInt aIdentifier, const TRect& aRect, TInt aTouchPoints);
    ~CEngineView();

    TInt Identifier() const { return iIdentifier; }
    void HandleMessageL(const EngineProtocol::TMessage& aMessage, const CEngineTexts& aTexts);
    void LoadL(const TDesC& aUrl);
    // Whether the page's own history had the URL.
    TBool GoToHistoryL(const TDesC& aUrl);
    void WriteState(EngineProtocol::TState& aState) const;

private:
    CEngineView(CEngineProcess& aProcess, TInt aIdentifier, const TRect& aRect);
    void ConstructL(TInt aTouchPoints);

    void SetRect(const TRect& aRect);
    void SetVisible(TBool aVisible);
    void SetNativeWindow();
    void ScheduleFrame();
    void DrawFrame();
    void HandlePointer(const TInt32* aArguments);
    void HandleKey(TInt aKeyCode, TInt aCharacter, TInt aModifiers);
    void Snapshot(TInt aBitmap);
    void PaintSoftware(CFbsBitmap& aBitmap, const TDamageRegion& aRegion);

    // MPageSurfaceObserver
    void PageSurfaceChanged(const EngineProtocol::TSurface&) final;

#if SYMBIAN_BROWSER_MEDIA
    // MNativeVideoWindow
    RWindow& VideoWindow() final;
    TInt PrepareNativeVideoWindow() final;
    RWsSession& VideoSession() final;
    CWsScreenDevice& VideoDevice() final;
    TBool ShowsVideoSurface() const final { return ETrue; }
    void VideoSurfaceChanged(const TSurfaceId* aSurface, const TRect& aExtent, const TRect& aViewport) final;
    void SendVideoSurface();
#endif
    void StateChanged(EngineProtocol::TEvent aEvent);

    // WebKitSymbian::WebViewClient
    void didInvalidate(const WebKitSymbian::Rect&) final;
    void didChangeTitle(WebKitSymbian::Text) final;
    void didChangeURL(WebKitSymbian::Text) final;
    void didChangeProgress(bool, double) final;
    void didChangeEditingState() final;
    void didChangeSelection() final;
    void didCancelTouchSequence() final;
    void runJavaScriptAlert(WebKitSymbian::Text) final;
    bool runJavaScriptConfirm(WebKitSymbian::Text) final;
    bool runJavaScriptPrompt(WebKitSymbian::Text, WebKitSymbian::Text, WebKitSymbian::TextResult&) final;
    bool runAuthenticationChallenge(uint64_t, WebKitSymbian::Text, unsigned, WebKitSymbian::TextResult&, WebKitSymbian::TextResult&) final;
    void cancelAuthenticationChallenge(uint64_t) final;
    bool chooseFile(WebKitSymbian::TextResult&) final;
    WebKitSymbian::DownloadSink* takeDownload(WebKitSymbian::Text, WebKitSymbian::Text, WebKitSymbian::Text, bool) final;
    void didStartDownload(uint64_t) final;
    int chooseDownloadDestination(uint64_t, WebKitSymbian::Text, WebKitSymbian::Text, WebKitSymbian::TextResult&) final;
    WebKitSymbian::DownloadFile* createDownloadFile() final;
    void didChangeDownloadProgress(uint64_t, uint64_t, int64_t) final;
    void didFinishDownload(uint64_t, WebKitSymbian::Text, WebKitSymbian::DownloadFailure, int, int, WebKitSymbian::Text) final;
    bool opensWindows() final;
    WebKitSymbian::WebView* createWindow(bool) final;
    void showWindow() final;
    void closeWindow() final;
    void didChangeFullscreen(bool, bool) final;
    int runSelectPopup(const WebKitSymbian::Text*, int, int) final;
    void didPressLinkOrImage(int, int, WebKitSymbian::Text, WebKitSymbian::Text) final;
    void didPressPage(int, int) final;
    void didPressEditableText(int, int, unsigned) final;
    bool editCommandLabel(WebKitSymbian::EditCommand, WebKitSymbian::TextResult&) final;
#if SYMBIAN_BROWSER_MEDIA
    void setVideoUnderlayVisible(bool) final;
    WebKitSymbian::MediaPlayer* createMediaPlayer(WebKitSymbian::MediaPlayerClient&, bool aHasVideo) final;
#endif

    CEngineProcess& iProcess;
    TInt iIdentifier;
    TRect iRect; // on the screen
    class CFrame;
    CFrame* iFrame { nullptr };
    CPageSurface* iSurface { nullptr };
    WebKitSymbian::WebView* iWebView { nullptr };
    SymbianBrowser::TouchTracker iTouchTracker;
    unsigned iGesture { 0 }; // of the first finger
    uint64_t iDownload { 0 };
    TInt iAuthenticationDialog { 0 };

    CFbsBitmap* iBitmap { nullptr }; // where there is no EGL
    TDamageRegion iDirty;
    TInt iMaximumPressure { 0 };
    TBool iCommitted { EFalse }; // and not yet shown
    TUint iHistoryAdditions { 0 };
#if SYMBIAN_BROWSER_MEDIA
    EngineProtocol::TSurface iVideoSurface { }; // of size 0 if there is none
    TBool iVideoRegistered { EFalse };
    TBool iVideoVisible { EFalse };
#endif
    TBool iVisible { EFalse };
    TBool iClosing { EFalse };
    // The change comes from the input method, which needs no notice of it.
    TBool iEditingFromClient { EFalse };
};
