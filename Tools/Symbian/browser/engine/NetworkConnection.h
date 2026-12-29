// The packet data or WLAN connection the engine's network thread uses. The
// browser starts it, because the system may ask the user for an access point.
#pragma once
#include "NativeHeapDelete.h"

#include <e32base.h>
#include <es_sock.h>

class CNetworkConnection : public CActive {
public:
    SYMBIAN_BROWSER_NATIVE_DELETE
    static CNetworkConnection* NewL();
    ~CNetworkConnection();

    // Empty without a connection.
    const TDesC& Name() const { return iName; }

private:
    enum TStage { EClosed, EStarting, EPausing, EOpen };

    CNetworkConnection();
    static void Start(TAny* aSelf);
    TInt Open();
    void Close();
    void StartOnce();
    void DidStart(TInt aError);
    void UseConnectionL();
    void Watch();

    void RunL();
    void DoCancel();

    RSocketServ iSocketServ;
    RConnection iConnection;
    RTimer iTimer;
    TNifProgressBuf iProgress;
    TName iName;
    TStage iStage { EClosed };
    TInt iFailures { 0 };
};
