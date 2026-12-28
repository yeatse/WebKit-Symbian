#include "EngineDownloads.h"

#include "client/EngineChannel.h"

using namespace EngineProtocol;
using namespace WebKitSymbian;

// Waiting data at which the network pauses, and goes on.
constexpr TInt KPauseAt = 256 * 1024;
constexpr TInt KContinueAt = 64 * 1024;

class CEngineDownloads::CDownload final : public CBase, public DownloadSink {
public:
    SYMBIAN_BROWSER_NATIVE_DELETE
    CDownload(CEngineDownloads& aOwner, TInt aIdentifier)
        : iOwner(aOwner)
        , iIdentifier(aIdentifier)
    {
    }
    ~CDownload()
    {
        if (iTransfer)
            iTransfer->cancel();
        iData.Close();
    }
    TInt Identifier() const { return iIdentifier; }
    TInt Error() const { return iError; }
    TBool HasData() const { return iData.Length() > 0; }
    TBool IsFinished() const { return iFinished; }
    TInt Take(TUint8* aBuffer);

private:
    void start(DownloadTransfer& aTransfer) final { iTransfer = &aTransfer; }
    void append(const uint8_t* aData, unsigned aLength) final;
    void finish(int aError) final;

    CEngineDownloads& iOwner;
    const TInt iIdentifier;
    DownloadTransfer* iTransfer { nullptr };
    RBuf8 iData;
    TInt iError { KErrNone };
    TBool iFinished { EFalse };
    TBool iPaused { EFalse };
};

TInt CEngineDownloads::CDownload::Take(TUint8* aBuffer)
{
    const TInt length = Min(iData.Length(), KTransferLength);
    Mem::Copy(aBuffer, iData.Ptr(), length);
    iData.Delete(0, length);
    if (iPaused && iData.Length() <= KContinueAt) {
        iPaused = EFalse;
        if (iTransfer)
            iTransfer->setPaused(false);
    }
    return length;
}

void CEngineDownloads::CDownload::append(const uint8_t* aData, unsigned aLength)
{
    const TInt length = iData.Length() + aLength;
    if (length > iData.MaxLength()) {
        TInt error = iData.ReAlloc(Max(length, Min(iData.MaxLength() * 2, KPauseAt)));
        if (error) {
            auto* transfer = iTransfer;
            finish(error);
            transfer->cancel();
            return;
        }
    }
    iData.Append(aData, aLength);
    if (!iPaused && iData.Length() >= KPauseAt) {
        iPaused = ETrue;
        iTransfer->setPaused(true);
    }
    iOwner.SendNext();
}

void CEngineDownloads::CDownload::finish(int aError)
{
    iTransfer = nullptr;
    iError = aError;
    iFinished = ETrue;
    iOwner.SendNext();
}

CEngineDownloads::CEngineDownloads(CEngineChannel& aChannel, TUint8* aBuffer)
    : iChannel(aChannel)
    , iBuffer(aBuffer)
{
}

CEngineDownloads::~CEngineDownloads()
{
    for (TInt i = 0; i < iDownloads.Count(); ++i)
        delete iDownloads[i];
    iDownloads.Close();
}

DownloadSink* CEngineDownloads::Start(const TDesC& aUrl, const TDesC& aHeaders, const TDesC& aFileName, const TDesC& aConnection, TBool aResumable)
{
    CDownload* download = new CDownload(*this, iLast + 1);
    if (!download)
        return nullptr;
    if (iDownloads.Append(download) != KErrNone) {
        delete download;
        return nullptr;
    }
    ++iLast;
    iChannel.SendText(0, aUrl);
    iChannel.SendText(0, aHeaders);
    iChannel.SendText(0, aFileName);
    iChannel.SendText(0, aConnection);
    iChannel.Send(EDownload, 0, iLast, aResumable);
    return download;
}

void CEngineDownloads::Taken()
{
    iBufferInUse = EFalse;
    SendNext();
}

void CEngineDownloads::Stop(TInt aDownload)
{
    for (TInt i = 0; i < iDownloads.Count(); ++i) {
        if (iDownloads[i]->Identifier() == aDownload) {
            CDownload* download = iDownloads[i];
            iDownloads.Remove(i);
            delete download;
            return;
        }
    }
}

void CEngineDownloads::SendNext()
{
    for (TInt i = 0; i < iDownloads.Count() && !iBufferInUse;) {
        CDownload* download = iDownloads[i];
        if (download->HasData()) {
            iBufferInUse = ETrue;
            // Takes turns with the others.
            iDownloads.Remove(i);
            iDownloads.Append(download);
            // Last: with the network going on, this can be entered again.
            const TInt length = download->Take(iBuffer);
            iChannel.Send(EDownloadData, 0, download->Identifier(), length);
        } else if (download->IsFinished()) {
            iChannel.Send(EDownloadEnd, 0, download->Identifier(), download->Error());
            iDownloads.Remove(i);
            delete download;
        } else
            ++i;
    }
}
