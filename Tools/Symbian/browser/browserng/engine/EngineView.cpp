#include "EngineView.h"

#include "BrowserLog.h"
#include "BrowserSettings.h"
#include "DownloadFileNative.h"
#include "EngineProcess.h"

#include <fbs.h>
#include <hal.h>

using namespace EngineProtocol;
using namespace WebKitSymbian;

namespace {

TPtrC ToDesC(Text aText)
{
    return aText.length > 0 ? TPtrC(reinterpret_cast<const TText*>(aText.characters), aText.length) : TPtrC();
}

Text ToText(const TDesC& aDes)
{
    return Text { reinterpret_cast<const uint16_t*>(aDes.Ptr()), aDes.Length() };
}

} // namespace

#if SYMBIAN_BROWSER_MEDIA
// Behind the page's window: the page's surface lets the video through there.
class CEngineView::CVideoBackground final : public MEngineWindowOwner {
public:
    explicit CVideoBackground(RWindow& aWindow)
        : iWindow(aWindow)
    {
    }

private:
    void HandlePointer(const TPointerEvent&) final { }
    void Redraw(CWindowGc&, const TRect& aRect) final
    {
        // What a window draws would cover its background surface.
        iWindow.BeginRedraw(aRect);
        iWindow.EndRedraw();
    }
    RWindow& iWindow;
};
#endif

CEngineView* CEngineView::NewL(CEngineProcess& aProcess, TInt aIdentifier, const TRect& aRect, TInt aTouchPoints)
{
    CEngineView* self = new (ELeave) CEngineView(aProcess, aIdentifier, aRect);
    CleanupStack::PushL(self);
    self->ConstructL(aTouchPoints);
    CleanupStack::Pop(self);
    return self;
}

CEngineView::CEngineView(CEngineProcess& aProcess, TInt aIdentifier, const TRect& aRect)
    : iProcess(aProcess)
    , iIdentifier(aIdentifier)
    , iRect(aRect)
{
}

void CEngineView::ConstructL(TInt aTouchPoints)
{
    User::LeaveIfError(iProcess.Windows().Construct(iWindow, *this));
    iWindow.SetRequiredDisplayMode(EColor16MA);
    iWindow.SetBackgroundColor(KRgbWhite);
    iWindow.PointerFilter(EPointerFilterDrag, 0);
    iWindow.SetPointerGrab(ETrue);
    if (aTouchPoints > 1)
        iWindow.EnableAdvancedPointers();
    if (HAL::Get(HALData::EPointer3DMaxPressure, iMaximumPressure) != KErrNone)
        iMaximumPressure = 0;
    iWindow.SetExtent(iRect.iTl, iRect.Size());
    iWindow.SetVisible(EFalse);
    iWindow.Activate();
    // EGL reads the window's size from the window server.
    iProcess.Windows().Session().Finish();
    iWebView = WebView::create(*this, iRect.Width(), iRect.Height());
    iTouchTracker = SymbianBrowser::TouchTracker(iWebView->setTouchCapabilities(Max(1, aTouchPoints)));
    iDirty.Reset(TRect(iRect.Size()));
}

CEngineView::~CEngineView()
{
    iClosing = ETrue;
    if (iWebView) {
        iWebView->detachDownloads();
        iTouchTracker.clear();
        iWebView->cancelTouches();
    }
    if (iWebView)
        iWebView->setNativeWindow(nullptr);
    delete iWebView;
    delete iBitmap;
    iWindow.Close();
#if SYMBIAN_BROWSER_MEDIA
    iVideoWindow.Close();
    delete iVideoBackground;
#endif
}

static const char* Utf8LC(const TDesC& aUrl)
{
    HBufC8* url = HBufC8::NewLC(aUrl.Length() * 3 + 1);
    TPtr8 utf8 = url->Des();
    for (TInt i = 0; i < aUrl.Length(); ++i) {
        TUint c = aUrl[i];
        if (c >= 0xD800 && c < 0xDC00 && i + 1 < aUrl.Length()) {
            c = 0x10000 + ((c - 0xD800) << 10) + (aUrl[++i] - 0xDC00);
            utf8.Append(0xF0 | (c >> 18));
            utf8.Append(0x80 | ((c >> 12) & 0x3F));
            utf8.Append(0x80 | ((c >> 6) & 0x3F));
            utf8.Append(0x80 | (c & 0x3F));
        } else if (c < 0x80)
            utf8.Append(c);
        else if (c < 0x800) {
            utf8.Append(0xC0 | (c >> 6));
            utf8.Append(0x80 | (c & 0x3F));
        } else {
            utf8.Append(0xE0 | (c >> 12));
            utf8.Append(0x80 | ((c >> 6) & 0x3F));
            utf8.Append(0x80 | (c & 0x3F));
        }
    }
    return reinterpret_cast<const char*>(utf8.PtrZ());
}

void CEngineView::LoadL(const TDesC& aUrl)
{
    iWebView->load(Utf8LC(aUrl));
    CleanupStack::PopAndDestroy();
}

TBool CEngineView::GoToHistoryL(const TDesC& aUrl)
{
    TBool found = iWebView->goToHistoryURL(Utf8LC(aUrl));
    CleanupStack::PopAndDestroy();
    return found;
}

void CEngineView::HandleMessageL(const TMessage& aMessage, const CEngineTexts& aTexts)
{
    const TInt32* args = aMessage.iArgs;
    TPtrC text = aTexts.At(0);
    switch (aMessage.iType) {
    case ESetRect:
        SetRect(TRect(args[0], args[1], args[2], args[3]));
        break;
    case EReload:
        iWebView->reload();
        break;
    case EStop:
        iWebView->stop();
        break;
    case EGoBack:
        iWebView->goBack();
        break;
    case EGoForward:
        iWebView->goForward();
        break;
    case EFocus:
        iWebView->setFocused(args[0]);
        break;
    case EVisible:
        SetVisible(args[0], args[1]);
        break;
    case ESnapshot:
        Snapshot(args[0]);
        break;
    case EKey:
        HandleKey(args[0], args[1], args[2]);
        break;
    case EScrollBy:
        iWebView->scrollBy(args[0], args[1]);
        break;
    case ESetSelection:
        iEditingFromClient = ETrue;
        iWebView->setSelection(args[0], args[1]);
        iEditingFromClient = EFalse;
        break;
    case ESetComposition:
        iEditingFromClient = ETrue;
        iWebView->setComposition(ToText(text), args[0]);
        iEditingFromClient = EFalse;
        break;
    case EConfirmComposition:
        iEditingFromClient = ETrue;
        iWebView->confirmComposition(ToText(text));
        iEditingFromClient = EFalse;
        break;
    case ECancelComposition:
        iEditingFromClient = ETrue;
        iWebView->cancelComposition();
        iEditingFromClient = EFalse;
        break;
    case EEditCommand:
        iWebView->executeEditCommand(static_cast<EditCommand>(args[0]));
        break;
    case EFindText:
        iProcess.Channel().Send(EFindResult, iIdentifier, iWebView->findText(ToText(text), args[0]));
        break;
    case EClearFind:
        iWebView->clearFindText();
        break;
    case EZoom:
        iWebView->zoomPage(args[0]);
        break;
    case ESetImages:
        iWebView->setImagesEnabled(args[0]);
        break;
    case EClearCookies:
        iWebView->clearCookies();
        break;
    case EClearStorage:
        iWebView->clearLocalStorage();
        break;
    case ECancelDownload:
        if (iDownload)
            iWebView->cancelDownload(iDownload);
        break;
    default:
        BrowserLog("view %d: unknown command %d", iIdentifier, int(aMessage.iType));
        break;
    }
}

void CEngineView::HandlePointer(const TPointerEvent& aEvent)
{
    if (iClosing || iProcess.IsWaiting())
        return;
    const TAdvancedPointerEvent* advanced = aEvent.AdvancedPointerEvent();
    const TInt pointer = advanced ? advanced->PointerNumber() : 0;
    const TPoint point = aEvent.iPosition;
    TouchState state;
    switch (aEvent.iType) {
    case TPointerEvent::EButton1Down:
        iProcess.Channel().Send(EPageTouched, iIdentifier);
        state = TouchState::Pressed;
        break;
    case TPointerEvent::EDrag:
        state = TouchState::Moved;
        break;
    case TPointerEvent::EButton1Up:
        state = TouchState::Released;
        break;
    case TPointerEvent::EOutOfRange:
        if (iTouchTracker.contains(pointer))
            iWebView->cancelTouches();
        return;
    default:
        return;
    }
    if (!iTouchTracker.capacity()) {
        iWebView->handlePointer(state == TouchState::Pressed ? PointerEvent::Down
            : state == TouchState::Moved ? PointerEvent::Move : PointerEvent::Up, point.iX, point.iY);
        return;
    }
    float pressure = 0.5f;
    if (advanced && iMaximumPressure > 0)
        pressure = static_cast<float>(Min(Max(advanced->Pressure(), 0), iMaximumPressure)) / iMaximumPressure;
    unsigned modifiers = 0;
    if (aEvent.iModifiers & EModifierShift)
        modifiers |= ShiftKey;
    if (aEvent.iModifiers & EModifierCtrl)
        modifiers |= ControlKey;
    if (aEvent.iModifiers & EModifierAlt)
        modifiers |= AltKey;
    const TPoint screen = iRect.iTl + point;
    SymbianBrowser::TouchFrame frame;
    if (!iTouchTracker.update(state, pointer, point.iX, point.iY, screen.iX, screen.iY, pressure, frame))
        return;
    if (iWebView->handleTouch(frame.points.data(), frame.count, modifiers)
        && iWebView->lastTapWasOnFocusedEditableElement()) {
        iProcess.UpdateState(*this);
        iProcess.Channel().Send(ETappedField, iIdentifier);
    }
}

void CEngineView::HandleKey(TInt aKeyCode, TInt aCharacter, TInt aModifiers)
{
    uint16_t character = aCharacter;
    Text text { &character, aCharacter ? 1 : 0 };
    iEditingFromClient = ETrue;
    iWebView->handleKey(true, aKeyCode, text, aModifiers);
    iWebView->handleKey(false, aKeyCode, text, aModifiers);
    iEditingFromClient = EFalse;
    StateChanged(ESelectionChanged);
}

void CEngineView::WriteState(TState& aState) const
{
    TInt32 bit = 1 << (iIdentifier & 31);
    aState.iCanGoBack = iWebView->canGoBack() ? aState.iCanGoBack | bit : aState.iCanGoBack & ~bit;
    aState.iCanGoForward = iWebView->canGoForward() ? aState.iCanGoForward | bit : aState.iCanGoForward & ~bit;
    if (iProcess.FocusedView() != this)
        return;
    aState.iView = iIdentifier;
    aState.iEditCommands = 0;
    for (EditCommand command : { EditCommand::Cut, EditCommand::Copy, EditCommand::Paste, EditCommand::SelectAll }) {
        if (iWebView->canExecuteEditCommand(command))
            aState.iEditCommands |= 1 << static_cast<int>(command);
    }
    InputType type = iWebView->focusedInputType();
    aState.iInputType = static_cast<int>(type);
    if (type == InputType::None) {
        aState.iTextLength = aState.iTextCount = aState.iAnchor = aState.iFocus = 0;
        return;
    }
    WebKitSymbian::Rect caret = iWebView->caretRect();
    aState.iCaretX = caret.x;
    aState.iCaretY = caret.y;
    aState.iCaretWidth = caret.width;
    aState.iCaretHeight = caret.height;
    int anchor = 0;
    int focus = 0;
    iWebView->selection(anchor, focus);
    aState.iAnchor = anchor;
    aState.iFocus = focus;
    aState.iTextLength = iWebView->editableTextLength();
    aState.iMaximumLength = iWebView->maximumEditableTextLength();
    aState.iTextStart = aState.iTextLength > KStateTextLength
        ? Min(Max(0, focus - KStateTextLength / 2), aState.iTextLength - KStateTextLength) : 0;
    aState.iTextCount = iWebView->copyEditableText(aState.iTextStart, KStateTextLength, aState.iText);
}

// The window

void CEngineView::SetRect(const TRect& aRect)
{
    if (aRect == iRect)
        return;
    const TSize size = aRect.Size();
    const TBool resized = size != iRect.Size();
    iRect = aRect;
    iWindow.SetExtent(iRect.iTl, size);
#if SYMBIAN_BROWSER_MEDIA
    if (iVideoBackground)
        iVideoWindow.SetExtent(iRect.iTl, size);
#endif
    iProcess.Windows().Session().Finish();
    if (!resized)
        return;
    iDirty.Reset(TRect(size));
    iWebView->setSize(size.iWidth, size.iHeight);
    iWindow.Invalidate();
}

void CEngineView::SetVisible(TBool aVisible, TInt aBrowserGroup)
{
    if (aVisible)
        iProcess.Windows().PlaceBehind(aBrowserGroup);
    if (iVisible == aVisible)
        return;
    iVisible = aVisible;
    if (aVisible) {
#if SYMBIAN_BROWSER_COMPOSITING
        if (BrowserSetting("gpu-tiles"))
            iWebView->setNativeWindow(&iWindow);
#endif
        iDirty.Reset(TRect(iRect.Size()));
        iWebView->setVisible(true);
        iWindow.SetVisible(ETrue);
        iWindow.Invalidate();
    } else {
        iWindow.SetVisible(EFalse);
        // A hidden page needs no EGL surface or tiles.
        iWebView->setNativeWindow(nullptr);
        iWebView->setVisible(false);
    }
    iProcess.Windows().Session().Flush();
}

void CEngineView::Redraw(CWindowGc& aGc, const TRect& aRect)
{
    iWindow.BeginRedraw(aRect);
    if (iWebView && !iClosing && iVisible) {
        // The layout can start compositing.
        if (!iWebView->usesAcceleratedCompositing())
            iWebView->updateLayout();
        if (iWebView->usesAcceleratedCompositing())
            iWebView->renderCompositedFrame();
        // A frame that failed ends compositing.
        if (!iWebView->usesAcceleratedCompositing()) {
            if (!iBitmap || iBitmap->SizeInPixels() != iRect.Size()) {
                delete iBitmap;
                iBitmap = new CFbsBitmap;
                if (iBitmap && iBitmap->Create(iRect.Size(), EColor16MAP) != KErrNone) {
                    delete iBitmap;
                    iBitmap = nullptr;
                }
                iDirty.Reset(TRect(iRect.Size()));
            }
            if (iBitmap) {
                const TDamageRegion dirty = iDirty;
                iDirty.Clear();
                PaintSoftware(*iBitmap, dirty);
                aGc.Activate(iWindow);
                aGc.SetDrawMode(CGraphicsContext::EDrawModeWriteAlpha);
                aGc.BitBlt(aRect.iTl, iBitmap, aRect);
                aGc.Deactivate();
            }
        } else
            iDirty.Clear();
    }
    iWindow.EndRedraw();
    if (iCommitted && !iClosing) {
        iCommitted = EFalse;
        iProcess.Channel().Send(EDisplayed, iIdentifier);
    }
}

void CEngineView::PaintSoftware(CFbsBitmap& aBitmap, const TDamageRegion& aRegion)
{
    aBitmap.BeginDataAccess();
    TUint8* pixels = reinterpret_cast<TUint8*>(aBitmap.DataAddress());
    const TInt stride = CFbsBitmap::ScanLineLength(aBitmap.SizeInPixels().iWidth, EColor16MAP);
    for (TInt i = 0; i < aRegion.Count(); ++i) {
        const TRect& rect = aRegion[i];
        iWebView->paint(pixels, stride, { rect.iTl.iX, rect.iTl.iY, rect.Width(), rect.Height() });
    }
    aBitmap.EndDataAccess();
}

// For the browser's list of windows.
void CEngineView::Snapshot(TInt aBitmap)
{
    CFbsBitmap bitmap;
    if (bitmap.Duplicate(aBitmap) != KErrNone || bitmap.DisplayMode() != EColor16MAP)
        return;
    TRect area(bitmap.SizeInPixels());
    area.Intersection(TRect(iRect.Size()));
    TDamageRegion region;
    region.Reset(area);
    iWebView->updateLayout();
    PaintSoftware(bitmap, region);
}

#if SYMBIAN_BROWSER_MEDIA
WebKitSymbian::MediaPlayer* CEngineView::createMediaPlayer(MediaPlayerClient& aClient, bool aHasVideo)
{
    return CreateMediaPlayer(*this, aClient, aHasVideo);
}

RWindow& CEngineView::VideoWindow()
{
    if (iVideoBackground)
        return iVideoWindow;
    iVideoBackground = new CVideoBackground(iVideoWindow);
    if (!iVideoBackground || iProcess.Windows().Construct(iVideoWindow, *iVideoBackground) != KErrNone) {
        delete iVideoBackground;
        iVideoBackground = nullptr;
        return iWindow;
    }
    iVideoWindow.SetBackgroundColor(KRgbBlack);
    iVideoWindow.SetExtent(iRect.iTl, iRect.Size());
    iVideoWindow.SetOrdinalPosition(-1);
    iVideoWindow.SetVisible(EFalse);
    iVideoWindow.Activate();
    return iVideoWindow;
}

TInt CEngineView::PrepareNativeVideoWindow()
{
    if (!iVideoBackground)
        return KErrNoMemory;
    iVideoWindow.SetVisible(ETrue);
    return iWebView->usesAcceleratedCompositing() ? KErrNone : KErrNotSupported;
}

RWsSession& CEngineView::VideoSession()
{
    return iProcess.Windows().Session();
}

CWsScreenDevice& CEngineView::VideoDevice()
{
    return iProcess.Windows().Device();
}

void CEngineView::setVideoUnderlayVisible(bool aVisible)
{
    if (iClosing)
        return;
    iWindow.SetSurfaceTransparency(aVisible);
    if (iVideoBackground && !aVisible)
        iVideoWindow.SetVisible(EFalse);
}
#endif

// WebViewClient

void CEngineView::didInvalidate(const WebKitSymbian::Rect& aRect)
{
    TRect rect(TPoint(aRect.x, aRect.y), TSize(aRect.width, aRect.height));
    rect.Intersection(TRect(iRect.Size()));
    if (iClosing || rect.IsEmpty())
        return;
    iDirty.Add(rect);
    iWindow.Invalidate(rect);
    iProcess.Windows().Session().Flush();
}

void CEngineView::StateChanged(TEvent aEvent)
{
    iProcess.UpdateState(*this);
    iProcess.Channel().Send(aEvent, iIdentifier);
}

void CEngineView::didChangeTitle(Text aTitle)
{
    if (iClosing)
        return;
    iProcess.Channel().SendText(iIdentifier, ToDesC(aTitle));
    iProcess.Channel().Send(ETitle, iIdentifier);
}

void CEngineView::didChangeURL(Text aUrl)
{
    if (iClosing)
        return;
    TBool added = EFalse;
    if (iWebView) {
        iProcess.UpdateState(*this);
        added = iWebView->historyAdditions() != iHistoryAdditions;
        iHistoryAdditions = iWebView->historyAdditions();
    }
    iCommitted = ETrue;
    iProcess.Channel().SendText(iIdentifier, ToDesC(aUrl));
    iProcess.Channel().Send(EUrl, iIdentifier, added);
}

void CEngineView::didChangeProgress(bool aLoading, double aProgress)
{
    if (iClosing)
        return;
    if (iWebView)
        iProcess.UpdateState(*this);
    iProcess.Channel().Send(EProgress, iIdentifier, aLoading, static_cast<TInt>(aProgress * 100));
}

void CEngineView::didChangeEditingState()
{
    if (!iClosing && iWebView)
        StateChanged(EEditingChanged);
}

void CEngineView::didChangeSelection()
{
    if (iClosing || !iWebView)
        return;
    if (iEditingFromClient)
        iProcess.UpdateState(*this);
    else
        StateChanged(ESelectionChanged);
}

void CEngineView::didCancelTouchSequence()
{
    iTouchTracker.clear();
}

void CEngineView::runJavaScriptAlert(Text aMessage)
{
    CDialogReply reply;
    iProcess.RunDialog(iIdentifier, EAlert, &aMessage, 1, 0, 0, reply);
}

bool CEngineView::runJavaScriptConfirm(Text aMessage)
{
    CDialogReply reply;
    return iProcess.RunDialog(iIdentifier, EConfirm, &aMessage, 1, 0, 0, reply) > 0;
}

bool CEngineView::runJavaScriptPrompt(Text aMessage, Text aDefault, TextResult& aResult)
{
    CDialogReply reply;
    const Text texts[] { aMessage, aDefault };
    if (iProcess.RunDialog(iIdentifier, EPrompt, texts, 2, 0, 0, reply) <= 0)
        return false;
    aResult.setText(ToText(reply.Text(0)));
    return true;
}

bool CEngineView::runAuthenticationChallenge(uint64_t, Text aOrigin, unsigned aAttempt, TextResult& aName, TextResult& aPassword)
{
    CDialogReply reply;
    iAuthenticationDialog = iProcess.NextDialog();
    TInt accepted = iProcess.RunDialog(iIdentifier, EAuthentication, &aOrigin, 1, aAttempt, 0, reply);
    iAuthenticationDialog = 0;
    if (accepted <= 0)
        return false;
    aName.setText(ToText(reply.Text(0)));
    aPassword.setText(ToText(reply.Text(1)));
    return true;
}

void CEngineView::cancelAuthenticationChallenge(uint64_t)
{
    if (!iAuthenticationDialog)
        return;
    iProcess.CancelDialog(iAuthenticationDialog);
    iProcess.Channel().Send(EDialogCancelled, iIdentifier, iAuthenticationDialog);
}

bool CEngineView::chooseFile(TextResult& aResult)
{
    CDialogReply reply;
    if (iProcess.RunDialog(iIdentifier, EChooseFile, nullptr, 0, 0, 0, reply) <= 0)
        return false;
    aResult.setText(ToText(reply.Text(0)));
    return true;
}

WebView* CEngineView::createWindow(bool aUserGesture)
{
    CDialogReply reply;
    const TInt identifier = iProcess.RunDialog(iIdentifier, ENewWindow, nullptr, 0, aUserGesture, 0, reply);
    CEngineView* view = identifier > 0 ? iProcess.View(identifier) : nullptr;
    return view ? view->iWebView : nullptr;
}

void CEngineView::showWindow()
{
    iProcess.Channel().Send(EShowWindow, iIdentifier);
}

void CEngineView::closeWindow()
{
    if (!iClosing)
        iProcess.Channel().Send(ECloseWindow, iIdentifier);
}

int CEngineView::runSelectPopup(const Text* aItems, int aCount, int aSelected)
{
    CDialogReply reply;
    // The reply is the index plus one, so that zero is a cancelled choice.
    return iProcess.RunDialog(iIdentifier, ESelect, aItems, aCount, aSelected, 0, reply) - 1;
}

DownloadSink* CEngineView::takeDownload(Text aUrl, Text aHeaders, Text aFileName, bool aResumable)
{
    // Longer than the download manager's KMaxUrlLength.
    if (iClosing || aUrl.length > 2048)
        return nullptr;
    DownloadSink* sink = iProcess.Downloads().Start(ToDesC(aUrl), ToDesC(aHeaders), ToDesC(aFileName), iProcess.ConnectionName(), aResumable);
    if (sink) {
        iDownload = 0;
        iProcess.Channel().Send(EDownloadStarted, iIdentifier, 0);
    }
    return sink;
}

void CEngineView::didStartDownload(uint64_t aIdentifier)
{
    iDownload = aIdentifier;
    iProcess.Channel().Send(EDownloadStarted, iIdentifier, static_cast<TInt>(aIdentifier));
}

int CEngineView::chooseDownloadDestination(uint64_t aIdentifier, Text aSource, Text aName, TextResult& aResult)
{
    CDialogReply reply;
    const Text texts[] { aSource, aName };
    TInt accepted = iProcess.RunDialog(iIdentifier, EDownloadDestination, texts, 2, static_cast<TInt>(aIdentifier), 0, reply);
    if (accepted <= 0)
        return accepted < 0 ? accepted : 1;
    aResult.setText(ToText(reply.Text(0)));
    return 0;
}

DownloadFile* CEngineView::createDownloadFile()
{
    return createNativeDownloadFile();
}

void CEngineView::didChangeDownloadProgress(uint64_t aIdentifier, uint64_t aReceived, int64_t aTotal)
{
    iProcess.Channel().Send(EDownloadProgress, iIdentifier, static_cast<TInt>(aIdentifier),
        static_cast<TInt>(aReceived >> 10), aTotal < 0 ? -1 : static_cast<TInt>(aTotal >> 10));
}

void CEngineView::didFinishDownload(uint64_t aIdentifier, Text aPath, DownloadFailure aFailure, int aError, int, Text aDescription)
{
    if (iDownload == aIdentifier)
        iDownload = 0;
    if (iClosing)
        return;
    iProcess.Channel().SendText(iIdentifier, ToDesC(aPath));
    iProcess.Channel().SendText(iIdentifier, ToDesC(aDescription));
    iProcess.Channel().Send(EDownloadFinished, iIdentifier, static_cast<TInt>(aIdentifier), static_cast<TInt>(aFailure), aError);
}
