// The browser control the phone's browser sees, showing a view of the engine
// process. Also the editor of the page's fields for the input methods.
#ifndef BROWSERNG_ENGINE_BRCTL_H
#define BROWSERNG_ENGINE_BRCTL_H

#include "EngineClient.h"
#include "PageWindow.h"

#include <brctlinterface.h>
#include <fepbase.h>

class CAknEdwinState;
class CAknPopupList;
class CAknExtendedInputCapabilities;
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

class CEngineBrCtl : public CBrCtlInterface, public MEngineView, public MPageWindowObserver, public MCoeFepAwareTextEditor, public MCoeFepAwareTextEditor_Extension1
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
    void LoadHistoryUrl(const TDesC8& aUrl);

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
    void HandleDownloadFinishedL(TInt aIdentifier, TInt aFailure, TInt aError);

    // MEngineView
    void HandleEngineEventL(const EngineProtocol::TMessage& aMessage, const CEngineTexts& aTexts);
    void EngineRestarted();
    void EngineFailed();

    // MPageWindowObserver
    void HandlePagePointer(const TPointerEvent& aEvent);
    TUint32 PointerTime() const;

    // CCoeControl
    TInt CountComponentControls() const;
    CCoeControl* ComponentControl(TInt aIndex) const;
    void SizeChanged();
    void PositionChanged();
    void FocusChanged(TDrawNow aDrawNow);
    void HandleResourceChange(TInt aType);
    TTypeUid::Ptr MopSupplyObject(TTypeUid aId);

    // The page's fields
    const EngineProtocol::TState& State() const;
    void TakeFocus();
    void UpdateEditorL();
    void ReportEditorEventL(TInt aEvent);
    void RevealCaret();
    void SendComposition(TInt aCommand, const TDesC& aText, TInt aCursor);

    // MCoeFepAwareTextEditor
    void StartFepInlineEditL(const TDesC& aText, TInt aCursor, TBool aCursorVisibility, const MFormCustomDraw* aCustomDraw,
        MFepInlineTextFormatRetriever& aFormat, MFepPointerEventHandlerDuringInlineEdit& aPointer);
    void UpdateFepInlineTextL(const TDesC& aText, TInt aCursor);
    void SetInlineEditingCursorVisibilityL(TBool aVisible);
    void CancelFepInlineEdit();
    TInt DocumentLengthForFep() const;
    TInt DocumentMaximumLengthForFep() const;
    void SetCursorSelectionForFepL(const TCursorSelection& aSelection);
    void GetCursorSelectionForFep(TCursorSelection& aSelection) const;
    void GetEditorContentForFep(TDes& aContent, TInt aPosition, TInt aLength) const;
    void GetFormatForFep(TCharFormat& aFormat, TInt aPosition) const;
    void GetScreenCoordinatesForFepL(TPoint& aBaseLine, TInt& aHeight, TInt& aAscent, TInt aPosition) const;
    void DoCommitFepInlineEditL();
    MCoeFepAwareTextEditor_Extension1* Extension1(TBool& aSetToTrue);
    // MCoeFepAwareTextEditor_Extension1
    void SetStateTransferingOwnershipL(CState* aState, TUid aTypeSafetyUid);
    CState* State(TUid aTypeSafetyUid);
    void StartFepInlineEditL(TBool& aSetToTrue, const TCursorSelection& aSelection, const TDesC& aText, TInt aCursor,
        TBool aCursorVisibility, const MFormCustomDraw* aCustomDraw, MFepInlineTextFormatRetriever& aFormat,
        MFepPointerEventHandlerDuringInlineEdit& aPointer);
    void SetCursorType(TBool& aSetToTrue, const TTextCursor& aCursor);

    TUint iCapabilities;
    TUint iCommandBase;
    TObservers iObservers;
    RPointerArray<MBrCtlLoadEventObserver> iLoadObservers;
    RPointerArray<MBrCtlStateChangeObserver> iStateObservers;
    RPointerArray<MBrCtlCommandObserver> iCommandObservers;

    CEngineClient* iClient;
    CPageWindow* iPage;
    TInt iGestures[EngineProtocol::KMaximumPointers];
    TInt iView;
    TRect iSentRect;
    TBool iFailed;
    TBool iClosing;

    HBufC* iUrl;
    HBufC* iTitle;
    TBool iReportingTitle;
    HBufC* iFind;
    enum { KSettings = TBrCtlDefs::ESettingsMaxEnum };
    TUint iSettings[KSettings];
    TBool iLoading;
    TBool iAwaitingContent;
    MHistoryObserver* iHistory;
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

    TBool iShown;
    TBool iInactive;

    // Emulates a synchronous editor on the engine's shared state.
    mutable EngineProtocol::TState* iEditor;
    mutable TBool iEditorStale;
    mutable TBool iUnsynchronized;
    CState* iEditorState;
    TUid iEditorStateUid;
    CAknExtendedInputCapabilities* iExtendedInput;
    TBool iEditable;
    TInt iInputType;
    HBufC* iInlineText;
    TBool iInlineEditing;
    TBool iSplitInput;
    };

#endif
