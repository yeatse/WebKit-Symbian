// The browser control the phone's browser sees, showing a view of the engine
// process.
#ifndef ENGINE_BRCTL_H
#define ENGINE_BRCTL_H

#include "EngineClient.h"
#include "PageImage.h"
#include "PageInput.h"
#include "PageWindow.h"

#include <aknappui.h>
#include <brctlinterface.h>

class CAknPopupList;
class CEngineDownloads;
class CFbsBitmap;

// The browser window's own back and forward list. No public header has it;
// the order is that of its virtual function table.
class MHistoryObserver
    {
public:
    virtual void AddEntry() = 0;
    virtual void SetUrlL(const TDesC8& aUrl) = 0;
    virtual void SetTitle(const TDesC& aTitle) = 0;
    };

// The browser window's popup menus. No public header has it; the order is that
// of its virtual function table.
class MContextMenuObserver
    {
public:
    enum TMenu
        {
        ELink = 1,
        EFieldCutCopy,
        EFieldCutCopyPaste,
        EFieldPaste,
        EImage = 7,
        EPage,
        EImageLink
        };
    virtual void ShowMenuL(TInt aMenu, const TPoint& aPosition, const TDesC& aText) = 0;
    virtual void Reserved(TInt) = 0;
    virtual void SendL(TInt aType, const TDesC& aUrl) = 0;
    };

// The page as an application, for "Install as application". No public header
// has it. The browser frees what is in it.
struct TWebApplication
    {
    RBuf iTitle;
    RBuf iIconUrl;
    RBuf iUnused[2];
    HBufC* iUrl; // The browser panics without one.
    TInt iUnused2;
    TInt iCapable; // 100 for a page that says it is one
    };

// The browser window's address bar, which gives its place to the page while a
// finger moves the page. No public header has it; the order is that of its
// virtual function table, of which more follows.
class MGestureObserver
    {
public:
    enum TDirection { EDown = 1, EUp };
    // Moves the bar and the page by the change of aY since the last call. In
    // the other direction, or after zero, it only takes the position.
    virtual TInt HandleDrag(TInt aDirection, TInt aX, TInt aY) = 0;
    virtual TInt ShowPage(TInt aReserved, TBool aHideBar) = 0;
    };

class CEngineBrCtl : public CBrCtlInterface, public MEngineView, public MPageWindowObserver
    {
public:
    struct TObservers
        {
        MBrCtlSoftkeysObserver* iSoftkeys;
        MBrCtlLinkResolver* iLinkResolver;
        MBrCtlSpecialLoadObserver* iSpecialLoad;
        MBrCtlLayoutObserver* iLayout;
        MBrCtlDialogsProvider* iDialogs;
        MBrCtlWindowObserver* iWindow;
        MBrCtlDownloadObserver* iDownload;
        };
    static CEngineBrCtl* NewL(CCoeControl* aParent, const TRect& aRect, TUint aCapabilities, TUint aCommandBase, const TObservers& aObservers);
    ~CEngineBrCtl();

    TUint Capabilities() const { return iCapabilities; }
    const TObservers& Observers() const { return iObservers; }

    // CBrowserControlExtension's: the browser window comes and goes.
    void SendRect();
    void SetActive(TBool aActive);
    void SetHistoryObserver(MHistoryObserver* aObserver);
    void SetContextMenuObserver(MContextMenuObserver* aObserver);
    void SelectText();
    void GetWebApplication(TWebApplication& aApplication) const;
    void SetGestureObserver(MGestureObserver* aObserver) { iGestures = aObserver; }
    void LoadHistoryUrl(const TDesC8& aUrl);
    void SetCacheSize(TInt aBytes);

    // CBrCtlInterface
    void HandleCommandL(TInt aCommand);
    TSize ContentSize();
    void SetBrowserSettingL(TUint aSetting, TUint aValue);
    TUint BrowserSettingL(TUint aSetting);
    void LoadDataL(const TDesC& aUrl, const TDesC8& aData, const TDataType& aDataType, TUid aCharsetUid);
    void InitLoadDataL(const TDesC& aUrl, const TDataType& aDataType, TUid aCharsetUid, TUint aContentLength,
        MBrCtlDataLoadSupplier* aSupplier, MBrCtlDataLoadConsumer** aConsumer);
    void LoadUrlL(const TDesC& aUrl, TInt aApId, TBrCtlDefs::TBrCtlCacheMode aCacheMode);
    void LoadFileL(const TDesC& aFileName);
    void LoadFileL(RFile& aFileHandle);
    RPointerArray<TBrCtlWmlServiceOption>* WMLOptionMenuItemsL();
    void AddOptionMenuItemsL(CEikMenuPane& aMenuPane, TInt aResourceId, TInt aAfter);
    TUint ClearCache();
    TBool IsUrlInCache(TDesC& aUrl);
    TInt ClearItemInCache(TDesC& aUrl);
    HBufC* PageInfoLC(TBrCtlDefs::TBrCtlPageInfo aInfo);
    TBool NavigationAvailable(TBrCtlDefs::TBrCtlNavigationDirection aDirection);
    TUint16 SaveToFileL(const TDesC& aFileName);
    const TCertInfo* CertInfo();
    void AddLoadEventObserverL(MBrCtlLoadEventObserver* aObserver);
    void RemoveLoadEventObserver(MBrCtlLoadEventObserver* aObserver);
    TInt ImageCountL();
    TBrCtlDefs::TBrCtlElementType FocusedElementType();
    void AddStateChangeObserverL(MBrCtlStateChangeObserver* aObserver);
    void RemoveStateChangeObserver(MBrCtlStateChangeObserver* aObserver);
    HBufC* VersionInfoLC(TBrCtlDefs::TBrCtlVersionInfo aInfo);
    void SetSelfDownloadContentTypesL(TDesC& aTypes);
    void SetParamL(TBrCtlDefs::TBrCtlParams aParam, const TDesC& aValue);
    void LoadSavedPageL(const TDesC& aUid, TDesC& aBuffer);
    RArray<TUint>* ZoomLevels() const;
    int FindKeyword(const TDesC& aKeyword);
    TBrCtlDefs::TBrCtlFindResponse FindKeywordAgain(TBool aForward);
    const RPointerArray<TBrCtlSubscribeTo>& SubscribeToMenuItemsL();
    TSize MinimumSize();
    TKeyResponse OfferKeyEventL(const TKeyEvent& aKeyEvent, TEventCode aType);
    void SetFocus(TBool aFocus, TDrawNow aDrawNow);
    TBool OkToExit();
    void HandleDownloadCommandL(TUint16 aTransaction, TBrCtlDefs::TBrCtlDownloadCmd aCommand);
    CGulIcon* GetBitmapData(const TDesC& aUrl, TBrCtlDefs::TBrCtlBitmapInfo aInfo);
    void AddCommandObserverL(MBrCtlCommandObserver* aObserver);
    void RemoveCommandObserver(MBrCtlCommandObserver* aObserver);
    MWidgetExtension* CreateWidgetExtensionL(MWidgetCallback& aCallback);
    TBrCtlImageCarrier* FocusedImageLC();
    void PostUrlL(const TDesC& aUrl, const TDesC8& aContentType, const TDesC8& aPostData, const TDesC8* aBoundary, TAny* aReserved);
    void TakeSnapshotL(CFbsBitmap& aSnapshot);
    TBool IsSynchRequestPending();

    // CCoeControl
    void MakeVisible(TBool aVisible);
    TCoeInputCapabilities InputCapabilities() const;

private:

    // The phone's browser changes the shape of the window the control itself
    // draws to, which must therefore be the parent's. The page is in iPage.

    CEngineBrCtl(TUint aCapabilities, TUint aCommandBase, const TObservers& aObservers);
    void ConstructL(CCoeControl* aParent, const TRect& aRect);
    CEngineChannel& Channel() const { return iClient->Channel(); }
    void CreateView();
    void SetVisible();
    TRect PageRect() const;
    void SetFullscreen(TBool aFullscreen, TBool aLandscape = EFalse);
    void LeaveFullscreen();
    void ReportLoadEvent(TBrCtlDefs::TBrCtlLoadEvent aEvent, TUint aSize = 0);
    void ReportTitle();
    HBufC* PaneTitleLC();
    void UpdateSoftkeys();
    TInt SelectL(const CEngineTexts& aItems, TInt aSelected);
    void ReportHistoryL(TBool aAdded);
    void ReportState(TBrCtlDefs::TBrCtlState aState, TInt aValue);
    void SetText(HBufC*& aStore, const TDesC& aText);
    void HandleProgress(TBool aLoading, TInt aPercent);
    void ReportContentDisplayed();
    TBool RunDialogL(TInt aDialog, TInt aKind, TInt aArgument, const CEngineTexts& aTexts);
    void AlertL(const TDesC& aMessage);
    void ShowContextMenuL(const TInt32* aArguments, const CEngineTexts& aTexts);
    void MoveAddressBar(const TPointerEvent& aEvent, const TPoint& aScreen);
    void SaveImageL();
    void SendImageL();
    void HandleDownloadFinishedL(TInt aIdentifier, TInt aFailure, TInt aError);

    // MEngineView
    void HandleEngineEventL(const EngineProtocol::TMessage& aMessage, const CEngineTexts& aTexts);
    void EngineRestarted();
    void EngineFailed();

    // MPageWindowObserver
    void HandlePagePointer(const TPointerEvent& aEvent);

    // CCoeControl
    TInt CountComponentControls() const;
    CCoeControl* ComponentControl(TInt aIndex) const;
    void SizeChanged();
    void PositionChanged();
    void FocusChanged(TDrawNow aDrawNow);
    void HandleResourceChange(TInt aType);
    TTypeUid::Ptr MopSupplyObject(TTypeUid aId);

    void TakeFocus();

    TUint iCapabilities;
    TUint iCommandBase;
    TObservers iObservers;
    RPointerArray<MBrCtlLoadEventObserver> iLoadObservers;
    RPointerArray<MBrCtlStateChangeObserver> iStateObservers;
    RPointerArray<MBrCtlCommandObserver> iCommandObservers;

    CEngineClient* iClient;
    CEngineDownloads* iDownloads;
    CPageWindow* iPage;
    CPageInput* iInput;
    TInt iView;
    TRect iSentRect;
    TBool iFailed;
    TBool iClosing;

    HBufC* iUrl;
    HBufC* iTitle;
    HBufC* iLink; // of the menu that opened last
    TBool iReportingTitle;
    HBufC* iFind;
    enum { KSettings = TBrCtlDefs::ESettingsMaxEnum };
    TUint iSettings[KSettings];
    TBool iLoading;
    TBool iAwaitingContent;
    MHistoryObserver* iHistory;
    MContextMenuObserver* iContextMenus;
    CPageImage* iImage;
    MGestureObserver* iGestures;
    enum { ENoDrag, EDragStarts, EDragMoves } iDrag;
    TPoint iDragPoint; // on the screen
    TUint iDragStart;
    TInt iDragLength; // in one direction
    TInt iBarDirection; // of the last move in this drag
    CAknPopupList* iPopup;
    TBool iHistoryLoad; // of an entry the browser already has
    TInt iPercent;
    TBool iCanGoBack;
    TBool iCanGoForward;
    TUint16 iTransaction;
    TInt iDownload;
    mutable RArray<TUint> iZoomLevels;
    RPointerArray<TBrCtlSubscribeTo> iSubscribeTo;
    RPointerArray<TBrCtlWmlServiceOption> iWmlOptions;

    TBool iFullscreen;
    CAknAppUiBase::TAppUiOrientation iOrientation; // before the full screen
    TBool iShown;
    TBool iInactive;
    };

#endif
