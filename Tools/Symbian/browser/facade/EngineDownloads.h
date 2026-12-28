// Downloads through the phone's download manager, as its own engine does:
// the manager stores the data, shows the list and opens or saves the result.
// The engine loads the data. After a pause the manager requests the rest.
#ifndef ENGINE_DOWNLOADS_H
#define ENGINE_DOWNLOADS_H

#include <brctldefs.h>
#include <downloadmgrclient.h>

#include "EngineClient.h"

class CDownloadMgrUiLibRegistry;
class CEngineBrCtl;

class CEngineDownloads : public CBase, public MHttpDownloadMgrObserver, public MHttpDownloadMgrNextUriObserver,
    public MEngineEventFilter
    {
public:
    // One for all controls.
    static CEngineDownloads* OpenL(CEngineClient& aClient);
    void Close();

    // The manager's events go to the observers of the last control.
    void AddControlL(CEngineBrCtl& aControl) { iControls.AppendL(&aControl); }
    void RemoveControl(CEngineBrCtl& aControl);

    // MEngineEventFilter
    TBool HandleEngineEventL(CEngineChannel& aChannel, const EngineProtocol::TMessage& aMessage,
        const CEngineTexts& aTexts, const TUint8* aBuffer);
    void EngineDied();
    void ShowL();
    void HandleCommandL(TUint aDownload, TBrCtlDefs::TBrCtlDownloadCmd aCommand);
    void PrepareToExit(TUint aApplication, TUint aView, TUint aMessage);
    TBool OkToExit();
    TInt Count();

private:
    CEngineDownloads(CEngineClient& aClient);
    ~CEngineDownloads();

    // MHttpDownloadMgrObserver
    void HandleDMgrEventL(RHttpDownload& aDownload, THttpDownloadEvent aEvent);
    // MHttpDownloadMgrNextUriObserver
    void NextUriL(RHttpDownload& aDownload, const TDesC8& aUri);

    // A download that the engine loads.
    struct TTransfer
        {
        TInt iIdentifier;
        RHttpDownload* iDownload;
        };
    // The manager reads names in header fields as Latin-1.
    struct TDownloadName
        {
        RHttpDownload* iDownload;
        HBufC* iName;
        };
    void StartL(TInt aIdentifier, const CEngineTexts& aTexts, TBool aResumable);
    void NameFile(RHttpDownload& aDownload);
    void ForgetName(RHttpDownload& aDownload);
    TInt FindTransfer(TInt aIdentifier) const;
    void StopTransfer(RHttpDownload& aDownload);

    enum TReport { EReportNew, EReportResumed };
    void ConnectL();
    CEngineBrCtl* Control() const { return iControls.Count() ? iControls[iControls.Count() - 1] : NULL; }
    TInt ReportL(RHttpDownload& aDownload, TReport aReport);
    void ReportStartL(RHttpDownload& aDownload);
    void ReportEventL(RHttpDownload& aDownload, TInt aEvent, TInt aValue);
    void CompletedL(RHttpDownload& aDownload);
    TBool HandledByBrowserL(RHttpDownload& aDownload);
    void JoinConnectionL(RHttpDownload& aDownload);
    void UpdateActive(TInt aGone = 0);

    CEngineClient& iClient;
    TInt iUsers;
    RPointerArray<CEngineBrCtl> iControls;
    RArray<TTransfer> iTransfers;
    RArray<TDownloadName> iNames;
    CEngineChannel* iChannel;
    RHttpDownloadMgr iManager;
    CDownloadMgrUiLibRegistry* iUi;
    TBool iConnected;
    TBool iReady;
    TBool iLaunch;
    };

#endif
