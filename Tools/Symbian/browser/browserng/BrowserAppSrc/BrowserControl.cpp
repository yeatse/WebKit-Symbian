// What the phone's BrowserEngine.dll gives the browser, with the engine
// process behind it: this program has the client code built in.
#include "ClientProgram.h"
#include "EngineBrCtl.h"

TInt ClientKind()
    {
    return EngineProtocol::EOwnBrowser;
    }

TPtrC ClientTraceFile()
    {
    _LIT(KFile, "c:\\data\\webkit\\shell.txt");
    return KFile();
    }

CBrCtlInterface* CreateBrowserControlL(CCoeControl* aParent, TRect aRect, TUint aCapabilities, TUint aCommandBase,
    MBrCtlSoftkeysObserver* aSoftkeys, MBrCtlLinkResolver* aLinkResolver, MBrCtlSpecialLoadObserver* aSpecialLoad,
    MBrCtlLayoutObserver* aLayout, MBrCtlDialogsProvider* aDialogs, MBrCtlWindowObserver* aWindow, MBrCtlDownloadObserver* aDownload)
    {
    CEngineBrCtl::TObservers observers = { aSoftkeys, aLinkResolver, aSpecialLoad, aLayout, aDialogs, aWindow, aDownload };
    return CEngineBrCtl::NewL(aParent, aRect, aCapabilities, aCommandBase, observers);
    }
