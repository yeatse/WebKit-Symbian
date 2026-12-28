#include "EngineDownloads.h"

#include "EngineBrCtl.h"
#include "EngineChannel.h"

#include <brctldownloadobserver.h>
#include <brctlspecialloadobserver.h>
#include <cdownloadmgruidownloadslist.h>
#include <cdownloadmgruilibregistry.h>
#include <cdownloadmgruiuserinteractions.h>
#include <es_sock.h>
#include <httperr.h>

// The browser hears of a download once this much is there, to play it while
// it loads.
const TInt KMinimumPlayable = 5 * 1024;

static TInt IntAttribute(RHttpDownload& aDownload, TUint aAttribute)
    {
    TInt32 value = 0;
    aDownload.GetIntAttribute(aAttribute, value);
    return value;
    }

static HBufC* TextAttributeLC(RHttpDownload& aDownload, TUint aAttribute, TInt aLength)
    {
    HBufC* text = HBufC::NewLC(aLength);
    TPtr value(text->Des());
    aDownload.GetStringAttribute(aAttribute, value);
    return text;
    }

static CEngineDownloads* gDownloads;

CEngineDownloads* CEngineDownloads::OpenL(CEngineClient& aClient)
    {
    if (!gDownloads)
        {
        gDownloads = new (ELeave) CEngineDownloads(aClient);
        aClient.SetFilter(gDownloads);
        }
    ++gDownloads->iUsers;
    return gDownloads;
    }

void CEngineDownloads::Close()
    {
    if (--iUsers)
        return;
    iClient.SetFilter(NULL);
    gDownloads = NULL;
    delete this;
    }

CEngineDownloads::CEngineDownloads(CEngineClient& aClient)
    : iClient(aClient), iTransfers(4), iNames(4)
    {
    }

CEngineDownloads::~CEngineDownloads()
    {
    delete iUi;
    if (iConnected)
        iManager.Close();
    iControls.Close();
    iTransfers.Close();
    for (TInt i = 0; i < iNames.Count(); ++i)
        delete iNames[i].iName;
    iNames.Close();
    }

void CEngineDownloads::RemoveControl(CEngineBrCtl& aControl)
    {
    TInt index = iControls.Find(&aControl);
    if (index >= 0)
        iControls.Remove(index);
    }

void CEngineDownloads::ConnectL()
    {
    if (iReady)
        return;
    CEngineBrCtl* control = Control();
    User::LeaveIfNull(control);
    const TUint capabilities = control->Capabilities();
    const TBool embedded = (capabilities & TBrCtlDefs::ECapabilityUseDlMgr) == 0;
    iLaunch = (capabilities & TBrCtlDefs::ECapabilityLaunchViewer) != 0;
    if (!iConnected)
        {
        const TUid application = RProcess().Type()[2];
        TRAPD(error, iManager.ConnectL(application, *this, !embedded));
        if (error == KErrAlreadyExists && !embedded)
            iManager.ConnectL(application, *this, EFalse);
        else
            User::LeaveIfError(error);
        iConnected = ETrue;
        iManager.SetNextUriObserver(this);
        }
    if (embedded)
        User::LeaveIfError(iManager.SetIntAttribute(EDlMgrExitAction, EExitPause));
    // A download brings the page's cookies along.
    iManager.SetBoolAttribute(EDlMgrEnableCookies, EFalse);
    iManager.SetBoolAttribute(EDlMgrAutoConnect, EFalse);
    TInt action = EDoNothing;
    if (iLaunch)
        action = control->BrowserSettingL(TBrCtlDefs::ESettingsAutoOpenDownloads) ? EMove + EPdLaunch : EMove;
    iManager.SetDefaultIntAttribute(EDlAttrAction, action);
    if (!iUi)
        iUi = CDownloadMgrUiLibRegistry::NewL(iManager);
    iUi->RegisterDownloadsListL();
    CDownloadMgrUiUserInteractions& interactions = iUi->RegisterUserInteractionsL();
    TRAP_IGNORE(interactions.SetBoolAttributeL(CDownloadMgrUiUserInteractions::EAttrSuppressDownloadConfirmation,
        !(capabilities & TBrCtlDefs::ECapabilityConfirmDownloads)));
    iReady = ETrue;
    const CDownloadArray& downloads = iManager.CurrentDownloads();
    for (TInt i = 0; i < downloads.Count(); ++i)
        TRAP_IGNORE(ReportL(*downloads.At(i), EReportResumed));
    }

// The manager requests the rest of a paused download itself, with the system's
// TLS, and that of the ROM no longer reaches today's servers.
static TBool CanRequestAgain(const TDesC8& aUrl)
    {
    _LIT8(KSecure, "https:");
    if (aUrl.Left(KSecure().Length()).CompareF(KSecure) != 0)
        return ETrue;
    _LIT(KNewerTls, "c:\\sys\\bin\\ssl.dll");
    TEntry entry;
    return CCoeEnv::Static()->FsSession().Entry(KNewerTls, entry) == KErrNone;
    }

void CEngineDownloads::StartL(TInt aIdentifier, const CEngineTexts& aTexts, TBool aResumable)
    {
    ConnectL();
    if (aTexts.At(3).Length())
        iManager.SetStringAttribute(EDlMgrConnectionName, aTexts.At(3));
    HBufC8* url = HBufC8::NewLC(aTexts.At(0).Length());
    url->Des().Copy(aTexts.At(0));
    HBufC8* headers = HBufC8::NewLC(aTexts.At(1).Length());
    headers->Des().Copy(aTexts.At(1));
    RHttpDownload& download = iManager.CreateDownloadL(*url);
    // What CreateClientSideDownloadL() does with a transaction.
    TInt error = download.SetBoolAttribute(EDlAttrContinue, ETrue);
    if (!error)
        error = download.SetStringAttribute(EDlAttrResponseHeader, *headers);
    // The manager does not pause what it cannot request again.
    if (!error)
        error = download.SetIntAttribute(EDlAttrMethod, aResumable && CanRequestAgain(*url) ? EMethodGET : EMethodPOST);
    CleanupStack::PopAndDestroy(2, url);
    TTransfer transfer;
    transfer.iIdentifier = aIdentifier;
    transfer.iDownload = &download;
    if (!error)
        error = iTransfers.Append(transfer);
    TDownloadName name;
    name.iDownload = &download;
    name.iName = aTexts.At(2).Alloc();
    if (!name.iName || iNames.Append(name) != KErrNone)
        delete name.iName;
    if (!error)
        error = download.Start();
    if (error)
        {
        ForgetName(download);
        StopTransfer(download);
        download.Delete();
        User::Leave(error);
        }
    }

TBool CEngineDownloads::HandleEngineEventL(CEngineChannel& aChannel, const EngineProtocol::TMessage& aMessage,
    const CEngineTexts& aTexts, const TUint8* aBuffer)
    {
    iChannel = &aChannel;
    const TInt32* args = aMessage.iArgs;
    const TInt index = FindTransfer(args[0]);
    switch (aMessage.iType)
        {
    case EngineProtocol::EDownload:
        {
        TRAPD(error, StartL(args[0], aTexts, args[1]));
        if (error)
            {
            aChannel.Send(EngineProtocol::EDownloadStop, 0, args[0]);
            User::Leave(error);
            }
        return ETrue;
        }
    case EngineProtocol::EDownloadData:
        if (index >= 0)
            {
            RHttpDownload& download = *iTransfers[index].iDownload;
            const TInt error = download.SetStringAttribute(EDlAttrContinueBody, TPtrC8(aBuffer, args[1]));
            if (error)
                {
                StopTransfer(download);
                download.SetIntAttribute(EDlAttrFailed, error);
                }
            }
        aChannel.Send(EngineProtocol::EDownloadTaken, 0);
        return ETrue;
    case EngineProtocol::EDownloadEnd:
        if (index >= 0)
            {
            RHttpDownload& download = *iTransfers[index].iDownload;
            iTransfers.Remove(index);
            TInt error = args[1];
            // The error that makes the manager keep a part to continue later.
            TBool pausable = EFalse;
            if (error == KErrDisconnected && !download.GetBoolAttribute(EDlAttrPausable, pausable) && pausable)
                error = KErrHttpPartialResponseReceived;
            if (error)
                download.SetIntAttribute(EDlAttrFailed, error);
            else
                download.SetIntAttribute(EDlAttrSucceeded, 0);
            }
        return ETrue;
    default:
        return EFalse;
        }
    }

void CEngineDownloads::EngineDied()
    {
    while (iTransfers.Count())
        {
        RHttpDownload& download = *iTransfers[0].iDownload;
        iTransfers.Remove(0);
        download.SetIntAttribute(EDlAttrFailed, KErrDied);
        }
    }

TInt CEngineDownloads::FindTransfer(TInt aIdentifier) const
    {
    for (TInt i = 0; i < iTransfers.Count(); ++i)
        {
        if (iTransfers[i].iIdentifier == aIdentifier)
            return i;
        }
    return KErrNotFound;
    }

void CEngineDownloads::StopTransfer(RHttpDownload& aDownload)
    {
    for (TInt i = 0; i < iTransfers.Count(); ++i)
        {
        if (iTransfers[i].iDownload == &aDownload)
            {
            iChannel->Send(EngineProtocol::EDownloadStop, 0, iTransfers[i].iIdentifier);
            iTransfers.Remove(i);
            return;
            }
        }
    }

void CEngineDownloads::ForgetName(RHttpDownload& aDownload)
    {
    for (TInt i = iNames.Count() - 1; i >= 0; --i)
        {
        if (iNames[i].iDownload == &aDownload)
            {
            delete iNames[i].iName;
            iNames.Remove(i);
            }
        }
    }

// Before the manager moves a completed file. It takes the name in its list
// from the moved file.
void CEngineDownloads::NameFile(RHttpDownload& aDownload)
    {
    for (TInt i = 0; i < iNames.Count(); ++i)
        {
        if (iNames[i].iDownload != &aDownload)
            continue;
        const TDesC& name = *iNames[i].iName;
        TFileName path;
        if (aDownload.GetStringAttribute(EDlAttrDestFilename, path) == KErrNone)
            {
            const TInt directory = path.LocateReverse(KPathDelimiter) + 1;
            if (directory > 0 && directory + name.Length() <= path.MaxLength())
                {
                path.SetLength(directory);
                path.Append(name);
                aDownload.SetStringAttribute(EDlAttrDestFilename, path);
                }
            }
        break;
        }
    ForgetName(aDownload);
    }

void CEngineDownloads::ShowL()
    {
    ConnectL();
    CDownloadMgrUiDownloadsList& list = iUi->DownloadsList();
    if (!list.IsVisible())
        list.DisplayDownloadsListL();
    }

void CEngineDownloads::HandleCommandL(TUint aDownload, TBrCtlDefs::TBrCtlDownloadCmd aCommand)
    {
    ConnectL();
    const CDownloadArray& downloads = iManager.CurrentDownloads();
    for (TInt i = 0; i < downloads.Count(); ++i)
        {
        RHttpDownload& download = *downloads.At(i);
        if (TUint(IntAttribute(download, EDlAttrId)) != aDownload)
            continue;
        switch (aCommand)
            {
        case TBrCtlDefs::EDownloadCmdPause:
            download.Pause();
            break;
        case TBrCtlDefs::EDownloadCmdResume:
            download.Start();
            break;
        case TBrCtlDefs::EDownloadCmdCancel:
            download.Delete();
            break;
        case TBrCtlDefs::EDownloadCmdMarkAsProgressive:
            download.SetBoolAttribute(EDlAttrProgressive, ETrue);
            break;
        case TBrCtlDefs::EDownloadCmdMarkAsNotProgressive:
            download.SetBoolAttribute(EDlAttrProgressive, EFalse);
            break;
        default:
            break;
            }
        return;
        }
    }

void CEngineDownloads::PrepareToExit(TUint aApplication, TUint aView, TUint aMessage)
    {
    if (iReady)
        iUi->UserInteractions().PrepareToExit(aApplication, aView, aMessage);
    }

TBool CEngineDownloads::OkToExit()
    {
    if (!iReady)
        return ETrue;
    TBool ok = EFalse;
    TRAP_IGNORE(ok = iUi->UserInteractions().OkToExitL());
    return ok;
    }

TInt CEngineDownloads::Count()
    {
    if (!iReady)
        return 0;
    TInt32 absent = 0;
    iManager.GetIntAttribute(EDlMgrNoMediaDls, absent);
    return iUi->DownloadCount() - absent;
    }

// Events

TInt CEngineDownloads::ReportL(RHttpDownload& aDownload, TReport aReport)
    {
    CEngineBrCtl* control = Control();
    MBrCtlDownloadObserver* observer = control ? control->Observers().iDownload : NULL;
    if (!observer)
        return EFalse;
    HBufC* file = TextAttributeLC(aDownload, EDlAttrDestFilename, KMaxPath);
    HBufC* type = TextAttributeLC(aDownload, EDlAttrContentType, KMaxContentTypeLength);
    HBufC* url = TextAttributeLC(aDownload, EDlAttrCurrentUrl, KMaxUrlLength);
    const TInt identifier = IntAttribute(aDownload, EDlAttrId);
    TBool progressive = EFalse;
    if (aReport == EReportNew)
        progressive = observer->NewDownloadL(identifier, *file, *type, *url);
    else
        observer->ResumeDownloadL(identifier, IntAttribute(aDownload, EDlAttrLength), *file, *type, *url);
    CleanupStack::PopAndDestroy(3, file);
    return progressive;
    }

void CEngineDownloads::ReportEventL(RHttpDownload& aDownload, TInt aEvent, TInt aValue)
    {
    CEngineBrCtl* control = Control();
    if (control && control->Observers().iDownload)
        control->Observers().iDownload->HandleDownloadEventL(IntAttribute(aDownload, EDlAttrId),
            static_cast<TBrCtlDownloadEvent>(aEvent), aValue);
    }

void CEngineDownloads::ReportStartL(RHttpDownload& aDownload)
    {
    // Marks a download that the browser knows.
    if (IntAttribute(aDownload, EDlAttrUserData))
        return;
    aDownload.SetIntAttribute(EDlAttrUserData, 1);
    const TBool progressive = ReportL(aDownload, EReportNew);
    TBool already = EFalse;
    aDownload.GetBoolAttribute(EDlAttrProgressive, already);
    if (!already)
        aDownload.SetBoolAttribute(EDlAttrProgressive, progressive);
    ReportEventL(aDownload, EDownloadEventStarted, IntAttribute(aDownload, EDlAttrLength));
    }

void CEngineDownloads::UpdateActive(TInt aGone)
    {
    iManager.SetIntAttribute(EDlMgrHasActiveDownloads, Count() - aGone > 0);
    }

void CEngineDownloads::HandleDMgrEventL(RHttpDownload& aDownload, THttpDownloadEvent aEvent)
    {
    // The manager wants no more of the engine's data.
    switch (aEvent.iDownloadState)
        {
    case EHttpDlPaused:
    case EHttpDlFailed:
    case EHttpDlDeleting:
    case EHttpDlDeleted:
    case EHttpDlCancelTransaction:
        StopTransfer(aDownload);
        break;
    case EHttpDlCompleted:
        NameFile(aDownload);
        break;
    default:
        break;
        }
    if (aEvent.iDownloadState == EHttpDlDeleted)
        ForgetName(aDownload);
    if (!iReady)
        return;
    const TInt length = IntAttribute(aDownload, EDlAttrLength);
    switch (aEvent.iDownloadState)
        {
    case EHttpDlCompleted:
        ReportStartL(aDownload);
        ReportEventL(aDownload, EDownloadEventCompleted, length);
        CompletedL(aDownload);
        break;
    case EHttpDlFailed:
        ReportEventL(aDownload, EDownloadEventError, 0);
        UpdateActive();
        break;
    case EHttpDlDeleting:
        ReportEventL(aDownload, EDownloadEventCanceled, length);
        UpdateActive(1);
        break;
    case EHttpDlPausable:
        ReportEventL(aDownload, EDownloadEventPausable, ETrue);
        break;
    case EHttpDlNonPausable:
        ReportEventL(aDownload, EDownloadEventPausable, EFalse);
        break;
    case EHttpDlPaused:
        ReportEventL(aDownload, EDownloadEventPaused, length);
        break;
    case EHttpDlInprogress:
        if (aEvent.iProgressState == EHttpProgConnectionNeeded)
            JoinConnectionL(aDownload);
        else if (aEvent.iProgressState == EHttpProgResponseHeaderReceived)
            {
            const TInt KPartialContent = 206;
            if (IntAttribute(aDownload, EDlAttrStatusCode) == KPartialContent)
                ReportEventL(aDownload, EDownloadEventResumed, length);
            UpdateActive();
            }
        else if (aEvent.iProgressState == EHttpProgResponseBodyReceived)
            {
            const TInt received = IntAttribute(aDownload, EDlAttrDownloadedSize);
            if (IntAttribute(aDownload, EDlAttrUserData))
                ReportEventL(aDownload, EDownloadEventProgress, received);
            else if (received > KMinimumPlayable)
                ReportStartL(aDownload);
            }
        break;
    default:
        break;
        }
    }

TBool CEngineDownloads::HandledByBrowserL(RHttpDownload& aDownload)
    {
    CEngineBrCtl* control = Control();
    MBrCtlSpecialLoadObserver* observer = control ? control->Observers().iSpecialLoad : NULL;
    if (!observer)
        return EFalse;
    static const TUint KTypes[] = { EParamRequestUrl, EParamReceivedContentType, EParamLocalFileName };
    static const TUint KAttributes[] = { EDlAttrCurrentUrl, EDlAttrContentType, EDlAttrDestFilename };
    static const TInt KLengths[] = { KMaxUrlLength, KMaxContentTypeLength, KMaxPath };
    // The observer keeps neither array.
    RArray<TUint>* types = new (ELeave) RArray<TUint>(8);
    CleanupStack::PushL(types);
    CleanupClosePushL(*types);
    CDesCArrayFlat* values = new (ELeave) CDesCArrayFlat(8);
    CleanupStack::PushL(values);
    for (TInt i = 0; i < 3; ++i)
        {
        HBufC* text = TextAttributeLC(aDownload, KAttributes[i], KLengths[i]);
        types->AppendL(KTypes[i]);
        values->AppendL(*text);
        CleanupStack::PopAndDestroy(text);
        }
    TBuf<16> number;
    number.Num(IntAttribute(aDownload, EDlAttrLength));
    types->AppendL(EParamTotalContentLength);
    values->AppendL(number);
    number.Num(IntAttribute(aDownload, EDlAttrId));
    types->AppendL(EParamTransactionId);
    values->AppendL(number);
    const TBool handled = observer->HandleDownloadL(types, values);
    CleanupStack::PopAndDestroy(3, types);
    return handled;
    }

void CEngineDownloads::CompletedL(RHttpDownload& aDownload)
    {
    if (!iLaunch && !HandledByBrowserL(aDownload))
        iUi->UserInteractions().HandleDownloadL(aDownload);
    UpdateActive();
    }

// For a download of an earlier session: the browser connects, or asks.
void CEngineDownloads::JoinConnectionL(RHttpDownload& aDownload)
    {
    TBool connected = EFalse;
    if (iManager.GetBoolAttribute(EDlMgrConnected, connected) != KErrNone || connected)
        return;
    CEngineBrCtl* control = Control();
    MBrCtlSpecialLoadObserver* observer = control ? control->Observers().iSpecialLoad : NULL;
    TInt connection = 0;
    TInt sockets = 0;
    TBool isNew = EFalse;
    TApBearerType bearer = EApBearerTypeAllBearers;
    TInt error = KErrNotFound;
    if (observer)
        TRAP(error, observer->NetworkConnectionNeededL(&connection, &sockets, &isNew, &bearer));
    if (error || !connection)
        {
        aDownload.Pause();
        return;
        }
    TName name;
    reinterpret_cast<RConnection*>(connection)->Name(name);
    iManager.SetStringAttribute(EDlMgrConnectionName, name);
    }

void CEngineDownloads::NextUriL(RHttpDownload&, const TDesC8& aUri)
    {
    CEngineBrCtl* control = Control();
    if (!control)
        return;
    HBufC* url = HBufC::NewLC(aUri.Length());
    url->Des().Copy(aUri);
    control->LoadUrlL(*url, 0, TBrCtlDefs::ECacheModeNormal);
    CleanupStack::PopAndDestroy(url);
    }
