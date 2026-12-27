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
    // refuses until the connection allows it. Only this process may join.
    TSecurityPolicyBuf policy(TSecurityPolicy(RProcess().SecureId()));
    User::LeaveIfError(iConnection.Control(KCOLConnection, KCoEnableCloneOpen, policy));
    TName name;
    User::LeaveIfError(iConnection.Name(name));
    WebKitSymbian::WebView::setNetworkConnection(name.Ptr(), name.Length());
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
