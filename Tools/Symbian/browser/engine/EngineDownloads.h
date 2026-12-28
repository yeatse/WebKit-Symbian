// Passes the data of downloads to the browser process, which stores them with
// the phone's download manager. One chunk is on its way at a time.
#pragma once

#include "client/EngineProtocol.h"
#include "NativeHeapDelete.h"

#include <WebKitSymbian.h>
#include <e32base.h>

class CEngineChannel;

class CEngineDownloads final : public CBase {
public:
    SYMBIAN_BROWSER_NATIVE_DELETE
    CEngineDownloads(CEngineChannel& aChannel, TUint8* aBuffer);
    ~CEngineDownloads();

    // Null if there is no memory for it.
    WebKitSymbian::DownloadSink* Start(const TDesC& aUrl, const TDesC& aHeaders, const TDesC& aFileName, const TDesC& aConnection, TBool aResumable);
    void Taken();
    void Stop(TInt aDownload);

private:
    class CDownload;
    void SendNext();

    CEngineChannel& iChannel;
    TUint8* iBuffer;
    TBool iBufferInUse { EFalse };
    RPointerArray<CDownload> iDownloads;
    TInt iLast { 0 };
};
