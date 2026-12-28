#include "EngineBrCtl.h"

#include <aknedsts.h>
#include <aknedstsobs.h>
#include <akncommondialogsdynmem.h>
#include <aknlists.h>
#include <aknpopup.h>
#include <aknutils.h>
#include <apaapp.h>
#include <avkon.rsg>
#include <bautils.h>
#include <barsread.h>
#include <bitdev.h>
#include <eikenv.h>
#include <eikspane.h>
#include <avkon.hrh>
#include <eikon.hrh>
#include <fbs.h>
#include <gulicon.h>
#include <hal.h>
#include <driveinfo.h>
#include <pathinfo.h>
#include <txtfrmat.h>

// aknextendedinputcapabilities.h (eikctl.dll) is missing from the public SDK.
class CAknExtendedInputCapabilities : public CBase {
public:
    enum { ETypeId = 0x10282348 };
    enum TEvent { EActivatePenInputRequest = 0 };
    enum TEditorType { EUndefined, EEdwinBased };
    IMPORT_C static CAknExtendedInputCapabilities* NewL();
    IMPORT_C void SetEditorType(TInt aEditorType);
    IMPORT_C void ReportEventL(TInt aEvent, TAny* aParams);
};

using namespace EngineProtocol;

// WebKitSymbian::InputType, EditCommand, Modifier and Windows key codes.
enum TInputType { EInputNone, EInputText, EInputPassword, EInputNumber, EInputTelephone, EInputEmail, EInputUrl, EInputSearch, EInputMultiLine };
enum TEditCommand { EEditCut, EEditCopy, EEditPaste, EEditSelectAll };
enum { KShiftKey = 1, KControlKey = 2, KAltKey = 4 };
enum {
    KVkBack = 0x08, KVkTab = 0x09, KVkReturn = 0x0D, KVkEscape = 0x1B, KVkPrior = 0x21, KVkNext = 0x22, KVkEnd = 0x23, KVkHome = 0x24,
    KVkLeft = 0x25, KVkUp = 0x26, KVkRight = 0x27, KVkDown = 0x28, KVkDelete = 0x2E
};

const TInt KEditorFlags = EAknEditorFlagEnablePartialScreen | EAknEditorFlagSelectionVisible;
// aknconsts.h of later SDKs: the split view input opened or closed.
const TInt KSplitInputEnabled = 0x2001E2C0;
const TInt KSplitInputDisabled = 0x2001E2C1;
const TUint KDefaultZoom = 100;
_LIT(KDownloadDirectory, "Downloads\\");

static TUint Modifiers(TUint aNative)
    {
    TUint modifiers = 0;
    if (aNative & (EModifierShift | EModifierLeftShift | EModifierRightShift))
        modifiers |= KShiftKey;
    if (aNative & (EModifierCtrl | EModifierLeftCtrl | EModifierRightCtrl))
        modifiers |= KControlKey;
    if (aNative & (EModifierAlt | EModifierLeftAlt | EModifierRightAlt))
        modifiers |= KAltKey;
    return modifiers;
    }

static TInt WindowsKeyCode(TUint aCode)
    {
    switch (aCode)
        {
    case EKeyBackspace: return KVkBack;
    case EKeyTab: return KVkTab;
    case EKeyEnter:
    case EKeyDevice3: return KVkReturn;
    case EKeyEscape: return KVkEscape;
    case EKeyPageUp: return KVkPrior;
    case EKeyPageDown: return KVkNext;
    case EKeyHome: return KVkHome;
    case EKeyEnd: return KVkEnd;
    case EKeyLeftArrow: return KVkLeft;
    case EKeyUpArrow: return KVkUp;
    case EKeyRightArrow: return KVkRight;
    case EKeyDownArrow: return KVkDown;
    case EKeyDelete: return KVkDelete;
        }
    if (aCode >= 'a' && aCode <= 'z')
        return aCode - 'a' + 'A';
    if ((aCode >= 'A' && aCode <= 'Z') || (aCode >= '0' && aCode <= '9') || aCode == ' ')
        return aCode;
    return 0;
    }

CEngineBrCtl* CEngineBrCtl::NewL(CCoeControl* aParent, const TRect& aRect, TUint aCapabilities, TUint aCommandBase, const TObservers& aObservers)
    {
    CEngineBrCtl* self = new (ELeave) CEngineBrCtl(aCapabilities, aCommandBase, aObservers);
    CleanupStack::PushL(self);
    self->ConstructL(aParent, aRect);
    CleanupStack::Pop(self);
    return self;
    }

CEngineBrCtl::CEngineBrCtl(TUint aCapabilities, TUint aCommandBase, const TObservers& aObservers)
    : iCapabilities(aCapabilities), iCommandBase(aCommandBase), iObservers(aObservers), iShown(ETrue)
    {
    iSettings[TBrCtlDefs::ESettingsAutoLoadImages] = 1;
    iSettings[TBrCtlDefs::ESettingsCookiesEnabled] = 1;
    iSettings[TBrCtlDefs::ESettingsECMAScriptEnabled] = 1;
    iSettings[TBrCtlDefs::ESettingsZoomLevelMin] = 25;
    iSettings[TBrCtlDefs::ESettingsZoomLevelMax] = 400;
    iSettings[TBrCtlDefs::ESettingsZoomLevelDefault] = KDefaultZoom;
    }

void CEngineBrCtl::ConstructL(CCoeControl* aParent, const TRect& aRect)
    {
    iClient = CEngineClient::OpenL();
    iClient->Downloads().AddControlL(*this);
    iEditor = static_cast<TState*>(User::AllocZL(sizeof(TState)));
    iEditorStale = ETrue;
    iUrl = KNullDesC().AllocL();
    iTitle = KNullDesC().AllocL();
    iFind = KNullDesC().AllocL();
    iZoomLevels.AppendL(KDefaultZoom);

    CAknEdwinState* state = new (ELeave) CAknEdwinState;
    iEditorState = state;
    state->SetObjectProvider(this);
    state->SetFlags(KEditorFlags);
    iExtendedInput = CAknExtendedInputCapabilities::NewL();
    iExtendedInput->SetEditorType(CAknExtendedInputCapabilities::EEdwinBased);

    User::LeaveIfNull(aParent);
    SetContainerWindowL(*aParent);
    // The browser gives its window an empty shape, which the compositor takes for
    // no shape: only a transparent window does not hide the page behind it.
    EnableWindowTransparency();
    SetMopParent(aParent);
    SetRect(aRect);
    iPage = CPageWindow::NewL(*this, iClient->PageGroup(), PageRect());
    iView = iClient->AddViewL(*this);
    CreateView();
    ActivateL();
    }

CEngineBrCtl::~CEngineBrCtl()
    {
    iClosing = ETrue;
    if (iClient)
        {
        iClient->Downloads().RemoveControl(*this);
        if (iView)
            {
            Channel().Send(EDestroyView, iView);
            iClient->RemoveView(iView);
            }
        delete iPage;
        iClient->Close();
        }
    delete iEditorState;
    delete iExtendedInput;
    User::Free(iEditor);
    delete iInlineText;
    delete iUrl;
    delete iTitle;
    delete iFind;
    iZoomLevels.Close();
    iSubscribeTo.Close();
    iLoadObservers.Close();
    iStateObservers.Close();
    iCommandObservers.Close();
    }

void CEngineBrCtl::CreateView()
    {
    iSentRect = PageRect();
    Channel().Send(ECreateView, iView, iSentRect.iTl.iX, iSentRect.iTl.iY, iSentRect.iBr.iX, iSentRect.iBr.iY);
    if (!iSettings[TBrCtlDefs::ESettingsAutoLoadImages])
        Channel().Send(ESetImages, iView, EFalse);
    if (IsFocused())
        Channel().Send(EFocus, iView, ETrue);
    SetVisible();
    }

TRect CEngineBrCtl::PageRect() const
    {
    return TRect(PositionRelativeToScreen(), Size());
    }

// The page's window follows the control.
void CEngineBrCtl::SendRect()
    {
    const TRect rect = PageRect();
    if (!iView || rect == iSentRect)
        return;
    iSentRect = rect;
    iPage->SetRect(rect);
    Channel().Send(ESetRect, iView, rect.iTl.iX, rect.iTl.iY, rect.iBr.iX, rect.iBr.iY);
    }

void CEngineBrCtl::EngineRestarted()
    {
    iEditable = EFalse;
    iEditorStale = ETrue;
    iPage->Clear();
    CreateView();
    HandleProgress(EFalse, 100);
    if (iUrl->Length())
        {
        Channel().SendText(iView, *iUrl);
        Channel().Send(ELoadUrl, iView);
        }
    }

void CEngineBrCtl::EngineFailed()
    {
    iFailed = ETrue;
    iPage->Clear();
    HandleProgress(EFalse, 100);
    ReportLoadEvent(TBrCtlDefs::EEventLoadError);
    if (iObservers.iDialogs)
        TRAP_IGNORE(iObservers.iDialogs->DialogNotifyErrorL(KErrDied));
    }

void CEngineBrCtl::SetText(HBufC*& aStore, const TDesC& aText)
    {
    HBufC* text = aText.Alloc();
    if (!text)
        return;
    delete aStore;
    aStore = text;
    }

// Observers

void CEngineBrCtl::ReportLoadEvent(TBrCtlDefs::TBrCtlLoadEvent aEvent, TUint aSize)
    {
    for (TInt i = 0; i < iLoadObservers.Count() && !iClosing; ++i)
        {
        TRAP_IGNORE(iLoadObservers[i]->HandleBrowserLoadEventL(aEvent, aSize, iTransaction));
        }
    }

void CEngineBrCtl::ReportState(TBrCtlDefs::TBrCtlState aState, TInt aValue)
    {
    for (TInt i = 0; i < iStateObservers.Count(); ++i)
        iStateObservers[i]->StateChanged(aState, aValue);
    }

// The browser redraws its toolbar for the page's state.
void CEngineBrCtl::UpdateSoftkeys()
    {
    if (!iObservers.iSoftkeys)
        return;
    TRAP_IGNORE(iObservers.iSoftkeys->UpdateSoftkeyL(EKeyLeft, KNullDesC, 0, EChangeReasonIdle);
        iObservers.iSoftkeys->UpdateSoftkeyL(EKeyRight, KNullDesC, 0, EChangeReasonIdle));
    }

void CEngineBrCtl::AddLoadEventObserverL(MBrCtlLoadEventObserver* aObserver)
    {
    iLoadObservers.AppendL(aObserver);
    }

void CEngineBrCtl::RemoveLoadEventObserver(MBrCtlLoadEventObserver* aObserver)
    {
    TInt index = iLoadObservers.Find(aObserver);
    if (index >= 0)
        iLoadObservers.Remove(index);
    }

void CEngineBrCtl::AddStateChangeObserverL(MBrCtlStateChangeObserver* aObserver)
    {
    iStateObservers.AppendL(aObserver);
    }

void CEngineBrCtl::RemoveStateChangeObserver(MBrCtlStateChangeObserver* aObserver)
    {
    TInt index = iStateObservers.Find(aObserver);
    if (index >= 0)
        iStateObservers.Remove(index);
    }

void CEngineBrCtl::AddCommandObserverL(MBrCtlCommandObserver* aObserver)
    {
    iCommandObservers.AppendL(aObserver);
    }

void CEngineBrCtl::RemoveCommandObserver(MBrCtlCommandObserver* aObserver)
    {
    TInt index = iCommandObservers.Find(aObserver);
    if (index >= 0)
        iCommandObservers.Remove(index);
    }

// Commands

void CEngineBrCtl::HandleCommandL(TInt aCommand)
    {
    const TInt command = aCommand - iCommandBase;
    switch (command)
        {
    case TBrCtlDefs::ECommandCancelFetch:
        Channel().Send(EStop, iView);
        HandleProgress(EFalse, 100);
        break;
    case TBrCtlDefs::ECommandReload:
        Channel().Send(EReload, iView);
        break;
    case TBrCtlDefs::ECommandBack:
    case TBrCtlDefs::ECommandOneStepBack:
    case TBrCtlDefs::ECommandHistoryNavigateBack:
        Channel().Send(EGoBack, iView);
        break;
    case TBrCtlDefs::ECommandForward:
    case TBrCtlDefs::ECommandHistoryNavigateForward:
        Channel().Send(EGoForward, iView);
        break;
    case TBrCtlDefs::ECommandAppForeground:
        iShown = ETrue;
        SetVisible();
        break;
    case TBrCtlDefs::ECommandAppBackground:
        iShown = EFalse;
        SetVisible();
        break;
    case TBrCtlDefs::ECommandZoomIn:
        Channel().Send(EZoom, iView, ETrue);
        break;
    case TBrCtlDefs::ECommandZoomOut:
        Channel().Send(EZoom, iView, EFalse);
        break;
    case TBrCtlDefs::ECommandShowDownloads:
        iClient->Downloads().ShowL();
        break;
    case TBrCtlDefs::ECommandSaveLaunchParams:
        iClient->Downloads().PrepareToExit(iSettings[TBrCtlDefs::ESettingsLaunchAppUid],
            iSettings[TBrCtlDefs::ESettingsLaunchViewId], iSettings[TBrCtlDefs::ESettingsLaunchCustomMessageId]);
        break;
    case TBrCtlDefs::ECommandClearFind:
        Channel().Send(EClearFind, iView);
        break;
    case TBrCtlDefs::ECommandCopyText:
        Channel().Send(EEditCommand, iView, EEditCopy);
        break;
    case TBrCtlDefs::ECommandCutText:
        Channel().Send(EEditCommand, iView, EEditCut);
        break;
    case TBrCtlDefs::ECommandPasteText:
        Channel().Send(EEditCommand, iView, EEditPaste);
        break;
    default:
        break;
        }
    }

void CEngineBrCtl::SetBrowserSettingL(TUint aSetting, TUint aValue)
    {
    if (aSetting >= KSettings)
        return;
    TUint before = iSettings[aSetting];
    iSettings[aSetting] = aValue;
    if (aSetting == TBrCtlDefs::ESettingsAutoLoadImages && !before != !aValue)
        Channel().Send(ESetImages, iView, aValue != 0);
    }

TUint CEngineBrCtl::BrowserSettingL(TUint aSetting)
    {
    if (aSetting == TBrCtlDefs::ESettingsNumOfDownloads)
        return iClient->Downloads().Count() + (iDownload ? 1 : 0);
    return aSetting < KSettings ? iSettings[aSetting] : 0;
    }

void CEngineBrCtl::LoadUrlL(const TDesC& aUrl, TInt, TBrCtlDefs::TBrCtlCacheMode)
    {
    if (iFailed)
        {
        iObservers.iDialogs->DialogNotifyErrorL(KErrDied);
        return;
        }
    Channel().SendText(iView, aUrl);
    Channel().Send(ELoadUrl, iView);
    }

void CEngineBrCtl::LoadDataL(const TDesC& aUrl, const TDesC8& aData, const TDataType&, TUid)
    {
    HBufC* text = HBufC::NewLC(aData.Length());
    text->Des().Copy(aData);
    Channel().SendText(iView, aUrl);
    Channel().SendText(iView, *text);
    Channel().Send(ELoadHtml, iView);
    CleanupStack::PopAndDestroy(text);
    }

void CEngineBrCtl::InitLoadDataL(const TDesC&, const TDataType&, TUid, TUint, MBrCtlDataLoadSupplier*, MBrCtlDataLoadConsumer**)
    {
    User::Leave(KErrNotSupported);
    }

void CEngineBrCtl::LoadFileL(const TDesC& aFileName)
    {
    _LIT(KScheme, "file:///");
    HBufC* url = HBufC::NewLC(aFileName.Length() + KScheme().Length());
    TPtr text = url->Des();
    text.Copy(KScheme);
    for (TInt i = 0; i < aFileName.Length(); ++i)
        text.Append(aFileName[i] == '\\' ? TText('/') : aFileName[i]);
    LoadUrlL(*url, -1, TBrCtlDefs::ECacheModeNormal);
    CleanupStack::PopAndDestroy(url);
    }

void CEngineBrCtl::LoadFileL(RFile& aFileHandle)
    {
    TFileName name;
    User::LeaveIfError(aFileHandle.FullName(name));
    LoadFileL(name);
    }

void CEngineBrCtl::PostUrlL(const TDesC& aUrl, const TDesC8& aContentType, const TDesC8& aPostData, const TDesC8*, TAny*)
    {
    HBufC* type = HBufC::NewLC(aContentType.Length());
    type->Des().Copy(aContentType);
    HBufC* body = HBufC::NewLC(aPostData.Length());
    body->Des().Copy(aPostData);
    Channel().SendText(iView, aUrl);
    Channel().SendText(iView, *type);
    Channel().SendText(iView, *body);
    Channel().Send(EPostUrl, iView);
    CleanupStack::PopAndDestroy(2, type);
    }

RPointerArray<TBrCtlWmlServiceOption>* CEngineBrCtl::WMLOptionMenuItemsL()
    {
    // The browser counts the items without a check for NULL.
    return &iWmlOptions;
    }

void CEngineBrCtl::AddOptionMenuItemsL(CEikMenuPane&, TInt, TInt)
    {
    }

TUint CEngineBrCtl::ClearCache()
    {
    Channel().Send(EClearCache, iView);
    return 0;
    }

TBool CEngineBrCtl::IsUrlInCache(TDesC&)
    {
    return EFalse;
    }

TInt CEngineBrCtl::ClearItemInCache(TDesC&)
    {
    return KErrNotFound;
    }

HBufC* CEngineBrCtl::PageInfoLC(TBrCtlDefs::TBrCtlPageInfo aInfo)
    {
    switch (aInfo)
        {
    case TBrCtlDefs::EPageInfoTitle:
        return iReportingTitle && iLoading ? PaneTitleLC() : iTitle->AllocLC();
    case TBrCtlDefs::EPageInfoUrl:
    case TBrCtlDefs::EPageInfoHistoryUrl:
        return iUrl->AllocLC();
    case TBrCtlDefs::EPageInfoFocusedNodeUrl:
        User::Leave(KErrNotFound);
    default:
        return KNullDesC().AllocLC();
        }
    }

// The title pane scrolls a title that does not fit, redrawing it 20 times a second
// and starting again at each change, so while a page loads it gets one that fits.
HBufC* CEngineBrCtl::PaneTitleLC()
    {
    const CFont* font = AknLayoutUtils::FontFromId(EAknLogicalFontTitleFont);
    CEikStatusPane* pane = iEikonEnv->AppUiFactory()->StatusPane();
    const TUid title = TUid::Uid(EEikStatusPaneUidTitle);
    if (!font || !pane || !pane->PaneCapabilities(title).IsPresent())
        return iTitle->AllocLC();
    const TInt width = pane->PaneRectL(title).Width() * 9 / 10;
    const TInt fitting = font->TextCount(*iTitle, width);
    if (fitting >= iTitle->Length())
        return iTitle->AllocLC();
    // The pane takes the character U+2026 for its own mark of a cut title.
    _LIT(KDots, "...");
    HBufC* text = HBufC::NewLC(fitting + 3);
    TPtr target = text->Des();
    target = iTitle->Left(font->TextCount(*iTitle, width - font->TextWidthInPixels(KDots)));
    target.TrimRight();
    target.Append(KDots);
    return text;
    }

void CEngineBrCtl::ReportTitle()
    {
    iReportingTitle = ETrue;
    ReportLoadEvent(TBrCtlDefs::EEventTitleAvailable);
    iReportingTitle = EFalse;
    }

TBool CEngineBrCtl::NavigationAvailable(TBrCtlDefs::TBrCtlNavigationDirection aDirection)
    {
    return aDirection == TBrCtlDefs::ENavigationBack ? iCanGoBack : iCanGoForward;
    }

TUint16 CEngineBrCtl::SaveToFileL(const TDesC&)
    {
    User::Leave(KErrNotSupported);
    return 0;
    }

const TCertInfo* CEngineBrCtl::CertInfo()
    {
    return NULL;
    }

TInt CEngineBrCtl::ImageCountL()
    {
    return 0;
    }

TBrCtlDefs::TBrCtlElementType CEngineBrCtl::FocusedElementType()
    {
    if (!iEditable)
        return TBrCtlDefs::EElementNone;
    return iInputType == EInputMultiLine ? TBrCtlDefs::EElementTextAreaBox : TBrCtlDefs::EElementActivatedInputBox;
    }

HBufC* CEngineBrCtl::VersionInfoLC(TBrCtlDefs::TBrCtlVersionInfo aInfo)
    {
    _LIT(KName, "BrowserNG");
    _LIT(KVersionText, "WebKit 2.54");
    return aInfo == TBrCtlDefs::EVersionInfoName ? KName().AllocLC() : KVersionText().AllocLC();
    }

void CEngineBrCtl::SetSelfDownloadContentTypesL(TDesC&)
    {
    }

void CEngineBrCtl::SetParamL(TBrCtlDefs::TBrCtlParams, const TDesC&)
    {
    }

void CEngineBrCtl::LoadSavedPageL(const TDesC&, TDesC&)
    {
    User::Leave(KErrNotSupported);
    }

RArray<TUint>* CEngineBrCtl::ZoomLevels() const
    {
    return &iZoomLevels;
    }

int CEngineBrCtl::FindKeyword(const TDesC& aKeyword)
    {
    SetText(iFind, aKeyword);
    if (!aKeyword.Length())
        {
        Channel().Send(EClearFind, iView);
        return TBrCtlDefs::EFindNoMatches;
        }
    return FindKeywordAgain(ETrue);
    }

TBrCtlDefs::TBrCtlFindResponse CEngineBrCtl::FindKeywordAgain(TBool aForward)
    {
    Channel().SendText(iView, *iFind);
    Channel().Send(EFindText, iView, aForward);
    return TBrCtlDefs::EFindMatch;
    }

const RPointerArray<TBrCtlSubscribeTo>& CEngineBrCtl::SubscribeToMenuItemsL()
    {
    return iSubscribeTo;
    }

TBool CEngineBrCtl::OkToExit()
    {
    return iClient->Downloads().OkToExit();
    }

void CEngineBrCtl::HandleDownloadCommandL(TUint16 aDownload, TBrCtlDefs::TBrCtlDownloadCmd aCommand)
    {
    if (iDownload && iDownload == aDownload)
        {
        if (aCommand == TBrCtlDefs::EDownloadCmdCancel)
            Channel().Send(ECancelDownload, iView);
        return;
        }
    iClient->Downloads().HandleCommandL(aDownload, aCommand);
    }

CGulIcon* CEngineBrCtl::GetBitmapData(const TDesC&, TBrCtlDefs::TBrCtlBitmapInfo)
    {
    return NULL;
    }

MWidgetExtension* CEngineBrCtl::CreateWidgetExtensionL(MWidgetCallback&)
    {
    User::Leave(KErrNotSupported);
    return NULL;
    }

TBrCtlImageCarrier* CEngineBrCtl::FocusedImageLC()
    {
    User::Leave(KErrNotFound);
    return NULL;
    }

TBool CEngineBrCtl::IsSynchRequestPending()
    {
    return EFalse;
    }

// The browser passes a bitmap it has not created.
void CEngineBrCtl::TakeSnapshotL(CFbsBitmap& aSnapshot)
    {
    CFbsBitmap* page = new (ELeave) CFbsBitmap;
    CleanupStack::PushL(page);
    User::LeaveIfError(page->Create(Size(), EColor16MAP));
    Channel().Send(ESnapshot, iView, page->Handle());
    iClient->Sync();
    if (!aSnapshot.Handle())
        User::LeaveIfError(aSnapshot.Create(Size(), EColor16MU));
    CFbsBitmapDevice* device = CFbsBitmapDevice::NewL(&aSnapshot);
    CleanupStack::PushL(device);
    CFbsBitGc* gc = NULL;
    User::LeaveIfError(device->CreateContext(gc));
    CleanupStack::PushL(gc);
    // The page's top as wide as it is, in the snapshot's shape.
    TSize size = aSnapshot.SizeInPixels();
    TSize source = Size();
    if (size.iWidth > 0)
        source.iHeight = Min(source.iHeight, source.iWidth * size.iHeight / size.iWidth);
    gc->DrawBitmap(TRect(size), page, TRect(source));
    CleanupStack::PopAndDestroy(3, page);
    }

void CEngineBrCtl::SetHistoryObserver(MHistoryObserver* aObserver)
    {
    iHistory = aObserver;
    }

// The browser has already moved in its list.
void CEngineBrCtl::LoadHistoryUrl(const TDesC8& aUrl)
    {
    HBufC* url = HBufC::New(aUrl.Length());
    if (!url)
        return;
    url->Des().Copy(aUrl);
    iHistoryLoad = ETrue;
    Channel().SendText(iView, *url);
    Channel().Send(ELoadUrl, iView, ETrue);
    delete url;
    }

// Engine events

void CEngineBrCtl::ReportHistoryL(TBool aAdded)
    {
    const TBool known = iHistoryLoad;
    iHistoryLoad = EFalse;
    if (!iHistory || !iUrl->Length())
        return;
    if (aAdded && !known)
        iHistory->AddEntry();
    HBufC8* url = HBufC8::NewLC(iUrl->Length());
    url->Des().Copy(*iUrl);
    iHistory->SetUrlL(*url);
    CleanupStack::PopAndDestroy(url);
    }

void CEngineBrCtl::HandleProgress(TBool aLoading, TInt aPercent)
    {
    if (aLoading && !iLoading)
        {
        iLoading = iAwaitingContent = ETrue;
        iPercent = 0;
        ++iTransaction;
        ReportLoadEvent(TBrCtlDefs::EEventUrlLoadingStart);
        ReportLoadEvent(TBrCtlDefs::EEventNewContentStart);
        ReportLoadEvent(TBrCtlDefs::EEventNewUrlContentArrived, 100);
        }
    if (!iLoading)
        return;
    if (aPercent > iPercent)
        {
        TInt added = aPercent - iPercent;
        iPercent = aPercent;
        ReportLoadEvent(TBrCtlDefs::EEventMoreUrlContentArrived, added);
        }
    if (aLoading)
        return;
    iLoading = EFalse;
    ReportContentDisplayed();
    ReportLoadEvent(TBrCtlDefs::EEventTitleAvailable);
    ReportLoadEvent(TBrCtlDefs::EEventUrlLoadingFinished);
    ReportLoadEvent(TBrCtlDefs::EEventContentFinished);
    ReportLoadEvent(TBrCtlDefs::EEventLoadFinished);
    UpdateSoftkeys();
    }

// The browser leaves the address field for the page at this event.
void CEngineBrCtl::ReportContentDisplayed()
    {
    if (!iAwaitingContent)
        return;
    iAwaitingContent = EFalse;
    ReportLoadEvent(TBrCtlDefs::EEventNewContentDisplayed);
    UpdateSoftkeys();
    }

void CEngineBrCtl::HandleEngineEventL(const TMessage& aMessage, const CEngineTexts& aTexts)
    {
    const TInt32* args = aMessage.iArgs;
    const TInt32 bit = 1 << (iView & 31);
    const TBool canGoBack = (iClient->State().iCanGoBack & bit) != 0;
    const TBool canGoForward = (iClient->State().iCanGoForward & bit) != 0;
    if (canGoBack != iCanGoBack || canGoForward != iCanGoForward)
        {
        iCanGoBack = canGoBack;
        iCanGoForward = canGoForward;
        ReportState(TBrCtlDefs::EStateHistoryBeginning, !iCanGoBack);
        ReportState(TBrCtlDefs::EStateHistoryEnd, !iCanGoForward);
        UpdateSoftkeys();
        }
    switch (aMessage.iType)
        {
    case EDisplayed:
        ReportContentDisplayed();
        break;
    case ESurface:
        iPage->SetSurface(aTexts.At(0));
        break;
    case EBitmap:
        iPage->SetBitmap(args[0], TRect(args[1], args[2], args[3], args[4]));
        break;
    case EVideoVisible:
        iPage->SetVideoVisible(args[0]);
        break;
    case EVideoSurface:
        iPage->SetVideoSurface(aTexts.At(0));
        break;
    case EngineProtocol::ETitle:
        SetText(iTitle, aTexts.At(0));
        if (iHistory)
            iHistory->SetTitle(*iTitle);
        ReportTitle();
        break;
    case EUrl:
        SetText(iUrl, aTexts.At(0));
        ReportHistoryL(args[0]);
        ReportLoadEvent(TBrCtlDefs::EEventUrlUpdate);
        // A page from the engine's page cache, or a new state of the same
        // page, loads nothing; the browser needs a load to show its address.
        if (!iLoading)
            {
            HandleProgress(ETrue, 0);
            HandleProgress(EFalse, 100);
            }
        break;
    case EProgress:
        HandleProgress(args[0], args[1]);
        break;
    case EEditingChanged:
        UpdateEditorL();
        break;
    case ESelectionChanged:
        iEditorStale = ETrue;
        if (iSplitInput && iEditable)
            RevealCaret();
        if (iEditable)
            ReportEditorEventL(MAknEdStateObserver::EAknSyncEdwinState);
        break;
    case ETappedField:
        UpdateEditorL();
        if (iEditable)
            iExtendedInput->ReportEventL(CAknExtendedInputCapabilities::EActivatePenInputRequest, NULL);
        break;
    case EDialog:
        RunDialogL(args[0], args[1], args[2], aTexts);
        break;
    case EDialogCancelled:
        if (iPopup)
            iPopup->CancelPopup();
        if (iObservers.iDialogs)
            iObservers.iDialogs->CancelAll();
        // The phone's CancelAll() leaves the login dialog open.
        if (static_cast<CCoeAppUi*>(iCoeEnv->AppUi())->IsDisplayingMenuOrDialog())
            {
            TKeyEvent escape = { EKeyEscape, EStdKeyEscape, 0, 0 };
            iCoeEnv->SimulateKeyEventL(escape, EEventKey);
            }
        break;
    case EDownloadStarted:
        iDownload = args[0];
        break;
    case EDownloadProgress:
        if (iObservers.iDownload)
            iObservers.iDownload->HandleDownloadEventL(args[0], EDownloadEventProgress, args[1] * 1024);
        break;
    case EDownloadFinished:
        HandleDownloadFinishedL(args[0], args[1], args[2]);
        break;
    case EngineProtocol::EShowWindow:
        if (iObservers.iWindow)
            iObservers.iWindow->HandleWindowCommandL(KNullDesC, ::EShowWindow);
        break;
    case EngineProtocol::ECloseWindow:
        if (iObservers.iWindow)
            iObservers.iWindow->HandleWindowCommandL(KNullDesC, ::ECloseWindow);
        break;
    default:
        break;
        }
    }

void CEngineBrCtl::AlertL(const TDesC& aMessage)
    {
    if (iObservers.iDialogs)
        iObservers.iDialogs->DialogAlertL(KNullDesC, aMessage);
    else
        CEikonEnv::InfoWinL(aMessage, KNullDesC);
    }

// The localized label of a button in a CBA resource.
// The provider's own list wants a double tap where the browser taps once.
// Without a left softkey a popup list accepts no taps.
TInt CEngineBrCtl::SelectL(const CEngineTexts& aItems, TInt aSelected)
    {
    CEikFormattedCellListBox* list = new (ELeave) CAknSinglePopupMenuStyleListBox;
    CleanupStack::PushL(list);
    iPopup = CAknPopupList::NewL(list, R_AVKON_SOFTKEYS_OK_CANCEL, AknPopupLayouts::EMenuWindow);
    CleanupStack::PushL(iPopup);
    CDesCArray* items = new (ELeave) CDesCArraySeg(8);
    CleanupStack::PushL(items);
    for (TInt i = 0; i < aItems.Count(); ++i)
        {
        // A tab would start another column.
        HBufC* item = aItems.At(i).AllocLC();
        TPtr text = item->Des();
        AknTextUtils::ReplaceCharacters(text, _L("\t\n"), ' ');
        items->AppendL(text);
        CleanupStack::PopAndDestroy(item);
        }
    list->ConstructL(iPopup, CEikListBox::ELeftDownInViewRect);
    list->CreateScrollBarFrameL(ETrue);
    list->ScrollBarFrame()->SetScrollBarVisibilityL(CEikScrollBarFrame::EOff, CEikScrollBarFrame::EAuto);
    list->Model()->SetItemTextArray(items);
    CleanupStack::Pop(items);
    list->Model()->SetOwnershipType(ELbmOwnsItemArray);
    list->HandleItemAdditionL();
    if (aSelected >= 0 && aSelected < aItems.Count())
        list->SetCurrentItemIndex(aSelected);
    CleanupStack::Pop(iPopup);
    const TBool accepted = iPopup->ExecuteLD();
    iPopup = NULL;
    TInt index = accepted ? list->CurrentItemIndex() : KErrNotFound;
    CleanupStack::PopAndDestroy(list);
    return index;
    }

static HBufC* SoftkeyTextLC(TInt aCba, TInt aIndex)
    {
    HBufC* text = HBufC::NewLC(64);
    TResourceReader cba;
    CCoeEnv::Static()->CreateResourceReaderLC(cba, aCba);
    cba.ReadInt32();
    cba.ReadInt16();
    cba.ReadInt32();
    const TInt count = cba.ReadInt16();
    for (TInt i = 0; i < count; ++i)
        {
        TResourceReader* reader = &cba;
        TResourceReader linked;
        const TInt version = cba.ReadUint8();
        const TBool link = version & EEikCbaButtonLink;
        if (link)
            {
            CCoeEnv::Static()->CreateResourceReaderLC(linked, cba.ReadInt32());
            reader = &linked;
            if (linked.ReadUint8() & EEikEnhancedCbaButton)
                linked.ReadUint8();
            }
        else if (version & EEikEnhancedCbaButton)
            cba.ReadUint8();
        reader->ReadInt16();
        TPtrC label = reader->ReadTPtrC();
        if (i == aIndex)
            text->Des().Copy(label.Left(64));
        reader->ReadTPtrC();
        reader->ReadInt32();
        if (link)
            CleanupStack::PopAndDestroy();
        }
    CleanupStack::PopAndDestroy();
    return text;
    }

// Shows a dialog the engine waits for, and replies whatever happens.
TBool CEngineBrCtl::RunDialogL(TInt aDialog, TInt aKind, TInt aArgument, const CEngineTexts& aTexts)
    {
    // The browser can close this control while the dialog is open.
    CEngineClient* client = iClient;
    const TInt view = iView;
    TInt result = 0;
    CDesCArrayFlat* reply = new (ELeave) CDesCArrayFlat(2);
    CleanupStack::PushL(reply);
    MBrCtlDialogsProvider* dialogs = iObservers.iDialogs;
    const TBool focused = IsFocused();
    TRAPD(error,
        switch (aKind)
            {
        case EAlert:
            AlertL(aTexts.At(0));
            result = 1;
            break;
        case EConfirm:
            if (dialogs)
                {
                HBufC* yes = SoftkeyTextLC(R_AVKON_SOFTKEYS_OK_CANCEL, 0);
                HBufC* no = SoftkeyTextLC(R_AVKON_SOFTKEYS_OK_CANCEL, 1);
                result = dialogs->DialogConfirmL(KNullDesC, aTexts.At(0), *yes, *no);
                CleanupStack::PopAndDestroy(2, yes);
                }
            break;
        case EPrompt:
            if (dialogs)
                {
                HBufC* text = NULL;
                result = dialogs->DialogPromptLC(KNullDesC, aTexts.At(0), aTexts.At(1), text);
                reply->AppendL(text ? *text : KNullDesC());
                CleanupStack::PopAndDestroy(text);
                }
            break;
        case ESelect:
            result = SelectL(aTexts, aArgument) + 1;
            break;
        case EAuthentication:
            if (dialogs)
                {
                HBufC* name = NULL;
                HBufC* password = NULL;
                result = dialogs->DialogUserAuthenticationLC(aTexts.At(0), KNullDesC, KNullDesC, name, password, ETrue);
                reply->AppendL(name ? *name : KNullDesC());
                reply->AppendL(password ? *password : KNullDesC());
                CleanupStack::PopAndDestroy(2);
                }
            break;
        case ENewWindow:
            if (iObservers.iWindow)
                {
                // The browser returns an existing window of the same name.
                _LIT(KNameFormat, "engine%d");
                TBuf<32> name;
                name.Format(KNameFormat, User::NTickCount());
                TPtrC url;
                TPtrC target(name);
                CBrCtlInterface* window = iObservers.iWindow->OpenWindowL(url, &target, aArgument, NULL);
                if (window && window != this)
                    result = static_cast<CEngineBrCtl*>(window)->iView;
                }
            break;
        case EChooseFile:
            {
            TFileName path;
            result = AknCommonDialogsDynMem::RunSelectDlgLD(AknCommonDialogsDynMem::EMemoryTypePhone
                | AknCommonDialogsDynMem::EMemoryTypeInternalMassStorage | AknCommonDialogsDynMem::EMemoryTypeMMCExternal, path, 0);
            reply->AppendL(path);
            break;
            }
        case EDownloadDestination:
            {
            // The phone's download folder, under a name not in use.
            TFileName path = PathInfo::PhoneMemoryRootPath();
            TInt drive = KErrNotFound;
            if (DriveInfo::GetDefaultDrive(DriveInfo::EDefaultMassStorage, drive) == KErrNone && drive != EDriveC)
                {
                TChar letter;
                if (RFs::DriveToChar(drive, letter) == KErrNone)
                    {
                    path.Zero();
                    path.Append(letter);
                    path.Append(_L(":\\"));
                    }
                }
            path.Append(KDownloadDirectory);
            BaflUtils::EnsurePathExistsL(iCoeEnv->FsSession(), path);
            path.Append(aTexts.At(1).Left(path.MaxLength() - path.Length() - 8));
            User::LeaveIfError(CApaApplication::GenerateFileName(iCoeEnv->FsSession(), path));
            result = !dialogs || !iObservers.iDownload
                || iObservers.iDownload->NewDownloadL(aArgument, path, KNullDesC, aTexts.At(0));
            reply->AppendL(path);
            break;
            }
            }
        );
    if (error)
        result = 0;
    CEngineChannel& channel = client->Channel();
    for (TInt i = 0; result && i < reply->Count(); ++i)
        channel.SendText(view, reply->MdcaPoint(i));
    channel.Send(EDialogReply, view, aDialog, result);
    if (focused && client->HasView(view))
        TakeFocus();
    CleanupStack::PopAndDestroy(reply);
    return result;
    }

void CEngineBrCtl::HandleDownloadFinishedL(TInt aIdentifier, TInt aFailure, TInt aError)
    {
    iDownload = 0;
    if (iObservers.iDownload)
        iObservers.iDownload->HandleDownloadEventL(aIdentifier,
            aFailure ? EDownloadEventError : EDownloadEventCompleted, aFailure ? aError : 0);
    }

// CCoeControl

void CEngineBrCtl::SetActive(TBool aActive)
    {
    iInactive = !aActive;
    SetVisible();
    }

void CEngineBrCtl::SetVisible()
    {
    const TBool visible = iShown && !iInactive && IsVisible();
    if (visible)
        iClient->PlacePageGroup();
    iPage->MakeVisible(visible);
    Channel().Send(EVisible, iView, visible);
    }

// In milliseconds. The window server's time: a busy phone delivers several
// events at once, and the speed of the finger comes from their times.
TUint32 CEngineBrCtl::PointerTime() const
    {
    TTime time;
    time.UniversalTime();
    const TWsEvent& event = iCoeEnv->LastEvent();
    if (event.Type() == EEventPointer)
        time = event.Time();
    return I64LOW(time.Int64() / 1000);
    }

void CEngineBrCtl::HandlePagePointer(const TPointerEvent& aEvent)
    {
    const TAdvancedPointerEvent* advanced = aEvent.AdvancedPointerEvent();
    const TInt pointer = advanced ? advanced->PointerNumber() : 0;
    if (pointer < 0 || pointer >= KMaximumPointers)
        return;
    const TInt32 position = PackPoint(aEvent.iPosition.iX, aEvent.iPosition.iY);
    TTouch touch;
    touch.iType = aEvent.iType;
    touch.iView = iView;
    touch.iPointer = pointer;
    touch.iGesture = iGestures[pointer] + (aEvent.iType == TPointerEvent::EButton1Down);
    touch.iPosition = position;
    touch.iTime = PointerTime();
    iClient->AddTouch(touch);
    TDrag* drag = iClient->Drags();
    drag = drag ? drag + pointer : NULL;
    switch (aEvent.iType)
        {
    case TPointerEvent::EButton1Down:
        ++iGestures[pointer];
        if (drag)
            {
            drag->iPosition = position;
            drag->iGesture = iGestures[pointer];
            drag->iPending = EFalse;
            }
        TakeFocus();
        break;
    case TPointerEvent::EDrag:
        if (drag)
            {
            drag->iPosition = position;
            if (drag->iPending)
                return;
            drag->iPending = ETrue;
            }
        break;
    case TPointerEvent::EButton1Up:
    case TPointerEvent::EOutOfRange:
        break;
    default:
        return;
        }
    Channel().Send(EPointer, iView, aEvent.iType, pointer, position, advanced ? advanced->Pressure() : -1,
        aEvent.iModifiers, iGestures[pointer]);
    }

void CEngineBrCtl::MakeVisible(TBool aVisible)
    {
    CCoeControl::MakeVisible(aVisible);
    if (iPage && iView)
        SetVisible();
    }

TSize CEngineBrCtl::MinimumSize()
    {
    return Size();
    }

TSize CEngineBrCtl::ContentSize()
    {
    return Size();
    }

TInt CEngineBrCtl::CountComponentControls() const
    {
    return 0;
    }

CCoeControl* CEngineBrCtl::ComponentControl(TInt) const
    {
    return NULL;
    }

void CEngineBrCtl::SizeChanged()
    {
    SendRect();
    if (iView && iEditable)
        RevealCaret();
    }

void CEngineBrCtl::PositionChanged()
    {
    SendRect();
    }

void CEngineBrCtl::SetFocus(TBool aFocus, TDrawNow aDrawNow)
    {
    CCoeControl::SetFocus(aFocus, aDrawNow);
    }

// The browser gives its own controls the focus back after a dialog and learns of
// touches from its windows only, so the page asks for the focus itself.
void CEngineBrCtl::TakeFocus()
    {
    CCoeAppUi* ui = static_cast<CCoeAppUi*>(iCoeEnv->AppUi());
    if (IsFocused() || !IsVisible() || ui->IsDisplayingMenuOrDialog())
        return;
    CCoeControl* top = this;
    while (top->Parent())
        top = top->Parent();
    CCoeControl* focused = ui->TopFocusedControl();
    if (focused && focused != top)
        focused->SetFocus(EFalse);
    top->SetFocus(ETrue);
    }

void CEngineBrCtl::FocusChanged(TDrawNow)
    {
    if (iView)
        Channel().Send(EFocus, iView, IsFocused());
    }

TKeyResponse CEngineBrCtl::OfferKeyEventL(const TKeyEvent& aKeyEvent, TEventCode aType)
    {
    if (aType != EEventKey)
        return EKeyWasNotConsumed;
    TUint code = aKeyEvent.iCode;
    TUint modifiers = Modifiers(aKeyEvent.iModifiers);
    // Ctrl+letter arrives as a C0 code; the scan code tells it from Tab, Enter.
    if ((modifiers & KControlKey) && !(modifiers & KAltKey) && code >= 1 && code <= 26
        && aKeyEvent.iScanCode >= 'A' && aKeyEvent.iScanCode <= 'Z')
        code += 'a' - 1;
    TInt key = WindowsKeyCode(code);
    TInt character = 0;
    if (code == EKeyEnter || code == EKeyDevice3)
        character = '\r';
    else if (code >= ' ' && code < ENonCharacterKeyBase && code != EKeyDelete)
        character = code;
    if (!key && !character)
        return EKeyWasNotConsumed;
    Channel().Send(EKey, iView, key, character, modifiers);
    iEditorStale = iUnsynchronized = ETrue;
    return EKeyWasConsumed;
    }

void CEngineBrCtl::HandleResourceChange(TInt aType)
    {
    CCoeControl::HandleResourceChange(aType);
    if (aType == KSplitInputEnabled)
        {
        iSplitInput = ETrue;
        RevealCaret();
        }
    else if (aType == KSplitInputDisabled)
        iSplitInput = EFalse;
    }

// The page's fields

const TState& CEngineBrCtl::State() const
    {
    if (iUnsynchronized)
        {
        iClient->Sync();
        iUnsynchronized = EFalse;
        }
    if (iEditorStale)
        {
        iClient->ReadState(*iEditor);
        iEditorStale = EFalse;
        }
    return *iEditor;
    }

TCoeInputCapabilities CEngineBrCtl::InputCapabilities() const
    {
    if (!iEditable)
        return TCoeInputCapabilities(TCoeInputCapabilities::ENone);
    TUint capabilities = TCoeInputCapabilities::ENavigation;
    if (iInputType == EInputPassword)
        capabilities |= TCoeInputCapabilities::ESecretText;
    else if (iInputType == EInputNumber)
        capabilities |= TCoeInputCapabilities::EWesternNumericReal;
    else
        capabilities |= TCoeInputCapabilities::EAllText;
    CEngineBrCtl* self = const_cast<CEngineBrCtl*>(this);
    TCoeInputCapabilities result(capabilities, self, NULL);
    result.SetObjectProvider(self);
    return result;
    }

TTypeUid::Ptr CEngineBrCtl::MopSupplyObject(TTypeUid aId)
    {
    if (aId.iUid == CAknExtendedInputCapabilities::ETypeId)
        return aId.MakePtr(iExtendedInput);
    return CCoeControl::MopSupplyObject(aId);
    }

void CEngineBrCtl::UpdateEditorL()
    {
    iEditorStale = ETrue;
    const TState& state = State();
    TInt type = state.iView == iView ? state.iInputType : EInputNone;
    if (type == iInputType && iEditable == (type != EInputNone))
        return;
    iInputType = type;
    iEditable = type != EInputNone;
    if (iInlineEditing && !iEditable)
        {
        iInlineEditing = EFalse;
        delete iInlineText;
        iInlineText = NULL;
        }
    CAknEdwinState* editor = static_cast<CAknEdwinState*>(iEditorState);
    if (iEditable && editor && iEditorStateUid == KNullUid)
        {
        TInt flags = KEditorFlags;
        TInt mode = EAknEditorTextInputMode;
        TInt permitted = EAknEditorAllInputModes;
        TInt letterCase = EAknEditorTextCase;
        switch (type)
            {
        case EInputPassword:
            flags |= EAknEditorFlagNoT9 | EAknEditorFlagLatinInputModesOnly;
            mode = EAknEditorSecretAlphaInputMode;
            permitted = EAknEditorSecretAlphaInputMode | EAknEditorNumericInputMode;
            letterCase = EAknEditorLowerCase;
            break;
        case EInputNumber:
        case EInputTelephone:
            mode = permitted = EAknEditorNumericInputMode;
            break;
        case EInputEmail:
        case EInputUrl:
            flags |= EAknEditorFlagNoT9 | EAknEditorFlagLatinInputModesOnly;
            letterCase = EAknEditorLowerCase;
            break;
            }
        editor->SetFlags(flags);
        editor->SetDefaultInputMode(mode);
        editor->SetCurrentInputMode(mode);
        editor->SetPermittedInputModes(permitted);
        editor->SetDefaultCase(letterCase);
        editor->SetCurrentCase(letterCase);
        editor->SetPermittedCases(EAknEditorAllCaseModes);
        editor->SetNumericKeymap(EAknEditorStandardNumberModeKeymap);
        editor->ReportAknEdStateEventL(MAknEdStateObserver::EAknEdwinStateFlagsUpdate);
        editor->ReportAknEdStateEventL(MAknEdStateObserver::EAknEdwinStateInputModeUpdate);
        editor->ReportAknEdStateEventL(MAknEdStateObserver::EAknEdwinStateCaseModeUpdate);
        }
    iCoeEnv->InputCapabilitiesChanged();
    }

void CEngineBrCtl::ReportEditorEventL(TInt aEvent)
    {
    if (iEditorState && iEditorStateUid == KNullUid)
        static_cast<CAknEdwinState*>(iEditorState)->ReportAknEdStateEventL(MAknEdStateObserver::EAknEdwinStateEvent(aEvent));
    }

// Keeps the caret in view as the split view input opens over the page.
void CEngineBrCtl::RevealCaret()
    {
    if (!iEditable)
        return;
    iUnsynchronized = iEditorStale = ETrue;
    const TState& state = State();
    const TInt margin = 16;
    const TInt height = Size().iHeight;
    if (state.iCaretY < margin || state.iCaretY + state.iCaretHeight > height - margin)
        Channel().Send(EScrollBy, iView, 0, state.iCaretY - Max(margin, (height - state.iCaretHeight) / 2));
    }

void CEngineBrCtl::SendComposition(TInt aCommand, const TDesC& aText, TInt aCursor)
    {
    Channel().SendText(iView, aText);
    Channel().Send(aCommand, iView, aCursor);
    iEditorStale = iUnsynchronized = ETrue;
    }

void CEngineBrCtl::StartFepInlineEditL(const TDesC& aText, TInt aCursor, TBool, const MFormCustomDraw*,
    MFepInlineTextFormatRetriever&, MFepPointerEventHandlerDuringInlineEdit&)
    {
    iInlineEditing = ETrue;
    UpdateFepInlineTextL(aText, aCursor);
    }

void CEngineBrCtl::StartFepInlineEditL(TBool& aSetToTrue, const TCursorSelection& aSelection, const TDesC& aText, TInt aCursor,
    TBool, const MFormCustomDraw*, MFepInlineTextFormatRetriever&, MFepPointerEventHandlerDuringInlineEdit&)
    {
    aSetToTrue = ETrue;
    SetCursorSelectionForFepL(aSelection);
    iInlineEditing = ETrue;
    UpdateFepInlineTextL(aText, aCursor);
    }

void CEngineBrCtl::UpdateFepInlineTextL(const TDesC& aText, TInt aCursor)
    {
    HBufC* text = aText.AllocL();
    delete iInlineText;
    iInlineText = text;
    SendComposition(ESetComposition, *text, aCursor);
    }

void CEngineBrCtl::SetInlineEditingCursorVisibilityL(TBool)
    {
    }

void CEngineBrCtl::CancelFepInlineEdit()
    {
    if (!iInlineEditing)
        return;
    iInlineEditing = EFalse;
    delete iInlineText;
    iInlineText = NULL;
    Channel().Send(ECancelComposition, iView);
    iEditorStale = iUnsynchronized = ETrue;
    }

void CEngineBrCtl::DoCommitFepInlineEditL()
    {
    if (!iInlineEditing)
        return;
    iInlineEditing = EFalse;
    SendComposition(EConfirmComposition, iInlineText ? *iInlineText : KNullDesC(), 0);
    delete iInlineText;
    iInlineText = NULL;
    }

TInt CEngineBrCtl::DocumentLengthForFep() const
    {
    return State().iTextLength;
    }

TInt CEngineBrCtl::DocumentMaximumLengthForFep() const
    {
    return State().iMaximumLength;
    }

void CEngineBrCtl::SetCursorSelectionForFepL(const TCursorSelection& aSelection)
    {
    Channel().Send(ESetSelection, iView, aSelection.iAnchorPos, aSelection.iCursorPos);
    iEditorStale = iUnsynchronized = ETrue;
    }

void CEngineBrCtl::GetCursorSelectionForFep(TCursorSelection& aSelection) const
    {
    const TState& state = State();
    aSelection.SetSelection(state.iFocus, state.iAnchor);
    }

void CEngineBrCtl::GetEditorContentForFep(TDes& aContent, TInt aPosition, TInt aLength) const
    {
    const TState& state = State();
    aContent.Zero();
    TInt start = aPosition - state.iTextStart;
    if (start < 0 || start >= state.iTextCount)
        return;
    TInt length = Min(Min(aLength, aContent.MaxLength()), state.iTextCount - start);
    if (length > 0)
        aContent.Copy(state.iText + start, length);
    }

void CEngineBrCtl::GetFormatForFep(TCharFormat& aFormat, TInt) const
    {
    aFormat = TCharFormat();
    }

void CEngineBrCtl::GetScreenCoordinatesForFepL(TPoint& aBaseLine, TInt& aHeight, TInt& aAscent, TInt) const
    {
    const TState& state = State();
    aHeight = state.iCaretHeight;
    aAscent = aHeight * 4 / 5;
    aBaseLine = PositionRelativeToScreen() + TPoint(state.iCaretX, state.iCaretY + aAscent);
    }

MCoeFepAwareTextEditor_Extension1* CEngineBrCtl::Extension1(TBool& aSetToTrue)
    {
    aSetToTrue = ETrue;
    return this;
    }

void CEngineBrCtl::SetStateTransferingOwnershipL(CState* aState, TUid aTypeSafetyUid)
    {
    if (aState != iEditorState)
        delete iEditorState;
    iEditorState = aState;
    iEditorStateUid = aTypeSafetyUid;
    }

MCoeFepAwareTextEditor_Extension1::CState* CEngineBrCtl::State(TUid aTypeSafetyUid)
    {
    return aTypeSafetyUid == iEditorStateUid ? iEditorState : NULL;
    }

void CEngineBrCtl::SetCursorType(TBool& aSetToTrue, const TTextCursor&)
    {
    aSetToTrue = ETrue;
    }
