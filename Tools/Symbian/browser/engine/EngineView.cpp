#include "EngineView.h"

#include "BrowserLog.h"
#include "BrowserSettings.h"
#include "DownloadFileNative.h"
#include "EngineProcess.h"
#include "SystemLabels.h"

#include <fbs.h>
#include <hal.h>
#include <string.h>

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

// Draws once nothing else wants to run, at CONE's priority for redraws.
class CEngineView::CFrame final : public CActive {
public:
    SYMBIAN_BROWSER_NATIVE_DELETE
    explicit CFrame(CEngineView& aView)
        : CActive(50)
        , iView(aView)
    {
        CActiveScheduler::Add(this);
    }
    ~CFrame() { Cancel(); }
    void Start()
    {
        if (IsActive())
            return;
        TRequestStatus* status = &iStatus;
        SetActive();
        User::RequestComplete(status, KErrNone);
    }

private:
    void RunL() { iView.DrawFrame(); }
    void DoCancel() { }
    CEngineView& iView;
};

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
    iFrame = new (ELeave) CFrame(*this);
    if (HAL::Get(HALData::EPointer3DMaxPressure, iMaximumPressure) != KErrNone)
        iMaximumPressure = 0;
#if SYMBIAN_BROWSER_COMPOSITING
    if (BrowserSetting("gpu-tiles")) {
        TRAPD(error, iSurface = CPageSurface::NewL(iProcess.Windows(), *this, iRect.Size()));
        if (error != KErrNone)
            BrowserLog("view %d: no window for EGL (%d)", iIdentifier, error);
    }
#endif
    iWebView = WebView::create(*this, iRect.Width(), iRect.Height());
    iWebView->setTouchView(iIdentifier);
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
    delete iSurface;
    delete iFrame;
    delete iBitmap;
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
        SetVisible(args[0]);
        break;
    case ELeaveFullscreen:
        iWebView->leaveFullscreen();
        break;
    case EPointer:
        HandlePointer(args);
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
    case ELinkCommand:
        if (args[0] == EOpenLinkInNewWindow)
            iWebView->openPressedLink();
        else if (args[0] == ECopyLink)
            iWebView->copyPressedLink();
        break;
    case ESelectText:
        iWebView->selectTextWithNextTouch();
        break;
    case ESaveImage:
        if (!iWebView->savePressedImage(ToText(text))) {
            BrowserLog("view %d: image not saved", iIdentifier);
            RFs fs;
            if (fs.Connect() == KErrNone) {
                fs.Delete(text);
                fs.Close();
            }
        }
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
    case ESetDesktopSite:
        iWebView->setDesktopUserAgent(args[0]);
        break;
    case EAllowAutoplay:
        iWebView->setMediaPlaybackRequiresUserGesture(false);
        break;
    case EClearCookies:
        iWebView->clearCookies();
        break;
    case EClearCache:
        iWebView->clearCache();
        break;
    case EClearStorage:
        iWebView->clearSiteStorage();
        break;
    case EClearHistory:
        iWebView->clearHistory();
        StateChanged(ESelectionChanged);
        break;
    case ESetCookies:
        iWebView->setCookiesEnabled(args[0]);
        break;
    case ESetCacheSize:
        WebView::setDiskCacheSize(args[0]);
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

void CEngineView::HandlePointer(const TInt32* aArguments)
{
    const TInt type = aArguments[0];
    const TInt pointer = aArguments[1];
    TInt32 position = aArguments[2];
    if (type == TPointerEvent::EDrag)
        iProcess.TakeDrag(pointer, aArguments[5], position);
    if (iClosing || iProcess.IsWaiting())
        return;
    const TPoint point(PackedX(position), PackedY(position));
    TouchState state;
    switch (type) {
    case TPointerEvent::EButton1Down:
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
    if (aArguments[3] >= 0 && iMaximumPressure > 0)
        pressure = static_cast<float>(Min<TInt>(aArguments[3], iMaximumPressure)) / iMaximumPressure;
    unsigned modifiers = 0;
    if (static_cast<TUint>(aArguments[4]) & EModifierShift)
        modifiers |= ShiftKey;
    if (static_cast<TUint>(aArguments[4]) & EModifierCtrl)
        modifiers |= ControlKey;
    if (static_cast<TUint>(aArguments[4]) & EModifierAlt)
        modifiers |= AltKey;
    if (!pointer)
        iGesture = TEngineTouches::Gesture(iIdentifier, aArguments[5]);
    const TPoint screen = iRect.iTl + point;
    SymbianBrowser::TouchFrame frame;
    if (!iTouchTracker.update(state, pointer, point.iX, point.iY, screen.iX, screen.iY, pressure, frame))
        return;
    if (iWebView->handleTouch(frame.points.data(), frame.count, modifiers, iGesture)
        && iWebView->lastTapWasOnFocusedEditableElement()) {
        iProcess.UpdateState(*this);
        iProcess.Channel().Send(ETappedField, iIdentifier);
    }
    if (state == TouchState::Pressed)
        iProcess.SetScrolled(iIdentifier, !iWebView->isAtTop());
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

// Pictures

void CEngineView::SetRect(const TRect& aRect)
{
    const TSize size = aRect.Size();
    const TBool resized = size != iRect.Size();
    const TBool wasEmpty = iRect.IsEmpty();
    iRect = aRect;
    if (!resized)
        return;
    if (iSurface)
        iSurface->SetSize(size);
    iDirty.Reset(TRect(size));
    iWebView->setSize(size.iWidth, size.iHeight);
    if (wasEmpty && iVisible)
        SetNativeWindow();
    ScheduleFrame();
}

void CEngineView::SetNativeWindow()
{
    // The phone's browser shows its first view before it has a size. EGL refuses
    // such a window, and the page would stay with software painting.
    if (iSurface && !iRect.IsEmpty())
        iWebView->setNativeWindow(iSurface->NativeWindow());
}

void CEngineView::SetVisible(TBool aVisible)
{
    if (iVisible == aVisible)
        return;
    iVisible = aVisible;
    if (aVisible) {
        SetNativeWindow();
        iDirty.Reset(TRect(iRect.Size()));
        iWebView->setVisible(true);
        ScheduleFrame();
    } else {
        // A hidden page needs no EGL surface or tiles.
        iWebView->setNativeWindow(nullptr);
        iWebView->setVisible(false);
    }
}

void CEngineView::PageSurfaceChanged(const TSurface& aSurface)
{
    TSurface surface = aSurface;
    // An empty extent is the whole window, which can have another size by then.
    if (surface.iExtent[0] == surface.iExtent[2] || surface.iExtent[1] == surface.iExtent[3]) {
        surface.iExtent[0] = surface.iExtent[1] = 0;
        surface.iExtent[2] = iRect.Width();
        surface.iExtent[3] = iRect.Height();
    }
    iProcess.Channel().SendText(iIdentifier, TPtrC(reinterpret_cast<const TText*>(&surface), sizeof(surface) / sizeof(TText)));
    iProcess.Channel().Send(ESurface, iIdentifier);
}

void CEngineView::ScheduleFrame()
{
    if (iFrame && !iClosing)
        iFrame->Start();
}

void CEngineView::DrawFrame()
{
    if (!iWebView || iClosing)
        return;
    if (iVisible) {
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
            if (iBitmap && iDirty.Count()) {
                const TDamageRegion dirty = iDirty;
                iDirty.Clear();
                PaintSoftware(*iBitmap, dirty);
                const TRect painted = dirty.Bounds();
                iProcess.Channel().Send(EBitmap, iIdentifier, iBitmap->Handle(), painted.iTl.iX, painted.iTl.iY, painted.iBr.iX, painted.iBr.iY);
            }
        } else
            iDirty.Clear();
    }
    iProcess.SetScrolled(iIdentifier, !iWebView->isAtTop());
    if (iCommitted) {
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
    const TSize size = bitmap.SizeInPixels();
    if (size.iWidth < iRect.Width() || size.iHeight < iRect.Height())
        return;
    bitmap.BeginDataAccess();
    iWebView->paintSnapshot(reinterpret_cast<TUint8*>(bitmap.DataAddress()), CFbsBitmap::ScanLineLength(size.iWidth, EColor16MAP));
    bitmap.EndDataAccess();
}

#if SYMBIAN_BROWSER_MEDIA
WebKitSymbian::MediaPlayer* CEngineView::createMediaPlayer(MediaPlayerClient& aClient, bool aHasVideo)
{
    return CreateMediaPlayer(*this, aClient, aHasVideo);
}

// Never asked for: the browser shows the player's surface.
RWindow& CEngineView::VideoWindow()
{
    User::Invariant();
    return *static_cast<RWindow*>(nullptr);
}

TInt CEngineView::PrepareNativeVideoWindow()
{
    return KErrNotSupported;
}

void CEngineView::VideoSurfaceChanged(const TSurfaceId* aSurface, const TRect& aExtent, const TRect& aViewport)
{
    TSurface surface { };
    if (aSurface) {
        surface.iSize = sizeof(surface);
        Mem::Copy(surface.iId, aSurface, sizeof(surface.iId));
        Mem::Copy(surface.iExtent, &aExtent, sizeof(surface.iExtent));
        Mem::Copy(surface.iViewport, &aViewport, sizeof(surface.iViewport));
    }
    if (!memcmp(&surface, &iVideoSurface, sizeof(surface)))
        return;
    const TBool replaced = memcmp(surface.iId, iVideoSurface.iId, sizeof(surface.iId));
    const TSurface last = iVideoSurface;
    iVideoSurface = surface;
    if (replaced && aSurface)
        BrowserLog("video: showing surface %08x at %d,%d,%d,%d of %d,%d,%d,%d", unsigned(surface.iId[0]), aExtent.iTl.iX, aExtent.iTl.iY,
            aExtent.iBr.iX, aExtent.iBr.iY, aViewport.iTl.iX, aViewport.iTl.iY, aViewport.iBr.iX, aViewport.iBr.iY);
    const TBool registered = iVideoRegistered;
    if (replaced) {
        // Without it, updates before the browser shows the surface are lost.
        const TInt error = aSurface ? iProcess.Windows().RegisterSurface(surface.iId) : KErrNone;
        if (error)
            BrowserLog("video: surface not registered (%d)", error);
        iVideoRegistered = aSurface && !error;
    }
    if (iVideoVisible && !iClosing)
        SendVideoSurface();
    if (replaced && registered)
        iProcess.Windows().UnregisterSurface(last.iId);
}

void CEngineView::SendVideoSurface()
{
    if (iVideoSurface.iSize)
        iProcess.Channel().SendText(iIdentifier, TPtrC(reinterpret_cast<const TText*>(&iVideoSurface), sizeof(iVideoSurface) / sizeof(TText)));
    iProcess.Channel().Send(EVideoSurface, iIdentifier);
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
    iProcess.Channel().Send(EVideoVisible, iIdentifier, aVisible);
    // The browser drops the surface when it hides the video.
    iVideoVisible = aVisible;
    if (aVisible)
        SendVideoSurface();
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
    ScheduleFrame();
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

// The project's own browser has one window.
bool CEngineView::opensWindows()
{
    return iProcess.Client() == EPhoneBrowser;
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

void CEngineView::didChangeFullscreen(bool aFullscreen, bool aLandscape)
{
    if (!iClosing)
        iProcess.Channel().Send(EFullscreen, iIdentifier, aFullscreen, aLandscape);
}

int CEngineView::runSelectPopup(const Text* aItems, int aCount, int aSelected)
{
    CDialogReply reply;
    // The reply is the index plus one, so that zero is a cancelled choice.
    return iProcess.RunDialog(iIdentifier, ESelect, aItems, aCount, aSelected, 0, reply) - 1;
}

void CEngineView::didPressLinkOrImage(int aX, int aY, Text aUrl, Text aImageFileName)
{
    if (iClosing)
        return;
    iProcess.Channel().SendText(iIdentifier, ToDesC(aUrl));
    iProcess.Channel().SendText(iIdentifier, ToDesC(aImageFileName));
    if (iProcess.Client() == EOwnBrowser) {
        static const TText* const defaults[] = { _S("View image"), _S("Save image"), _S("Copy link") };
        for (PressLabel which : { PressLabel::ViewImage, PressLabel::SaveImage, PressLabel::CopyLink }) {
            if (!(which == PressLabel::CopyLink ? aUrl : aImageFileName).length)
                continue;
            HBufC* label = nullptr;
            TRAP_IGNORE(label = PressLabelL(which));
            iProcess.Channel().SendText(iIdentifier, label ? TPtrC(*label) : TPtrC(defaults[static_cast<int>(which)]));
            delete label;
        }
    }
    iProcess.Channel().Send(EContextMenu, iIdentifier, ELinkMenu, aX, aY);
}

void CEngineView::didPressPage(int aX, int aY)
{
    if (iClosing)
        return;
    if (iProcess.Client() == EOwnBrowser) {
        static const TText* const defaults[] = { _S("Add bookmark"), _S("Select text") };
        TInt i = 0;
        for (PressLabel which : { PressLabel::AddBookmark, PressLabel::SelectText }) {
            HBufC* label = nullptr;
            TRAP_IGNORE(label = PressLabelL(which));
            iProcess.Channel().SendText(iIdentifier, label ? TPtrC(*label) : TPtrC(defaults[i]));
            delete label;
            ++i;
        }
    }
    iProcess.Channel().Send(EContextMenu, iIdentifier, EPageMenu, aX, aY);
}

void CEngineView::didPressEditableText(int aX, int aY, unsigned aCommands)
{
    if (iClosing)
        return;
    if (iProcess.Client() == EOwnBrowser) {
        static const TText* const defaults[] = { _S("Cut"), _S("Copy"), _S("Paste"), _S("Select all") };
        for (TInt i = 0; i < 4; ++i) {
            if (!(aCommands & 1 << i))
                continue;
            HBufC* label = nullptr;
            TRAP_IGNORE(label = EditCommandLabelL(static_cast<EditCommand>(i)));
            iProcess.Channel().SendText(iIdentifier, label ? TPtrC(*label) : TPtrC(defaults[i]));
            delete label;
        }
    }
    iProcess.Channel().Send(EContextMenu, iIdentifier, EFieldMenu, aX, aY, aCommands);
}

bool CEngineView::editCommandLabel(EditCommand aCommand, TextResult& aResult)
{
    HBufC* label = nullptr;
    TRAPD(error, label = EditCommandLabelL(aCommand));
    if (error) {
        BrowserLog("label of edit command %d error %d", static_cast<int>(aCommand), error);
        return false;
    }
    aResult.setText({ label->Ptr(), label->Length() });
    delete label;
    return true;
}

DownloadSink* CEngineView::takeDownload(Text aUrl, Text aHeaders, Text aFileName, bool aResumable)
{
    // Longer than the download manager's KMaxUrlLength.
    if (iClosing || aUrl.length > 2048 || iProcess.Client() == EOwnBrowser)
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
