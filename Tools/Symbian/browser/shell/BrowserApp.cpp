// The browser: an AVKON program around a page that the engine process,
// brwebkit.exe, shows.

#include "NativeDeclarations.h"
#include "NativeHeapDelete.h"
#include "Localized.h"
#include "PageList.h"
#include "PageView.h"
#include "SystemBrowser.h"
#include "client/ClientProgram.h"
#include "client/Trace.h"
#include "browser_ui.rsg"

#include <aknapp.h>
#include <aknappui.h>
#include <akndoc.h>
#include <aknlists.h>
#include <aknPopup.h>
#include <AknQueryDialog.h>
#include <badesca.h>
#include <bautils.h>
#include <avkon.hrh>
#include <eikbtgpc.h>
#include <eikedwin.h>
#include <eikenv.h>
#include <gulcolor.h>

using namespace EngineProtocol;

TInt ClientKind()
{
    return EOwnBrowser;
}

TPtrC ClientTraceFile()
{
    _LIT(KFile, "c:\\data\\webkit\\shell.txt");
    return KFile();
}

namespace {

const TUid KUidBrowser = { static_cast<TInt32>(0xE1A5C002) };
// WebKitSymbian::EditCommand.
enum TEditCommand { ECut, ECopy, EPaste, ESelectAll };
_LIT(KHomePage, "file:///C:/Data/WebKit/home.html");
const char KHistoryFile[] = "C:/Data/WebKit/history.txt";
const char KBookmarksFile[] = "C:/Data/WebKit/bookmarks.txt";
// Resource changes of the split view input, which the SDK's headers lack.
const TInt KAknSplitInputEnabled = 0x2001E2C0;
const TInt KAknSplitInputDisabled = 0x2001E2C1;
const TInt KHistoryMaxCount = 100;
const TInt KUrlBarHeight = 48;
const TInt KSuggestionMargin = 6;
const TInt KSuggestionMaxCount = 6;
const TInt KUrlMaxLength = 2048;
const TInt KFindMaxLength = 256;
const TInt KBookmarkTitleMaxLength = 256;

enum TBrowserCommand {
    ECmdOptions = 0x6000,
    ECmdGoTo,
    ECmdHome,
    ECmdBookmarks,
    ECmdAddBookmark,
    ECmdRemoveBookmark,
    ECmdRenameBookmark,
    ECmdHistory,
    ECmdBack,
    ECmdForward,
    ECmdReload,
    ECmdStop,
    ECmdExit,
    ECmdCut,
    ECmdCopy,
    ECmdPaste,
    ECmdSelectAll,
    ECmdDownloadStatus,
    ECmdCancelDownload,
    ECmdFindText,
    ECmdFindNext,
    ECmdZoomIn,
    ECmdZoomOut,
    ECmdToggleFullscreen,
    ECmdToggleImages,
    ECmdPageInfo,
    ECmdClearCookies,
    ECmdClearLocalStorage,
    ECmdOrientationLandscape,
    ECmdOrientationPortrait,
    ECmdOrientationAutomatic,
    ECmdToggleDesktopSite,
    ECmdReplaceSystemBrowser,
    ECmdRestoreSystemBrowser,
};

// Shows a list of items in an AVKON popup and waits for a choice. Returns
// the chosen index, or -1 if the list was cancelled.
TInt ShowPopupListL(const TDesC& aTitle, const MDesCArray& aItems, TInt aSelected)
{
    CAknSinglePopupMenuStyleListBox* list = new (ELeave) CAknSinglePopupMenuStyleListBox;
    CleanupStack::PushL(list);
    CAknPopupList* popup = CAknPopupList::NewL(list, R_BROWSER_POPUP_BUTTONS, AknPopupLayouts::EMenuWindow);
    CleanupStack::PushL(popup);
    list->ConstructL(popup, CEikListBox::ELeftDownInViewRect);
    list->CreateScrollBarFrameL(ETrue);
    list->ScrollBarFrame()->SetScrollBarVisibilityL(CEikScrollBarFrame::EOff, CEikScrollBarFrame::EAuto);
    CDesCArrayFlat* items = new (ELeave) CDesCArrayFlat(Max(aItems.MdcaCount(), 1));
    CleanupStack::PushL(items);
    for (TInt i = 0; i < aItems.MdcaCount(); ++i)
        items->AppendL(aItems.MdcaPoint(i));
    list->Model()->SetItemTextArray(items);
    list->Model()->SetOwnershipType(ELbmOwnsItemArray);
    CleanupStack::Pop(items);
    if (aSelected >= 0 && aSelected < aItems.MdcaCount())
        list->SetCurrentItemIndex(aSelected);
    if (aTitle.Length())
        popup->SetTitleL(aTitle);
    // Unlike a dialog, CAknPopupList stays on the cleanup stack during
    // ExecuteLD. It deletes itself on success; pop immediately afterwards.
    TBool chosen = popup->ExecuteLD();
    CleanupStack::Pop(popup);
    TInt index = chosen ? list->CurrentItemIndex() : -1;
    CleanupStack::PopAndDestroy(list);
    return index;
}

class CBrowserAppUi;

// The address field above the page: an edwin over a plain background, with
// the load progress as a line along its bottom edge.
class CUrlBar : public CCoeControl, public MCoeControlObserver, public MEikEdwinObserver {
public:
    SYMBIAN_BROWSER_NATIVE_DELETE
    CUrlBar(CBrowserAppUi& aAppUi)
        : iAppUi(aAppUi)
    {
    }

    ~CUrlBar()
    {
        PrepareForExit();
        delete iEdwin;
        User::Free(iText);
    }

    void PrepareForExit()
    {
        iClosing = ETrue;
        if (iEdwin) {
            iEdwin->SetObserver(nullptr);
            iEdwin->SetEdwinObserver(nullptr);
        }
    }

    void ConstructL(const TRect& aRect)
    {
        CreateWindowL();
        iEdwin = new (ELeave) CEikEdwin;
        iEdwin->SetContainerWindowL(*this);
        iEdwin->ConstructL(EEikEdwinNoWrap | EEikEdwinNoLineOrParaBreaks | EEikEdwinAutoSelection, 0, KUrlMaxLength, 1);
        iEdwin->SetObserver(this);
        iEdwin->SetEdwinObserver(this);
        // The touch keyboard over the lower part of the screen, as for the
        // page's fields, and addresses start in lower case.
        iEdwin->SetAknEditorFlags(EAknEditorFlagNoT9 | EAknEditorFlagEnablePartialScreen | EAknEditorFlagSelectionVisible);
        iEdwin->SetAknEditorCase(EAknEditorLowerCase);
        iEdwin->SetAknEditorPermittedCaseModes(EAknEditorAllCaseModes);
        SetRect(aRect);
        ActivateL();
    }

    void SetUrlL(const TDesC& aUrl)
    {
        if (!iEdwin->IsFocused())
            iEdwin->SetTextL(&aUrl);
        iEdwin->DrawDeferred();
    }

    void SetProgress(TBool aLoading, TInt aPercent)
    {
        iProgress = aLoading ? aPercent : 0;
        DrawDeferred();
    }

    // Takes the focus with the address selected, so typing replaces it.
    void StartEditingL();

    TBool CanEdit(TInt aCommand) const
    {
        if (iClosing || !iEdwin)
            return EFalse;
        switch (aCommand) {
        case ECut: return !iEdwin->IsReadOnly() && iEdwin->SelectionLength();
        case ECopy: return iEdwin->SelectionLength();
        case EPaste: return !iEdwin->IsReadOnly() && iEdwin->CcpuCanPaste();
        case ESelectAll: return iEdwin->TextLength() > 0;
        }
        return EFalse;
    }

    void EditL(TInt aCommand)
    {
        if (!CanEdit(aCommand))
            return;
        switch (aCommand) {
        case ECut: iEdwin->ClipboardL(CEikEdwin::ECut); break;
        case ECopy: iEdwin->ClipboardL(CEikEdwin::ECopy); break;
        case EPaste: iEdwin->ClipboardL(CEikEdwin::EPaste); break;
        case ESelectAll: iEdwin->SelectAllL(); break;
        }
    }

    TKeyResponse OfferKeyEventL(const TKeyEvent& aKeyEvent, TEventCode aType);

private:
    // What the suggestions are filtered by: the text typed, or nothing
    // while the address shown is still all selected.
    TPtrC FilterL();
    void SuggestL();

    TInt CountComponentControls() const { return 1; }
    CCoeControl* ComponentControl(TInt) const { return iEdwin; }

    void SizeChanged()
    {
        TRect rect = Rect();
        rect.Shrink(6, 8);
        iEdwin->SetRect(rect);
    }

    void FocusChanged(TDrawNow aDrawNow);

    void Draw(const TRect&) const
    {
        CWindowGc& gc = SystemGc();
        gc.SetPenStyle(CGraphicsContext::ENullPen);
        gc.SetBrushStyle(CGraphicsContext::ESolidBrush);
        gc.SetBrushColor(TRgb(0xe8, 0xe8, 0xe8));
        gc.DrawRect(Rect());
        if (iProgress > 0) {
            TRect bar = Rect();
            bar.iTl.iY = bar.iBr.iY - 3;
            bar.SetWidth(bar.Width() * iProgress / 100);
            gc.SetBrushColor(TRgb(0x30, 0x7c, 0xf0));
            gc.DrawRect(bar);
        }
    }

    void HandlePointerEventL(const TPointerEvent& aPointerEvent);
    void HandleControlEventL(CCoeControl*, TCoeEvent) { }
    void HandleEdwinEventL(CEikEdwin*, TEdwinEvent aEventType);

    CBrowserAppUi& iAppUi;
    CEikEdwin* iEdwin { nullptr };
    HBufC* iText { nullptr };
    TInt iProgress { 0 };
    TBool iClosing { EFalse };
};

// Pages from the bookmarks and the history that match what is typed in the
// address bar, in a list under it; a tap loads one. It never takes the
// focus, so typing goes on in the address bar.
class CUrlSuggestions : public CCoeControl {
public:
    SYMBIAN_BROWSER_NATIVE_DELETE
    CUrlSuggestions(CBrowserAppUi& aAppUi)
        : iAppUi(aAppUi)
    {
    }

    ~CUrlSuggestions();

    void ConstructL()
    {
        CreateWindowL();
        EnableDragEvents();
        MakeVisible(EFalse);
        ActivateL();
    }

    // Bookmarks first, then the most recent pages, up to aMaxCount. An
    // empty filter matches every page.
    void SetPagesL(const CPageList& aBookmarks, const CPageList& aHistory, const TDesC& aFilter, TInt aMaxCount);
    TInt Count() const { return iUrls.Count(); }
    // A row has the title over the address.
    TInt RowHeight() const;

private:
    const CFont* TitleFont() const { return iEikonEnv->NormalFont(); }
    const CFont* UrlFont() const { return iEikonEnv->AnnotationFont(); }
    void AddPageL(const CPageList& aPages, TInt aIndex, const TDesC& aFilter);
    void Draw(const TRect&) const;
    void HandlePointerEventL(const TPointerEvent& aPointerEvent);

    CBrowserAppUi& iAppUi;
    RPointerArray<HBufC> iUrls;
    RPointerArray<HBufC> iLabels;
    // The row under the finger, drawn highlighted.
    TInt iPressed { -1 };
};

class CBrowserAppUi : public CAknAppUi, private MPageViewObserver {
public:
    SYMBIAN_BROWSER_NATIVE_DELETE
    void ConstructL() override;
    ~CBrowserAppUi() override;

    void LoadUrlL(const TDesC& aUrl);
    void FocusUrlBarL();
    void FocusPageL();
    // Shows the pages matching aFilter under the address bar, or hides
    // them for a null filter.
    void SuggestL(const TDesC* aFilter);

private:
    void PrepareToExit() override;
    void BeginTeardown();
    void HandleCommandL(TInt aCommand) override;
    void HandleResourceChangeL(TInt aType) override;
    void HandleForegroundEventL(TBool aForeground) override;
    void LayoutControls();
    void ShowOptionsMenuL();
    // Lists the pages and loads the chosen one. aExtraItem, if any, is
    // shown last; returns ETrue if it was chosen.
    TBool ShowPageListL(const TDesC& aTitle, const CPageList& aPages, const TDesC& aExtraItem);
    void ShowFindDialogL();
    void FindNextL();
    void ShowRenameBookmarkDialogL();
    void SetFullscreenL(TBool aOn);
    void ReloadAfterL(const TDesC& aMessage);
    void ReplaceSystemBrowserL();
    void RestoreSystemBrowserL();
    // Not from the construction, as it can show a note.
    static TInt UpdateSystemBrowser(TAny* aSelf);
    TBool ConfirmL(const TDesC& aText);

    // MPageViewObserver
    void PageTitleChangedL(const TDesC& aTitle) override;
    void PageUrlChangedL(const TDesC& aUrl) override;
    void PageProgressChanged(TBool aLoading, TInt aPercent) override;
    void PageFoundTextL(TInt aMatches) override;
    void PageDownloadChanged(TBool aActive, TInt aReceivedKilobytes, TInt aTotalKilobytes) override;
    TInt PageSelectL(const MDesCArray& aItems, TInt aSelected) override;
    void PageDialogClosedL() override;
    void PageFullscreenChangedL(TBool aFullscreen, TBool aLandscape) override;
    void PageAddBookmarkL() override { HandleCommandL(ECmdAddBookmark); }
    void PageTouchedL() override;
    void PageEngineFailedL() override;

    // Sets the softkeys again: a popup list leaves Options hidden.
    void SetSoftkeysL();

    CEikButtonGroupContainer* iSoftkeys { nullptr };
    CUrlBar* iUrlBar { nullptr };
    CPageView* iPage { nullptr };
    CUrlSuggestions* iSuggestions { nullptr };
    CAsyncCallBack* iUpdate { nullptr };
    TBool iUpdated { EFalse };
    CPageList* iHistory { nullptr };
    CPageList* iBookmarks { nullptr };
    // The page shown, for the history and the bookmarks.
    HBufC* iUrl { nullptr };
    HBufC* iTitle { nullptr };
    TBool iLoading { EFalse };
    TBool iDownloading { EFalse };
    TBuf<96> iDownloadStatus;
    TBuf<KFindMaxLength> iFindText;
    TBool iFullscreen { EFalse };
    TBool iPageFullscreen { EFalse }; // a video, without the softkeys
    TAppUiOrientation iOrientation { EAppUiOrientationUnspecified }; // before it
    TBool iImagesEnabled { ETrue };
    TBool iDesktopSite { EFalse };
    TInt iProgress { 0 };
    TInt iPageHeight { 0 };
    TBool iShowingPopup { EFalse };
    // The split view input is open; the page ends above it.
    TBool iSplitInput { EFalse };
    TBool iClosing { EFalse };
    TBool iPreparedForExit { EFalse };
    TBool iUrlBarOnStack { EFalse };
    TBool iPageOnStack { EFalse };
    TBool iFinding { EFalse };
    TInt iUiResource { 0 };
};

TKeyResponse CUrlBar::OfferKeyEventL(const TKeyEvent& aKeyEvent, TEventCode aType)
{
    if (aType == EEventKey && (aKeyEvent.iCode == EKeyEnter || aKeyEvent.iCode == EKeyOK || aKeyEvent.iCode == EKeyDevice3)) {
        HBufC* url = iEdwin->GetTextInHBufL();
        if (url) {
            CleanupStack::PushL(url);
            iAppUi.LoadUrlL(*url);
            CleanupStack::PopAndDestroy(url);
        }
        iAppUi.FocusPageL();
        return EKeyWasConsumed;
    }
    return iEdwin->OfferKeyEventL(aKeyEvent, aType);
}

void CUrlBar::HandlePointerEventL(const TPointerEvent& aPointerEvent)
{
    if (aPointerEvent.iType == TPointerEvent::EButton1Down && !IsFocused())
        iAppUi.FocusUrlBarL();
    CCoeControl::HandlePointerEventL(aPointerEvent);
}

TPtrC CUrlBar::FilterL()
{
    User::Free(iText);
    iText = nullptr;
    iText = HBufC::NewL(iEdwin->TextLength());
    TPtr text = iText->Des();
    iEdwin->GetText(text);
    text.Trim();
    if (iEdwin->SelectionLength() == iEdwin->TextLength())
        return TPtrC();
    return text;
}

void CUrlBar::StartEditingL()
{
    SetFocus(ETrue);
    iEdwin->SelectAllL();
    SuggestL();
}

void CUrlBar::SuggestL()
{
    TPtrC filter = FilterL();
    iAppUi.SuggestL(&filter);
}

void CUrlBar::FocusChanged(TDrawNow aDrawNow)
{
    if (iClosing)
        return;
    iEdwin->SetFocus(IsFocused(), aDrawNow);
    if (!IsFocused())
        TRAP_IGNORE(iAppUi.SuggestL(nullptr));
}

void CUrlBar::HandleEdwinEventL(CEikEdwin*, TEdwinEvent aEventType)
{
    if (!iClosing && aEventType == EEventTextUpdate && IsFocused())
        SuggestL();
}

CUrlSuggestions::~CUrlSuggestions()
{
    for (TInt i = 0; i < iUrls.Count(); ++i) {
        User::Free(iUrls[i]);
        User::Free(iLabels[i]);
    }
    iUrls.Close();
    iLabels.Close();
}

void CUrlSuggestions::SetPagesL(const CPageList& aBookmarks, const CPageList& aHistory, const TDesC& aFilter, TInt aMaxCount)
{
    while (iUrls.Count()) {
        TInt last = iUrls.Count() - 1;
        User::Free(iUrls[last]);
        User::Free(iLabels[last]);
        iUrls.Remove(last);
        iLabels.Remove(last);
    }
    iPressed = -1;
    for (TInt i = 0; i < aBookmarks.Count() && iUrls.Count() < aMaxCount; ++i)
        AddPageL(aBookmarks, i, aFilter);
    for (TInt i = 0; i < aHistory.Count() && iUrls.Count() < aMaxCount; ++i)
        AddPageL(aHistory, i, aFilter);
}

void CUrlSuggestions::AddPageL(const CPageList& aPages, TInt aIndex, const TDesC& aFilter)
{
    const TDesC& url = aPages.Url(aIndex);
    const TDesC& label = aPages.Label(aIndex);
    if (aFilter.Length() && url.FindF(aFilter) == KErrNotFound && label.FindF(aFilter) == KErrNotFound)
        return;
    for (TInt i = 0; i < iUrls.Count(); ++i) {
        if (*iUrls[i] == url)
            return;
    }
    HBufC* urlCopy = url.AllocLC();
    HBufC* labelCopy = label.AllocLC();
    iUrls.AppendL(urlCopy);
    TRAPD(error, iLabels.AppendL(labelCopy));
    if (error) {
        iUrls.Remove(iUrls.Count() - 1);
        User::Leave(error);
    }
    CleanupStack::Pop(2, urlCopy);
}

TInt CUrlSuggestions::RowHeight() const
{
    return TitleFont()->HeightInPixels() + UrlFont()->HeightInPixels() + 3 * KSuggestionMargin;
}

void CUrlSuggestions::Draw(const TRect&) const
{
    CWindowGc& gc = SystemGc();
    gc.SetPenStyle(CGraphicsContext::ENullPen);
    gc.SetBrushStyle(CGraphicsContext::ESolidBrush);
    gc.SetBrushColor(KRgbWhite);
    gc.DrawRect(Rect());
    const CFont* titleFont = TitleFont();
    const CFont* urlFont = UrlFont();
    const TInt rowHeight = RowHeight();
    for (TInt i = 0; i < iUrls.Count(); ++i) {
        TRect row(Rect().iTl + TPoint(0, i * rowHeight), TSize(Rect().Width(), rowHeight));
        if (i == iPressed) {
            gc.SetBrushStyle(CGraphicsContext::ESolidBrush);
            gc.SetBrushColor(TRgb(0xd0, 0xe0, 0xfc));
            gc.SetPenStyle(CGraphicsContext::ENullPen);
            gc.DrawRect(row);
        }
        gc.SetBrushStyle(CGraphicsContext::ENullBrush);
        gc.SetPenStyle(CGraphicsContext::ESolidPen);
        // The title, and the address under it in grey.
        TRect title(row.iTl, TSize(row.Width(), KSuggestionMargin + titleFont->HeightInPixels()));
        gc.UseFont(titleFont);
        gc.SetPenColor(KRgbBlack);
        gc.DrawText(*iLabels[i], title, KSuggestionMargin + titleFont->AscentInPixels(), CGraphicsContext::ELeft, 2 * KSuggestionMargin);
        TRect url(TPoint(row.iTl.iX, title.iBr.iY), row.iBr);
        gc.UseFont(urlFont);
        gc.SetPenColor(TRgb(0x60, 0x60, 0x60));
        gc.DrawText(*iUrls[i], url, KSuggestionMargin + urlFont->AscentInPixels(), CGraphicsContext::ELeft, 2 * KSuggestionMargin);
        gc.SetPenColor(TRgb(0xd8, 0xd8, 0xd8));
        gc.DrawLine(TPoint(row.iTl.iX, row.iBr.iY - 1), TPoint(row.iBr.iX, row.iBr.iY - 1));
    }
    gc.DiscardFont();
}

void CUrlSuggestions::HandlePointerEventL(const TPointerEvent& aPointerEvent)
{
    TInt row = (aPointerEvent.iPosition.iY - Rect().iTl.iY) / RowHeight();
    if (!Rect().Contains(aPointerEvent.iPosition) || row >= iUrls.Count())
        row = -1;
    if (aPointerEvent.iType == TPointerEvent::EButton1Down || aPointerEvent.iType == TPointerEvent::EDrag) {
        if (row != iPressed) {
            iPressed = row;
            DrawNow();
        }
    } else if (aPointerEvent.iType == TPointerEvent::EButton1Up) {
        iPressed = -1;
        if (row < 0) {
            DrawNow();
            return;
        }
        // Loading changes the history, and with it the list.
        HBufC* url = iUrls[row]->AllocLC();
        iAppUi.FocusPageL();
        iAppUi.LoadUrlL(*url);
        CleanupStack::PopAndDestroy(url);
    }
}

void CBrowserAppUi::ConstructL()
{
    BaseConstructL(EAknEnableSkin | ENoAppResourceFile | EAknTouchCompatible | EAknSingleClickCompatible);

    TFileName resource(RProcess().FileName().Left(2));
    resource.Append(_L("\\resource\\apps\\browser_ui.rsc"));
    BaflUtils::NearestLanguageFile(iCoeEnv->FsSession(), resource);
    iUiResource = iCoeEnv->AddResourceFileL(resource);
    iHistory = CPageList::NewL(KHistoryFile, KHistoryMaxCount);
    iBookmarks = CPageList::NewL(KBookmarksFile, 0);

    iSoftkeys = CEikButtonGroupContainer::NewL(CEikButtonGroupContainer::ECba,
        CEikButtonGroupContainer::EHorizontal, this, 0);
    SetSoftkeysL();

    iPage = CPageView::NewL(*this);
    // Over the page: a window made later is in front.
    iUrlBar = new (ELeave) CUrlBar(*this);
    iUrlBar->ConstructL(TRect(0, 0, 1, 1));
    iSuggestions = new (ELeave) CUrlSuggestions(*this);
    iSuggestions->ConstructL();
    LayoutControls();
    // RemoveFromStack tolerates a failed insertion. Mark before AddToStackL,
    // since the insertion's focus notification can itself leave.
    iUrlBarOnStack = ETrue;
    AddToStackL(iUrlBar);
    iPageOnStack = ETrue;
    AddToStackL(iPage);
    iSoftkeys->MakeVisible(ETrue);
    iSoftkeys->DrawNow();
    FocusPageL();

    // The command line may name a URL to load at start, after the test-only
    // media-autoplay.
    HBufC* commandLine = HBufC::NewLC(User::CommandLineLength());
    TPtr commandLinePtr = commandLine->Des();
    User::CommandLine(commandLinePtr);
    TBool loaded = EFalse;
    TLex lex(commandLinePtr);
    for (TPtrC token = lex.NextToken(); token.Length(); token.Set(lex.NextToken())) {
        if (token == _L("media-autoplay"))
            iPage->Send(EAllowAutoplay);
        else {
            LoadUrlL(token);
            loaded = ETrue;
        }
    }
    if (!loaded)
        LoadUrlL(KHomePage);
    CleanupStack::PopAndDestroy(commandLine);

    if (SystemBrowser::State() == SystemBrowser::EOutdated)
        iUpdate = new (ELeave) CAsyncCallBack(TCallBack(UpdateSystemBrowser, this), CActive::EPriorityLow);
}

CBrowserAppUi::~CBrowserAppUi()
{
    BeginTeardown();
    delete iUpdate;
    delete iSuggestions;
    delete iUrlBar;
    delete iPage;
    delete iSoftkeys;
    delete iHistory;
    delete iBookmarks;
    User::Free(iUrl);
    User::Free(iTitle);
    if (iUiResource)
        iCoeEnv->DeleteResourceFile(iUiResource);
}

void CBrowserAppUi::PrepareToExit()
{
    if (iPreparedForExit)
        return;
    iPreparedForExit = ETrue;
    BeginTeardown();
    CAknAppUi::PrepareToExit();
}

void CBrowserAppUi::BeginTeardown()
{
    if (iClosing)
        return;
    iClosing = ETrue;
    if (iUrlBar)
        iUrlBar->PrepareForExit();

    // CEikonEnv releases its font array before deleting the AppUi. Removing
    // the page from the stack can focus the URL editor and ask for fonts, so
    // normally do this in PrepareToExit, before that environment teardown.
    // Closing guards also suppress those callbacks on partial construction.
    if (iPageOnStack) {
        iPageOnStack = EFalse;
        RemoveFromStack(iPage);
    }
    if (iUrlBarOnStack) {
        iUrlBarOnStack = EFalse;
        RemoveFromStack(iUrlBar);
    }
}

void CBrowserAppUi::SetSoftkeysL()
{
    iSoftkeys->SetCommandL(CEikButtonGroupContainer::ELeftSoftkeyPosition, ECmdOptions, Localized(u"选项", u"Options"));
    iSoftkeys->SetCommandL(CEikButtonGroupContainer::ERightSoftkeyPosition, ECmdBack, Localized(u"返回", u"Back"));
    iSoftkeys->MakeCommandVisible(ECmdOptions, ETrue);
    iSoftkeys->MakeCommandVisible(ECmdBack, ETrue);
    iSoftkeys->DrawNow();
}

void CBrowserAppUi::LayoutControls()
{
    if (iClosing)
        return;
    if (iPageFullscreen) {
        iPage->SetPageRect(TRect(iCoeEnv->ScreenDevice()->SizeInPixels()));
        return;
    }
    TRect rect = ApplicationRect();
    iSoftkeys->SetBoundingRect(rect);
    iSoftkeys->ReduceRect(rect);
    if (!iFullscreen) {
        TRect urlRect = rect;
        urlRect.SetHeight(KUrlBarHeight);
        rect.iTl.iY = urlRect.iBr.iY;
        iUrlBar->SetRect(urlRect);
    }
    if (iSplitInput) {
        // While the split view input is open, the client rectangle is the
        // part of the screen above it.
        TInt visibleBottom = ClientRect().iBr.iY;
        if (visibleBottom > rect.iTl.iY)
            rect.iBr.iY = Min(rect.iBr.iY, visibleBottom);
    }
    iPage->SetPageRect(rect);
    iPageHeight = rect.Height();
    TRect suggestionsRect = rect;
    if (iFullscreen)
        suggestionsRect.SetSize(TSize(0, 0));
    else
        suggestionsRect.SetHeight(Min(rect.Height(), iSuggestions->Count() * iSuggestions->RowHeight()));
    iSuggestions->SetRect(suggestionsRect);
}

void CBrowserAppUi::SuggestL(const TDesC* aFilter)
{
    if (iClosing)
        return;
    if (aFilter) {
        // As many rows as fit above the split view input, if it is open.
        TInt fit = iPageHeight / iSuggestions->RowHeight();
        iSuggestions->SetPagesL(*iBookmarks, *iHistory, *aFilter, Min(fit, KSuggestionMaxCount));
    }
    TBool visible = aFilter && iSuggestions->Count();
    if (visible)
        LayoutControls();
    if (visible != iSuggestions->IsVisible())
        iSuggestions->MakeVisible(visible);
    if (visible)
        iSuggestions->DrawNow();
}

void CBrowserAppUi::HandleResourceChangeL(TInt aType)
{
    if (iClosing)
        return;
    CAknAppUi::HandleResourceChangeL(aType);
    if (aType == KAknSplitInputEnabled || aType == KAknSplitInputDisabled) {
        iSplitInput = aType == KAknSplitInputEnabled;
        LayoutControls();
    } else if (aType == KEikDynamicLayoutVariantSwitch)
        LayoutControls();
}

void CBrowserAppUi::HandleForegroundEventL(TBool aForeground)
{
    CAknAppUi::HandleForegroundEventL(aForeground);
    if (iPage && !iClosing)
        iPage->SetForeground(aForeground);
}

void CBrowserAppUi::LoadUrlL(const TDesC& aUrl)
{
    iUrlBar->SetUrlL(aUrl);
    iPage->LoadL(aUrl);
}

void CBrowserAppUi::FocusUrlBarL()
{
    if (iFullscreen)
        SetFullscreenL(EFalse);
    iPage->SetFocus(EFalse);
    iUrlBar->StartEditingL();
}

void CBrowserAppUi::FocusPageL()
{
    iUrlBar->SetFocus(EFalse);
    iPage->SetFocus(ETrue);
}

void CBrowserAppUi::HandleCommandL(TInt aCommand)
{
    if (iClosing)
        return;
    switch (aCommand) {
    case ECmdOptions:
        ShowOptionsMenuL();
        break;
    case ECmdGoTo:
        FocusUrlBarL();
        break;
    case ECmdHome:
        if (iFullscreen)
            SetFullscreenL(EFalse);
        LoadUrlL(KHomePage);
        FocusPageL();
        break;
    case ECmdFindText:
        ShowFindDialogL();
        break;
    case ECmdFindNext:
        FindNextL();
        break;
    case ECmdZoomIn:
        iPage->Send(EZoom, ETrue);
        break;
    case ECmdZoomOut:
        iPage->Send(EZoom, EFalse);
        break;
    case ECmdToggleFullscreen:
        SetFullscreenL(!iFullscreen);
        break;
    case ECmdToggleImages:
        iImagesEnabled = !iImagesEnabled;
        iPage->SetImagesEnabled(iImagesEnabled);
        ReloadAfterL(iImagesEnabled ? Localized(u"已开启图片加载", u"Images are on") : Localized(u"已关闭图片加载", u"Images are off"));
        break;
    case ECmdToggleDesktopSite:
        iDesktopSite = !iDesktopSite;
        iPage->SetDesktopSite(iDesktopSite);
        ReloadAfterL(iDesktopSite ? Localized(u"已切换到电脑版网页", u"Desktop sites are on") : Localized(u"已切换到手机版网页", u"Mobile sites are on"));
        break;
    case ECmdPageInfo:
        if (iUrl)
            CEikonEnv::InfoWinL(iTitle && iTitle->Length() ? *iTitle : *iUrl, *iUrl);
        break;
    case ECmdBookmarks:
        ShowPageListL(Localized(u"书签", u"Bookmarks"), *iBookmarks, KNullDesC);
        break;
    case ECmdAddBookmark:
        if (iUrl)
            iBookmarks->AddL(*iUrl, iTitle ? static_cast<const TDesC&>(*iTitle) : KNullDesC());
        break;
    case ECmdRemoveBookmark:
        if (iUrl && iBookmarks->Find(*iUrl) != KErrNotFound)
            iBookmarks->Remove(iBookmarks->Find(*iUrl));
        break;
    case ECmdRenameBookmark:
        ShowRenameBookmarkDialogL();
        break;
    case ECmdHistory:
        if (ShowPageListL(Localized(u"浏览历史", u"History"), *iHistory, Localized(u"清除浏览历史", u"Clear history")))
            iHistory->Reset();
        break;
    case ECmdClearCookies:
        if (CEikonEnv::QueryWinL(Localized(u"清除所有网站的 Cookie？已登录的网站可能需要重新登录。", u"Delete the cookies of all sites? You may have to sign in again."), Localized(u"清除 Cookie", u"Clear cookies"))) {
            iPage->Send(EClearCookies);
            ReloadAfterL(Localized(u"已清除 Cookie", u"Cookies deleted"));
        }
        break;
    case ECmdClearLocalStorage:
        if (CEikonEnv::QueryWinL(Localized(u"清除所有网站的本地存储数据？网站保存的设置可能丢失。", u"Delete the stored data of all sites? Their settings may be lost."), Localized(u"清除本地存储", u"Clear site data"))) {
            iPage->Send(EClearStorage);
            ReloadAfterL(Localized(u"已清除本地存储", u"Site data deleted"));
        }
        break;
    case ECmdOrientationLandscape:
        TRAP_IGNORE(SetOrientationL(CAknAppUiBase::EAppUiOrientationLandscape));
        break;
    case ECmdOrientationPortrait:
        TRAP_IGNORE(SetOrientationL(CAknAppUiBase::EAppUiOrientationPortrait));
        break;
    case ECmdOrientationAutomatic:
        TRAP_IGNORE(SetOrientationL(CAknAppUiBase::EAppUiOrientationAutomatic));
        break;
    case ECmdBack:
        if (iPage->CanGoBack())
            iPage->Send(EGoBack);
        break;
    case ECmdForward:
        iPage->Send(EGoForward);
        break;
    case ECmdReload:
        iPage->Send(EReload);
        break;
    case ECmdStop:
        iPage->Send(EStop);
        break;
    case ECmdDownloadStatus:
        break; // Status row; reopen Options for a newer byte count.
    case ECmdCancelDownload:
        iPage->Send(ECancelDownload);
        break;
    case ECmdCut:
    case ECmdCopy:
    case ECmdPaste:
    case ECmdSelectAll: {
        const TInt command = aCommand - ECmdCut;
        if (iUrlBar->IsFocused())
            iUrlBar->EditL(command);
        else
            iPage->Send(EEditCommand, command);
        break;
    }
    case ECmdReplaceSystemBrowser:
        ReplaceSystemBrowserL();
        break;
    case ECmdRestoreSystemBrowser:
        RestoreSystemBrowserL();
        break;
    case ECmdExit:
    case EAknSoftkeyExit:
    case EEikCmdExit:
        Exit();
        break;
    default:
        break;
    }
}

void CBrowserAppUi::ShowOptionsMenuL()
{
    RArray<TInt> commands;
    CleanupClosePushL(commands);
    CDesCArrayFlat* items = new (ELeave) CDesCArrayFlat(8);
    CleanupStack::PushL(items);
    items->AppendL(Localized(u"转至网址", u"Go to address"));
    commands.AppendL(ECmdGoTo);
    items->AppendL(Localized(u"主页", u"Home page"));
    commands.AppendL(ECmdHome);
    items->AppendL(Localized(u"查找字词", u"Find text"));
    commands.AppendL(ECmdFindText);
    if (iFindText.Length()) {
        items->AppendL(Localized(u"查找下一个", u"Find next"));
        commands.AppendL(ECmdFindNext);
    }
    items->AppendL(Localized(u"放大", u"Zoom in"));
    commands.AppendL(ECmdZoomIn);
    items->AppendL(Localized(u"缩小", u"Zoom out"));
    commands.AppendL(ECmdZoomOut);
    items->AppendL(iFullscreen ? Localized(u"退出全屏", u"Exit full screen") : Localized(u"全屏", u"Full screen"));
    commands.AppendL(ECmdToggleFullscreen);
    items->AppendL(iImagesEnabled ? Localized(u"不加载图片", u"Images off") : Localized(u"显示图片", u"Images on"));
    commands.AppendL(ECmdToggleImages);
    items->AppendL(iDesktopSite ? Localized(u"手机版网页", u"Mobile sites") : Localized(u"电脑版网页", u"Desktop sites"));
    commands.AppendL(ECmdToggleDesktopSite);
    if (iBookmarks->Count()) {
        items->AppendL(Localized(u"书签", u"Bookmarks"));
        commands.AppendL(ECmdBookmarks);
    }
    if (iUrl && iBookmarks->Find(*iUrl) != KErrNotFound) {
        items->AppendL(Localized(u"删除书签", u"Remove bookmark"));
        commands.AppendL(ECmdRemoveBookmark);
        items->AppendL(Localized(u"重命名书签", u"Rename bookmark"));
        commands.AppendL(ECmdRenameBookmark);
    } else if (iUrl) {
        items->AppendL(Localized(u"存为书签", u"Add bookmark"));
        commands.AppendL(ECmdAddBookmark);
    }
    if (iHistory->Count()) {
        items->AppendL(Localized(u"浏览历史", u"History"));
        commands.AppendL(ECmdHistory);
    }
    items->AppendL(Localized(u"清除 Cookie", u"Clear cookies"));
    commands.AppendL(ECmdClearCookies);
    items->AppendL(Localized(u"清除本地存储", u"Clear site data"));
    commands.AppendL(ECmdClearLocalStorage);
    if (OrientationCanBeChanged()) {
        items->AppendL(Localized(u"横屏浏览", u"Landscape"));
        commands.AppendL(ECmdOrientationLandscape);
        items->AppendL(Localized(u"竖屏浏览", u"Portrait"));
        commands.AppendL(ECmdOrientationPortrait);
        items->AppendL(Localized(u"自动旋转", u"Rotate automatically"));
        commands.AppendL(ECmdOrientationAutomatic);
    }
    if (iPage->CanGoForward()) {
        items->AppendL(Localized(u"前进", u"Forward"));
        commands.AppendL(ECmdForward);
    }
    if (iUrl) {
        items->AppendL(Localized(u"页面信息", u"Page details"));
        commands.AppendL(ECmdPageInfo);
    }
    items->AppendL(iLoading ? Localized(u"停止", u"Stop") : Localized(u"重新载入", u"Reload"));
    commands.AppendL(iLoading ? ECmdStop : ECmdReload);
    if (iDownloading) {
        items->AppendL(iDownloadStatus);
        commands.AppendL(ECmdDownloadStatus);
        items->AppendL(Localized(u"取消下载", u"Cancel download"));
        commands.AppendL(ECmdCancelDownload);
    }
    const TPtrC editLabels[] = { Localized(u"剪切", u"Cut"), Localized(u"复制", u"Copy"), Localized(u"粘贴", u"Paste"), Localized(u"全选", u"Select all") };
    for (TInt i = 0; i < 4; ++i) {
        TBool enabled = iUrlBar->IsFocused() ? iUrlBar->CanEdit(i) : iPage->CanEdit(i);
        if (enabled) {
            items->AppendL(editLabels[i]);
            commands.AppendL(ECmdCut + i);
        }
    }
    if (SystemBrowser::State() == SystemBrowser::EOwnEngine) {
        items->AppendL(Localized(u"替换系统浏览器", u"Replace system browser"));
        commands.AppendL(ECmdReplaceSystemBrowser);
    } else {
        items->AppendL(Localized(u"恢复系统浏览器", u"Restore system browser"));
        commands.AppendL(ECmdRestoreSystemBrowser);
    }
    items->AppendL(Localized(u"退出", u"Exit"));
    commands.AppendL(ECmdExit);
    TInt index = -1;
    TRAPD(error, index = ShowPopupListL(KNullDesC, *items, 0));
    SetSoftkeysL();
    User::LeaveIfError(error);
    TInt command = index >= 0 ? commands[index] : 0;
    CleanupStack::PopAndDestroy(2, &commands);
    if (command)
        HandleCommandL(command);
}

void CBrowserAppUi::SetFullscreenL(TBool aOn)
{
    if (iFullscreen == aOn)
        return;
    iFullscreen = aOn;
    if (aOn) {
        SuggestL(nullptr);
        FocusPageL();
        iUrlBar->MakeVisible(EFalse);
    } else {
        iUrlBar->MakeVisible(ETrue);
    }
    LayoutControls();
    FocusPageL();
}

void CBrowserAppUi::PageFullscreenChangedL(TBool aFullscreen, TBool aLandscape)
{
    if (iClosing || iPageFullscreen == aFullscreen)
        return;
    if (aFullscreen) {
        SuggestL(nullptr);
        FocusPageL();
        iOrientation = Orientation();
    }
    iPageFullscreen = aFullscreen;
    iUrlBar->MakeVisible(!aFullscreen && !iFullscreen);
    iSoftkeys->MakeVisible(!aFullscreen);
    const TAppUiOrientation orientation = aFullscreen && aLandscape ? EAppUiOrientationLandscape : iOrientation;
    if (orientation != Orientation())
        SetOrientationL(orientation);
    LayoutControls();
}

void CBrowserAppUi::ShowFindDialogL()
{
    TBuf<KFindMaxLength> value;
    value.Copy(iFindText);
    CAknTextQueryDialog* dialog = CAknTextQueryDialog::NewL(value);
    dialog->SetMaxLength(KFindMaxLength);
    if (!dialog->ExecuteLD(R_BROWSER_PROMPT, Localized(u"查找字词", u"Find text")))
        return;
    value.Trim();
    iFindText.Copy(value);
    if (!iFindText.Length()) {
        iPage->Send(EClearFind);
        return;
    }
    FocusPageL();
    FindNextL();
}

void CBrowserAppUi::ShowRenameBookmarkDialogL()
{
    if (!iUrl)
        return;
    const TInt index = iBookmarks->Find(*iUrl);
    if (index == KErrNotFound)
        return;
    TBuf<KBookmarkTitleMaxLength> value;
    value.Copy(iBookmarks->Label(index).Left(KBookmarkTitleMaxLength));
    value.Trim();
    CAknTextQueryDialog* dialog = CAknTextQueryDialog::NewL(value);
    dialog->SetMaxLength(KBookmarkTitleMaxLength);
    if (!dialog->ExecuteLD(R_BROWSER_PROMPT, Localized(u"重命名书签", u"Rename bookmark")))
        return;
    value.Trim();
    iBookmarks->SetTitleL(*iUrl, value);
}

void CBrowserAppUi::FindNextL()
{
    if (!iFindText.Length()) {
        ShowFindDialogL();
        return;
    }
    FocusPageL();
    // PageFoundTextL has the result.
    iFinding = ETrue;
    iPage->FindTextL(iFindText);
}

void CBrowserAppUi::PageFoundTextL(TInt aMatches)
{
    if (iClosing || !iFinding)
        return;
    iFinding = EFalse;
    TBuf<64> message;
    if (aMatches > 0)
        message.Format(Localized(u"已找到 %d 处匹配", u"Matches found: %d"), aMatches);
    else
        message.Copy(Localized(u"未找到匹配的字词", u"Text not found"));
    CEikonEnv::InfoWinL(message, KNullDesC);
    FocusPageL();
}

TBool CBrowserAppUi::ShowPageListL(const TDesC& aTitle, const CPageList& aPages, const TDesC& aExtraItem)
{
    CDesCArrayFlat* items = new (ELeave) CDesCArrayFlat(Max(aPages.Count() + 1, 1));
    CleanupStack::PushL(items);
    for (TInt i = 0; i < aPages.Count(); ++i)
        items->AppendL(aPages.Label(i));
    if (aExtraItem.Length())
        items->AppendL(aExtraItem);
    TInt index = -1;
    TRAPD(error, index = ShowPopupListL(aTitle, *items, 0));
    SetSoftkeysL();
    User::LeaveIfError(error);
    CleanupStack::PopAndDestroy(items);
    if (index < 0)
        return EFalse;
    if (index >= aPages.Count())
        return ETrue;
    // The list may change once the page loads.
    HBufC* url = aPages.Url(index).AllocLC();
    LoadUrlL(*url);
    CleanupStack::PopAndDestroy(url);
    return EFalse;
}

void CBrowserAppUi::PageTitleChangedL(const TDesC& aTitle)
{
    if (iClosing)
        return;
    HBufC* title = aTitle.AllocL();
    User::Free(iTitle);
    iTitle = title;
    if (iUrl)
        iHistory->SetTitleL(*iUrl, aTitle);
}

void CBrowserAppUi::PageUrlChangedL(const TDesC& aUrl)
{
    if (iClosing)
        return;
    iUrlBar->SetUrlL(aUrl);
    if (iUrl && *iUrl == aUrl)
        return;
    HBufC* url = aUrl.AllocL();
    User::Free(iUrl);
    iUrl = url;
    // The title comes after the address; until then the page has none.
    User::Free(iTitle);
    iTitle = nullptr;
    _LIT(KAboutBlank, "about:blank");
    if (aUrl.Length() && aUrl != KAboutBlank)
        iHistory->AddL(aUrl, KNullDesC);
}

void CBrowserAppUi::PageProgressChanged(TBool aLoading, TInt aPercent)
{
    if (iClosing)
        return;
    iLoading = aLoading;
    iProgress = aPercent;
    // Once: a note over a program that still starts would go away by itself.
    if (!aLoading && iUpdate && !iUpdated) {
        iUpdated = ETrue;
        iUpdate->CallBack();
    }
    if (!iDownloading)
        iUrlBar->SetProgress(aLoading, aPercent);
}

void CBrowserAppUi::PageDialogClosedL()
{
    if (iClosing || !iSoftkeys)
        return;
    // The shell owns this CBA separately from the AppUi factory toolbar.
    iSoftkeys->MakeVisible(ETrue);
    SetSoftkeysL();
    LayoutControls();
    iSoftkeys->DrawNow();
}

void CBrowserAppUi::PageDownloadChanged(TBool aActive, TInt aReceivedKilobytes, TInt aTotalKilobytes)
{
    if (iClosing)
        return;
    iDownloading = aActive;
    if (aTotalKilobytes >= 0)
        iDownloadStatus.Format(Localized(u"已下载 %d / %d KB", u"%d of %d KB downloaded"), aReceivedKilobytes, aTotalKilobytes);
    else
        iDownloadStatus.Format(Localized(u"已下载 %d KB", u"%d KB downloaded"), aReceivedKilobytes);
    // A known length uses the URL bar's existing progress line. For unknown
    // length, the Options status gives the actual byte count without a fake %.
    if (aActive && aTotalKilobytes > 0)
        iUrlBar->SetProgress(ETrue, Min(100, TInt(TInt64(aReceivedKilobytes) * 100 / aTotalKilobytes)));
    else if (aActive)
        iUrlBar->SetProgress(EFalse, 0);
    else
        iUrlBar->SetProgress(iLoading, iProgress);
}

TInt CBrowserAppUi::PageSelectL(const MDesCArray& aItems, TInt aSelected)
{
    if (iClosing || iShowingPopup || !aItems.MdcaCount())
        return -1;
    iShowingPopup = ETrue;
    TInt index = -1;
    TRAPD(error, index = ShowPopupListL(KNullDesC, aItems, aSelected));
    iShowingPopup = EFalse;
    SetSoftkeysL();
    User::LeaveIfError(error);
    return index;
}

void CBrowserAppUi::PageTouchedL()
{
    // Touching the page leaves the address bar and its suggestions.
    if (iUrlBar->IsFocused())
        FocusPageL();
}

void CBrowserAppUi::PageEngineFailedL()
{
    if (!iClosing)
        CEikonEnv::InfoWinL(Localized(u"网页引擎多次异常退出。", u"The web engine keeps stopping."), Localized(u"请重新打开浏览器", u"Please open the browser again"));
}

void CBrowserAppUi::ReloadAfterL(const TDesC& aMessage)
{
    const TBool reload = iUrl && iUrl->Length();
    if (reload)
        iPage->Send(EReload);
    CEikonEnv::InfoWinL(aMessage, reload ? Localized(u"当前网页已重新载入", u"The page has been reloaded") : _L(""));
}

TBool CBrowserAppUi::ConfirmL(const TDesC& aText)
{
    CAknQueryDialog* dialog = CAknQueryDialog::NewL();
    CleanupStack::PushL(dialog);
    dialog->SetPromptL(aText);
    CleanupStack::Pop(dialog);
    const TBool confirmed = dialog->ExecuteLD(R_BROWSER_CONFIRMATION);
    PageDialogClosedL();
    return confirmed;
}

void CBrowserAppUi::ReplaceSystemBrowserL()
{
    TBuf<96> reason;
    TInt step = 0;
    TInt error = SystemBrowser::CheckL(step);
    if (error) {
        reason.Format(Localized(u"系统组件不匹配（检查 %d，错误 %d）", u"A system component does not match (check %d, error %d)"), step, error);
        CEikonEnv::InfoWinL(Localized(u"这部手机的系统浏览器不兼容，无法替换。", u"This phone's own browser is not compatible."), reason);
        return;
    }
    if (!ConfirmL(Localized(u"让系统浏览器改用 WebKit 引擎？\n书签和设置会保留，之后可以在这里恢复。正在运行的系统浏览器会被关闭。", u"Let the phone's own browser use the WebKit engine?\nBookmarks and settings stay, and you can undo this here. The browser will be closed if it is open.")))
        return;
    error = SystemBrowser::Replace();
    if (!error && SystemBrowser::State() != SystemBrowser::EReplaced)
        error = KErrGeneral;
    if (error) {
        reason.Format(Localized(u"错误 %d", u"Error %d"), error);
        CEikonEnv::InfoWinL(Localized(u"替换系统浏览器失败。", u"The system browser could not be replaced."), reason);
    } else
        CEikonEnv::InfoWinL(Localized(u"已替换系统浏览器。", u"The system browser has been replaced."), Localized(u"请重启手机后使用", u"Please restart the phone before using it"));
}

void CBrowserAppUi::RestoreSystemBrowserL()
{
    if (!ConfirmL(Localized(u"让系统浏览器恢复使用自带的引擎？\n正在运行的系统浏览器会被关闭。", u"Let the phone's own browser use its original engine again?\nThe browser will be closed if it is open.")))
        return;
    if (const TInt error = SystemBrowser::Restore()) {
        TBuf<96> reason;
        reason.Format(Localized(u"错误 %d", u"Error %d"), error);
        CEikonEnv::InfoWinL(Localized(u"恢复系统浏览器失败。", u"The system browser could not be restored."), reason);
    } else
        CEikonEnv::InfoWinL(Localized(u"已恢复系统浏览器。", u"The system browser has been restored."), Localized(u"请重启手机后使用", u"Please restart the phone before using it"));
}

TInt CBrowserAppUi::UpdateSystemBrowser(TAny* aSelf)
{
    auto* self = static_cast<CBrowserAppUi*>(aSelf);
    if (!self->iClosing && SystemBrowser::Replace() == KErrNone)
        TRAP_IGNORE(CEikonEnv::InfoWinL(Localized(u"系统浏览器的 WebKit 引擎已随本程序更新。", u"The system browser's WebKit engine has been updated too."), Localized(u"请重启手机", u"Please restart the phone")));
    return EFalse;
}

class CBrowserDocument : public CAknDocument {
public:
    SYMBIAN_BROWSER_NATIVE_DELETE
    CBrowserDocument(CEikApplication& aApp)
        : CAknDocument(aApp)
    {
    }

private:
    CEikAppUi* CreateAppUiL() { return new (ELeave) CBrowserAppUi; }
};

class CBrowserApplication : public CAknApplication {
public:
    SYMBIAN_BROWSER_NATIVE_DELETE

private:
    TUid AppDllUid() const { return KUidBrowser; }
    CApaDocument* CreateDocumentL() { return new (ELeave) CBrowserDocument(*this); }
    // No resource file: everything is built in code.
    TFileName ResourceFileName() const { return KNullDesC(); }
};

CApaApplication* NewApplication()
{
    return new CBrowserApplication;
}

} // namespace

int main()
{
    return EikStart::RunApplication(NewApplication);
}
