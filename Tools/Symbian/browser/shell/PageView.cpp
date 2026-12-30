#include "PageView.h"

#include "Localized.h"
#include "browser_ui.rsg"

#include <AknCommonDialogsDynMem.h>
#include <AknQueryDialog.h>
#include <MAknFileSelectionObserver.h>
#include <aknnotewrappers.h>
#include <avkon.hrh>
#include <badesca.h>
#include <eikenv.h>
#include <eikseced.h>
#include <f32file.h>

using namespace EngineProtocol;

namespace {

const TInt KPromptMaxLength = 4096;
const TInt KCredentialMaxLength = 256;
const TInt KMemories = AknCommonDialogsDynMem::EMemoryTypePhone | AknCommonDialogsDynMem::EMemoryTypeInternalMassStorage
    | AknCommonDialogsDynMem::EMemoryTypeMMCExternal;

void InformationL(const TDesC& aText)
{
    (new (ELeave) CAknInformationNote(EFalse))->ExecuteLD(aText);
}

class TNewFileObserver final : public MAknFileSelectionObserver {
public:
    explicit TNewFileObserver(RFs& aFs)
        : iFs(aFs)
    {
    }
    TBool OkToExitL(const TDesC& aDirectory, const TEntry& aEntry) override
    {
        TParse path;
        User::LeaveIfError(path.Set(aEntry.iName, &aDirectory, nullptr));
        return IsNewFileL(iFs, path.FullName());
    }
    static TBool IsNewFileL(RFs& aFs, const TDesC& aPath)
    {
        TEntry existing;
        const TInt error = aFs.Entry(aPath, existing);
        if (error == KErrNone) {
            InformationL(Localized(u"文件已存在，请选择其他文件名。", u"This file exists. Please choose another name."));
            return EFalse;
        }
        User::LeaveIfError(error == KErrNotFound ? KErrNone : error);
        return ETrue;
    }

private:
    RFs& iFs;
};

} // namespace

// Accepts an empty text, as HTTP permits empty names and passwords.
class CPageQueryDialog final : public CAknTextQueryDialog {
public:
    ENGINE_CHANNEL_DELETE
    CPageQueryDialog(TDes& aText, CPageQueryDialog*& aOpen, TBool aEmpty)
        : CAknTextQueryDialog(aText)
        , iOpen(aOpen)
        , iEmpty(aEmpty)
    {
        iOpen = this;
    }
    ~CPageQueryDialog() { iOpen = nullptr; }
    void CancelL() { TryExitL(EAknSoftkeyCancel); }

private:
    void UpdateLeftSoftKeyL() override
    {
        if (iEmpty)
            MakeLeftSoftkeyVisible(ETrue);
        else
            CAknTextQueryDialog::UpdateLeftSoftKeyL();
    }
    CPageQueryDialog*& iOpen;
    TBool iEmpty;
};

CPageView* CPageView::NewL(MPageViewObserver& aObserver)
{
    CPageView* self = new (ELeave) CPageView(aObserver);
    CleanupStack::PushL(self);
    self->ConstructL();
    CleanupStack::Pop(self);
    return self;
}

void CPageView::ConstructL()
{
    iClient = CEngineClient::OpenL();
    iPage = CPageWindow::NewL(*this, iCoeEnv->RootWin(), TRect(0, 0, 1, 1));
    // The page's window is also this control's, which draws nothing.
    SetContainerWindowL(*iPage);
    iInput = CPageInput::NewL(*this, *iClient);
    iView = iClient->AddViewL(*this);
    iInput->SetView(iView);
    iContextMenu = new (ELeave) CContextMenu(*this);
    iImage = new (ELeave) CPageImage(*iClient);
    CreateView();
    ActivateL();
}

CPageView::~CPageView()
{
    if (iDestroyed)
        *iDestroyed = ETrue;
    if (iClient && iView) {
        Channel().Send(EDestroyView, iView);
        iClient->RemoveView(iView);
    }
    delete iContextMenu;
    delete iImage;
    delete iInput;
    delete iPage;
    if (iClient)
        iClient->Close();
    User::Free(iUrl);
}

void CPageView::CreateView()
{
    const TRect rect(iPage->PositionRelativeToScreen(), iPage->Size());
    Channel().Send(ECreateView, iView, rect.iTl.iX, rect.iTl.iY, rect.iBr.iX, rect.iBr.iY);
    if (!iImagesEnabled)
        Send(ESetImages, EFalse);
    if (iDesktopSite)
        Send(ESetDesktopSite, ETrue);
    if (IsFocused())
        Send(EFocus, ETrue);
    SetForeground(iForeground);
}

void CPageView::SetForeground(TBool aForeground)
{
    iForeground = aForeground;
    if (!aForeground)
        Send(ELeaveFullscreen);
    iPage->MakeVisible(aForeground);
    Send(EVisible, aForeground);
}

void CPageView::SetPageRect(const TRect& aRect)
{
    if (aRect == TRect(iPage->Position(), iPage->Size()))
        return;
    iPage->SetRect(aRect);
    SetSize(aRect.Size());
    const TRect rect(iPage->PositionRelativeToScreen(), aRect.Size());
    Channel().Send(ESetRect, iView, rect.iTl.iX, rect.iTl.iY, rect.iBr.iX, rect.iBr.iY);
    iInput->HandleResize();
}

void CPageView::Send(TCommand aCommand, TInt aArgument)
{
    Channel().Send(aCommand, iView, aArgument);
}

void CPageView::LoadL(const TDesC& aUrl)
{
    Channel().SendText(iView, aUrl);
    Send(ELoadUrl);
}

void CPageView::FindTextL(const TDesC& aText)
{
    Channel().SendText(iView, aText);
    Send(EFindText, ETrue);
}

void CPageView::SetImagesEnabled(TBool aEnabled)
{
    iImagesEnabled = aEnabled;
    Send(ESetImages, aEnabled);
}

void CPageView::SetDesktopSite(TBool aEnabled)
{
    iDesktopSite = aEnabled;
    Send(ESetDesktopSite, aEnabled);
}

TBool CPageView::CanGoBack() const
{
    return iClient->State().iCanGoBack & (1 << (iView & 31));
}

TBool CPageView::CanGoForward() const
{
    return iClient->State().iCanGoForward & (1 << (iView & 31));
}

TBool CPageView::CanEdit(TInt aCommand) const
{
    return iClient->State().iView == iView && iClient->State().iEditCommands & (1 << aCommand);
}

// The engine

void CPageView::EngineRestarted()
{
    iInput->Reset();
    iContextMenu->Hide();
    iPage->Clear();
    TRAP_IGNORE(iObserver.PageFullscreenChangedL(EFalse, EFalse));
    CreateView();
    iObserver.PageProgressChanged(EFalse, 100);
    iObserver.PageDownloadChanged(EFalse, 0, -1);
    if (iUrl)
        TRAP_IGNORE(LoadL(*iUrl));
}

void CPageView::EngineFailed()
{
    iInput->Reset();
    iContextMenu->Hide();
    iPage->Clear();
    TRAP_IGNORE(iObserver.PageFullscreenChangedL(EFalse, EFalse));
    iObserver.PageProgressChanged(EFalse, 100);
    iObserver.PageDownloadChanged(EFalse, 0, -1);
    TRAP_IGNORE(iObserver.PageEngineFailedL());
}

void CPageView::HandleEngineEventL(const TMessage& aMessage, const CEngineTexts& aTexts)
{
    if (iInput->HandleEngineEventL(aMessage))
        return;
    const TInt32* args = aMessage.iArgs;
    switch (aMessage.iType) {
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
    case ETitle:
        iObserver.PageTitleChangedL(aTexts.At(0));
        break;
    case EUrl: {
        HBufC* url = aTexts.At(0).AllocL();
        User::Free(iUrl);
        iUrl = url;
        iObserver.PageUrlChangedL(*url);
        break;
    }
    case EProgress:
        iObserver.PageProgressChanged(args[0], args[1]);
        break;
    case EFindResult:
        iObserver.PageFoundTextL(args[0]);
        break;
    case EFullscreen:
        iObserver.PageFullscreenChangedL(args[0], args[1]);
        break;
    case EDialog:
        RunDialogL(args[0], args[1], args[2], aTexts);
        break;
    case EDialogCancelled:
        if (args[0] == iDialog) {
            iDialogCancelled = ETrue;
            if (iQuery)
                iQuery->CancelL();
        }
        break;
    case EContextMenu:
        if (args[0] == ELinkMenu)
            iImage->SetL(iView, aTexts.At(1));
        iContextMenu->ShowL(iPage->PositionRelativeToScreen() + TPoint(args[1], args[2]), args[0], args[3], aTexts);
        break;
    case EDownloadStarted:
        iObserver.PageDownloadChanged(ETrue, 0, -1);
        break;
    case EDownloadProgress:
        iObserver.PageDownloadChanged(ETrue, args[1], args[2]);
        break;
    case EDownloadFinished:
        iObserver.PageDownloadChanged(EFalse, 0, -1);
        ShowDownloadResultL(args[1], args[2], aTexts.At(0), aTexts.At(1));
        break;
    }
}

void CPageView::ContextMenuCommandL(TInt aCommand)
{
    switch (aCommand) {
    case MContextMenuObserver::EViewImage:
        iImage->ViewL();
        break;
    case MContextMenuObserver::ESaveImage:
        SaveImageL();
        break;
    case MContextMenuObserver::ECopyLink:
        Channel().Send(ELinkCommand, iView, EngineProtocol::ECopyLink);
        break;
    case MContextMenuObserver::EAddBookmark:
        iObserver.PageAddBookmarkL();
        break;
    case MContextMenuObserver::ESelectText:
        Channel().Send(EngineProtocol::ESelectText, iView);
        break;
    default:
        Channel().Send(EEditCommand, iView, aCommand - EFieldCommand);
        break;
    }
}

void CPageView::SaveImageL()
{
    CDesCArrayFlat* path = new (ELeave) CDesCArrayFlat(1);
    CleanupStack::PushL(path);
    if (ChooseDestinationL(iImage->FileName(), *path)) {
        iImage->SaveL((*path)[0]);
        ShowDownloadResultL(0, KErrNone, (*path)[0], KNullDesC);
    }
    CleanupStack::PopAndDestroy(path);
}

// Dialogs

void CPageView::RunDialogL(TInt aDialog, TInt aKind, TInt aArgument, const CEngineTexts& aTexts)
{
    // The program can end while the dialog is open.
    TBool destroyed = EFalse;
    TBool* const outer = iDestroyed;
    iDestroyed = &destroyed;
    iDialog = aDialog;
    iDialogCancelled = EFalse;
    CDesCArrayFlat* reply = new (ELeave) CDesCArrayFlat(2);
    CleanupStack::PushL(reply);
    TInt result = 0;
    TRAPD(error, result = ShowDialogL(aKind, aArgument, aTexts, *reply));
    if (!destroyed) {
        iDestroyed = outer;
        iDialog = 0;
        if (error || iDialogCancelled)
            result = 0;
        for (TInt i = 0; result > 0 && i < reply->Count(); ++i)
            Channel().SendText(iView, reply->MdcaPoint(i));
        Channel().Send(EDialogReply, iView, aDialog, result);
        TRAP_IGNORE(iObserver.PageDialogClosedL());
    } else if (outer)
        *outer = ETrue;
    CleanupStack::PopAndDestroy(reply);
}

TInt CPageView::ShowDialogL(TInt aKind, TInt aArgument, const CEngineTexts& aTexts, CDesCArray& aReply)
{
    switch (aKind) {
    case EAlert:
        CEikonEnv::InfoWinL(aTexts.At(0), KNullDesC);
        return ETrue;
    case EConfirm:
        return CEikonEnv::QueryWinL(aTexts.At(0), KNullDesC);
    case EPrompt: {
        // Not a part of the page's text.
        if (aTexts.At(1).Length() > KPromptMaxLength)
            return EFalse;
        HBufC* buffer = HBufC::NewLC(KPromptMaxLength);
        TPtr value = buffer->Des();
        value.Copy(aTexts.At(1));
        const TBool accepted = QueryTextL(value, R_BROWSER_PROMPT, aTexts.At(0), ETrue);
        if (accepted)
            aReply.AppendL(value);
        CleanupStack::PopAndDestroy(buffer);
        return accepted;
    }
    case ESelect: {
        CDesCArrayFlat* items = new (ELeave) CDesCArrayFlat(8);
        CleanupStack::PushL(items);
        for (TInt i = 0; i < aTexts.Count(); ++i) {
            // A tab would start another column.
            HBufC* item = aTexts.At(i).AllocLC();
            TPtr text = item->Des();
            for (TInt j = 0; j < text.Length(); ++j) {
                if (text[j] == '\t' || text[j] == '\n')
                    text[j] = ' ';
            }
            items->AppendL(text);
            CleanupStack::PopAndDestroy(item);
        }
        // The engine takes the index plus one, so that zero is no choice.
        const TInt index = iObserver.PageSelectL(*items, aArgument);
        CleanupStack::PopAndDestroy(items);
        return index + 1;
    }
    case EAuthentication:
        return AuthenticateL(aArgument, aTexts.At(0), aReply);
    case EChooseFile:
        return ChooseFileL(aReply);
    case EDownloadDestination:
        return ChooseDestinationL(aTexts.At(1), aReply);
    }
    return 0;
}

TBool CPageView::QueryTextL(TDes& aText, TInt aResource, const TDesC& aPrompt, TBool aEmpty)
{
    CPageQueryDialog* dialog = new (ELeave) CPageQueryDialog(aText, iQuery, aEmpty);
    dialog->SetMaxLength(aText.MaxLength());
    dialog->SetPredictiveTextInputPermitted(aResource == R_BROWSER_PROMPT);
    // The softkey's command, a negative number.
    return dialog->ExecuteLD(aResource, aPrompt) != 0;
}

TBool CPageView::AuthenticateL(TInt aAttempt, const TDesC& aOrigin, CDesCArray& aReply)
{
    TBuf<640> prompt;
    prompt.Format(Localized(u"HTTP 登录（%d/3）\n", u"Sign in (%d of 3)\n"), aAttempt);
    prompt.Append(aOrigin.Left(512));
    const TInt heading = prompt.Length();
    TBuf<KCredentialMaxLength> name;
    prompt.Append(Localized(u"\n用户名", u"\nUser name"));
    if (!QueryTextL(name, R_BROWSER_PROMPT, prompt, ETrue) || iDialogCancelled)
        return EFalse;
    TBuf<CEikSecretEditor::EMaxSecEdSecArrayLength> password;
    prompt.SetLength(heading);
    prompt.Append(Localized(u"\n密码", u"\nPassword"));
    const TBool accepted = QueryTextL(password, R_BROWSER_AUTH_PASSWORD, prompt, ETrue);
    if (accepted) {
        aReply.AppendL(name);
        aReply.AppendL(password);
    }
    password.FillZ(password.MaxLength());
    return accepted;
}

TBool CPageView::ChooseFileL(CDesCArray& aReply)
{
    TFileName path;
    if (!AknCommonDialogsDynMem::RunSelectDlgLD(KMemories, path, 0))
        return EFalse;
    aReply.AppendL(path);
    return ETrue;
}

TBool CPageView::ChooseDestinationL(const TDesC& aName, CDesCArray& aReply)
{
    RFs& fs = iCoeEnv->FsSession();
    TNewFileObserver observer(fs);
    TFileName path(aName.Left(KMaxFileName));
    // The observer can receive a name without the extension that the dialog
    // keeps, so the path is checked again.
    do {
        if (!AknCommonDialogsDynMem::RunSaveDlgLD(KMemories, path, 0, 0, &observer))
            return EFalse;
    } while (!TNewFileObserver::IsNewFileL(fs, path));
    aReply.AppendL(path);
    return ETrue;
}

void CPageView::ShowDownloadResultL(TInt aFailure, TInt aError, const TDesC& aPath, const TDesC& aDescription)
{
    // WebKitSymbian::DownloadFailure
    enum { ENone, ECancelled };
    TBuf<400> message;
    if (aFailure == ENone) {
        message.Copy(Localized(u"已保存：", u"Saved: "));
        message.Append(aPath);
    } else if (aFailure == ECancelled)
        message.Copy(Localized(u"已取消下载。", u"Download cancelled."));
    else {
        message.Copy(Localized(u"下载失败：", u"Download failed: "));
        message.Append(aDescription.Left(300));
        if (aError)
            message.AppendFormat(_L(" (%d)"), aError);
    }
    InformationL(message);
}

// CCoeControl

void CPageView::HandlePagePointer(const TPointerEvent& aEvent)
{
    if (aEvent.iType == TPointerEvent::EButton1Down)
        TRAP_IGNORE(iObserver.PageTouchedL());
    iInput->HandlePointer(aEvent, aEvent.iPosition);
}

void CPageView::FocusChanged(TDrawNow)
{
    if (iView)
        Send(EFocus, IsFocused());
}

TKeyResponse CPageView::OfferKeyEventL(const TKeyEvent& aKeyEvent, TEventCode aType)
{
    // Also above the address bar on the stack while that has the focus.
    return IsFocused() ? iInput->OfferKey(aKeyEvent, aType) : EKeyWasNotConsumed;
}

TCoeInputCapabilities CPageView::InputCapabilities() const
{
    return iInput->Capabilities();
}

void CPageView::HandleResourceChange(TInt aType)
{
    CCoeControl::HandleResourceChange(aType);
    iInput->HandleResourceChange(aType);
}

TTypeUid::Ptr CPageView::MopSupplyObject(TTypeUid aId)
{
    TTypeUid::Ptr object = iInput ? iInput->MopSupplyObject(aId) : TTypeUid::Null();
    return object.Pointer() ? object : CCoeControl::MopSupplyObject(aId);
}
