// The control that shows the page of the engine process, which it follows
// with the program's own dialogs.
#pragma once

#include "ContextMenu.h"
#include "client/PageImage.h"
#include "client/PageInput.h"
#include "client/PageWindow.h"

class CPageQueryDialog;

class MPageViewObserver {
public:
    virtual void PageTitleChangedL(const TDesC& aTitle) = 0;
    virtual void PageUrlChangedL(const TDesC& aUrl) = 0;
    virtual void PageProgressChanged(TBool aLoading, TInt aPercent) = 0;
    virtual void PageFoundTextL(TInt aMatches) = 0;
    // aTotal is negative if it is not known.
    virtual void PageDownloadChanged(TBool aActive, TInt aReceivedKilobytes, TInt aTotalKilobytes) = 0;
    // An index, or a negative number.
    virtual TInt PageSelectL(const MDesCArray& aItems, TInt aSelected) = 0;
    virtual void PageDialogClosedL() = 0;
    // The page takes the whole screen, held sideways for a wide video.
    virtual void PageFullscreenChangedL(TBool aFullscreen, TBool aLandscape) = 0;
    virtual void PageTouchedL() = 0;
    // From the page's menu.
    virtual void PageAddBookmarkL() = 0;
    // The engine does not start any more.
    virtual void PageEngineFailedL() = 0;
};

class CPageView final : public CCoeControl, private MEngineView, private MPageWindowObserver, private MContextMenuObserver {
public:
    ENGINE_CHANNEL_DELETE
    static CPageView* NewL(MPageViewObserver& aObserver);
    ~CPageView();

    // On the screen, as the window has the size of the page.
    void SetPageRect(const TRect& aRect);
    void LoadL(const TDesC& aUrl);
    void FindTextL(const TDesC& aText);
    void SetImagesEnabled(TBool aEnabled);
    void SetDesktopSite(TBool aEnabled);
    // A command without a text.
    void Send(EngineProtocol::TCommand aCommand, TInt aArgument = 0);

    TBool CanGoBack() const;
    TBool CanGoForward() const;
    // Of WebKitSymbian::EditCommand, on the field that has the focus.
    TBool CanEdit(TInt aCommand) const;
    // The system took the screen, or gave it back.
    void SetForeground(TBool aForeground);

    // CCoeControl
    TKeyResponse OfferKeyEventL(const TKeyEvent& aKeyEvent, TEventCode aType) override;
    TCoeInputCapabilities InputCapabilities() const override;

private:
    explicit CPageView(MPageViewObserver& aObserver)
        : iObserver(aObserver)
    {
    }
    void ConstructL();
    CEngineChannel& Channel() const { return iClient->Channel(); }
    void CreateView();

    // MEngineView
    void HandleEngineEventL(const EngineProtocol::TMessage& aMessage, const CEngineTexts& aTexts) override;
    void EngineRestarted() override;
    void EngineFailed() override;

    // MPageWindowObserver
    void HandlePagePointer(const TPointerEvent& aEvent) override;

    // MContextMenuObserver
    void ContextMenuCommandL(TInt aCommand) override;
    void SaveImageL();

    // CCoeControl
    void FocusChanged(TDrawNow aDrawNow) override;
    void HandleResourceChange(TInt aType) override;
    TTypeUid::Ptr MopSupplyObject(TTypeUid aId) override;

    // Dialogs, for which the engine waits.
    void RunDialogL(TInt aDialog, TInt aKind, TInt aArgument, const CEngineTexts& aTexts);
    TInt ShowDialogL(TInt aKind, TInt aArgument, const CEngineTexts& aTexts, CDesCArray& aReply);
    TBool QueryTextL(TDes& aText, TInt aResource, const TDesC& aPrompt, TBool aEmpty);
    TBool AuthenticateL(TInt aAttempt, const TDesC& aOrigin, CDesCArray& aReply);
    TBool ChooseFileL(CDesCArray& aReply);
    TBool ChooseDestinationL(const TDesC& aName, CDesCArray& aReply);
    void ShowDownloadResultL(TInt aFailure, TInt aError, const TDesC& aPath, const TDesC& aDescription);

    MPageViewObserver& iObserver;
    CEngineClient* iClient { nullptr };
    CPageWindow* iPage { nullptr };
    CPageInput* iInput { nullptr };
    CContextMenu* iContextMenu { nullptr };
    CPageImage* iImage { nullptr };
    TInt iView { 0 };
    TBool iForeground { ETrue };
    // For an engine that starts again.
    HBufC* iUrl { nullptr };
    TBool iImagesEnabled { ETrue };
    TBool iDesktopSite { EFalse };
    // Set while a dialog that the engine can cancel is open.
    CPageQueryDialog* iQuery { nullptr };
    TInt iDialog { 0 };
    TBool iDialogCancelled { EFalse };
    TBool* iDestroyed { nullptr };
};
