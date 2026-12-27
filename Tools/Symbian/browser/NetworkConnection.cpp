#include "NetworkConnection.h"

#include "BrowserLog.h"

#include <WebKitSymbian.h>
#include <es_sock_partner.h>

CNetworkConnection* CNetworkConnection::NewL(MNetworkConnectionObserver& aObserver)
{
    return new (ELeave) CNetworkConnection(aObserver);
}

CNetworkConnection::CNetworkConnection(MNetworkConnectionObserver& aObserver)
    : CActive(EPriorityStandard)
    , iObserver(aObserver)
{
    CActiveScheduler::Add(this);
}

CNetworkConnection::~CNetworkConnection()
{
    Cancel();
    iConnection.Close();
    iSocketServ.Close();
}

void CNetworkConnection::StartL()
{
    if (iReady || IsActive())
        return;
    if (!iOpen) {
        User::LeaveIfError(iSocketServ.Connect());
        TInt error = iConnection.Open(iSocketServ);
        if (error) {
            iSocketServ.Close();
            User::Leave(error);
        }
        iOpen = ETrue;
    }
    BrowserLog("network: starting the connection");
    // The default preferences: the default destination, or a prompt.
    iConnection.Start(iStatus);
    SetActive();
}

void CNetworkConnection::RunL()
{
    TInt error = iStatus.Int();
    if (!error)
        TRAP(error, UseConnectionL());
    if (error)
        BrowserLog("network: no connection (%d)", error);
    iReady = !error;
    iObserver.NetworkConnectionReady(error);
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
    WebKitSymbian::WebView::setNetworkConnection(iName.Ptr(), iName.Length());
    BrowserLog("network: connected");
}

void CNetworkConnection::DoCancel()
{
    iConnection.Stop();
}

TInt CNetworkConnection::RunError(TInt aError)
{
    BrowserLog("network: error %d", aError);
    return KErrNone;
}
