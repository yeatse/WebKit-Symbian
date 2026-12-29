#include "NetworkConnection.h"

#include "BrowserLog.h"

#include <WebKitSymbian.h>
#include <es_sock_partner.h>
#include <nifvar.h>

using WebKitSymbian::WebView;

namespace {

// The first attempt after a while may come before WLAN has found its networks.
const TInt KMaximumFailures = 3;
const TInt KPauseBeforeRetry = 2 * 1000 * 1000;

TBool IsWorthRetrying(TInt aError)
{
    return aError != KErrCancel && aError != KErrPermissionDenied && aError != KErrNoMemory;
}

} // namespace

CNetworkConnection* CNetworkConnection::NewL()
{
    CNetworkConnection* self = new (ELeave) CNetworkConnection;
    CleanupStack::PushL(self);
    User::LeaveIfError(self->iTimer.CreateLocal());
    CleanupStack::Pop(self);
    WebView::setNetworkConnectionStarter(Start, self);
    return self;
}

CNetworkConnection::CNetworkConnection()
    : CActive(EPriorityStandard)
{
    CActiveScheduler::Add(this);
}

CNetworkConnection::~CNetworkConnection()
{
    Cancel();
    Close();
    iTimer.Close();
}

TInt CNetworkConnection::Open()
{
    if (TInt error = iSocketServ.Connect())
        return error;
    TInt error = iConnection.Open(iSocketServ);
    if (error)
        iSocketServ.Close();
    return error;
}

void CNetworkConnection::Close()
{
    iStage = EClosed;
    iName.Zero();
    if (!iSocketServ.Handle())
        return;
    iConnection.Close();
    iSocketServ.Close();
}

void CNetworkConnection::Start(TAny* aSelf)
{
    CNetworkConnection* self = static_cast<CNetworkConnection*>(aSelf);
    if (self->iStage != EClosed)
        return;
    self->iFailures = 0;
    self->StartOnce();
}

void CNetworkConnection::StartOnce()
{
    if (TInt error = Open()) {
        DidStart(error);
        return;
    }
    BrowserLog("network: starting the connection");
    iStage = EStarting;
    // The default preferences: the default destination, or a prompt.
    iConnection.Start(iStatus);
    SetActive();
}

void CNetworkConnection::DidStart(TInt aError)
{
    if (!aError)
        TRAP(aError, UseConnectionL());
    if (!aError) {
        iStage = EOpen;
        Watch();
        return;
    }
    BrowserLog("network: no connection (%d)", aError);
    Close();
    if (++iFailures == KMaximumFailures || !IsWorthRetrying(aError)) {
        WebView::networkConnectionDidFail();
        return;
    }
    iStage = EPausing;
    iTimer.After(iStatus, KPauseBeforeRetry);
    SetActive();
}

void CNetworkConnection::Watch()
{
    iConnection.ProgressNotification(iProgress, iStatus);
    SetActive();
}

void CNetworkConnection::RunL()
{
    switch (iStage) {
    case EClosed:
        break;
    case EStarting:
        DidStart(iStatus.Int());
        break;
    case EPausing:
        StartOnce();
        break;
    case EOpen: {
        if (iStatus.Int()) {
            BrowserLog("network: the connection is not watched (%d)", iStatus.Int());
            break;
        }
        const TInt stage = iProgress().iStage;
        if (stage != KConnectionUninitialised && stage != KConnectionClosed && stage != KLinkLayerClosed) {
            Watch();
            break;
        }
        BrowserLog("network: the connection closed (%d, %d)", stage, iProgress().iError);
        Close();
        WebView::networkConnectionDidClose();
        break;
    }
    }
}

void CNetworkConnection::UseConnectionL()
{
    // The engine's network thread joins this connection by its name, which ESOCK
    // refuses until the connection allows it.
#if SYMBIAN_BROWSER_ENGINE_PROCESS
    // So does the phone's download manager, whose secure ID is not published. An
    // application with this capability can start a connection of its own anyway.
    _LIT_SECURITY_POLICY_C1(KMayJoin, ECapabilityNetworkServices);
    TSecurityPolicyBuf policy;
    policy().Set(KMayJoin().Package());
#else
    TSecurityPolicyBuf policy(TSecurityPolicy(RProcess().SecureId()));
#endif
    User::LeaveIfError(iConnection.Control(KCOLConnection, KCoEnableCloneOpen, policy));
    User::LeaveIfError(iConnection.Name(iName));
    WebView::networkConnectionDidStart(iName.Ptr(), iName.Length());
    BrowserLog("network: connected");
}

void CNetworkConnection::DoCancel()
{
    switch (iStage) {
    case EClosed:
        break;
    case EStarting:
        iConnection.Stop();
        break;
    case EPausing:
        iTimer.Cancel();
        break;
    case EOpen:
        iConnection.CancelProgressNotification();
        break;
    }
}
