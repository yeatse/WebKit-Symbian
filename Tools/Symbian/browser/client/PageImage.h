// An image of the page, as a file for the phone's programs.
#ifndef PAGE_IMAGE_H
#define PAGE_IMAGE_H

#include "EngineClient.h"

class CDocumentHandler;

class CPageImage : public CBase
    {
public:
    ENGINE_CHANNEL_DELETE
    CPageImage(CEngineClient& aClient) : iClient(aClient) { }
    ~CPageImage();

    // That of the engine's last EContextMenu.
    void SetL(TInt aView, const TDesC& aFileName);
    const TDesC& FileName() const { return iFileName; }
    void SaveL(const TDesC& aPath);
    // The one file there is for programs that take a copy.
    void SaveTemporaryL(TFileName& aPath);
    // In the phone's viewer, over this program.
    void ViewL();

private:
    CEngineClient& iClient;
    TInt iView;
    TBuf<80> iFileName;
    // Has to stay while the viewer is open.
    CDocumentHandler* iViewer;
    };

#endif
