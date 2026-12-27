// The packet data or WLAN connection the engine's network thread uses. The
// browser starts it, because the system may ask the user for an access point.
#pragma once
#include "NativeHeapDelete.h"

#include <e32base.h>
#include <es_sock.h>

class MNetworkConnectionObserver {
public:
    // aError is KErrNone once the connection is up.
    virtual void NetworkConnectionReady(TInt aError) = 0;
};

class CNetworkConnection : public CActive {
public:
    SYMBIAN_BROWSER_NATIVE_DELETE
    static CNetworkConnection* NewL(MNetworkConnectionObserver& aObserver);
    ~CNetworkConnection();

    // Starts the connection unless it is up or starting.
    void StartL();
    TBool IsReady() const { return iReady; }
    const TDesC& Name() const { return iName; }

private:
    explicit CNetworkConnection(MNetworkConnectionObserver& aObserver);
    void RunL();
    void DoCancel();
    TInt RunError(TInt aError);
    void UseConnectionL();

    MNetworkConnectionObserver& iObserver;
    RSocketServ iSocketServ;
    RConnection iConnection;
    TName iName;
    TBool iOpen { EFalse };
    TBool iReady { EFalse };
};
