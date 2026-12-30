#include "PageImage.h"

#include <apmstd.h>
#include <bautils.h>
#include <coemain.h>
#include <DocumentHandler.h>
#include <f32file.h>

_LIT(KTemporaryDirectory, "c:\\system\\temp\\browserengine\\");
// A large one has to be encoded again.
const TInt KSaveTimeout = 15000000;

// The engine uses these extensions only.
static TDataType ImageType(const TDesC& aFileName)
    {
    const TPtrC extension = aFileName.Right(4);
    if (!extension.Compare(_L(".png")))
        return TDataType(_L8("image/png"));
    if (!extension.Compare(_L(".gif")))
        return TDataType(_L8("image/gif"));
    if (!extension.Compare(_L(".bmp")))
        return TDataType(_L8("image/bmp"));
    return TDataType(_L8("image/jpeg"));
    }

CPageImage::~CPageImage()
    {
    delete iViewer;
    }

void CPageImage::SetL(TInt aView, const TDesC& aFileName)
    {
    if (aFileName.Length() > iFileName.MaxLength())
        User::Leave(KErrTooBig);
    iView = aView;
    iFileName = aFileName;
    }

void CPageImage::SaveL(const TDesC& aPath)
    {
    if (!iFileName.Length())
        User::Leave(KErrNotFound);
    iClient.Channel().SendText(iView, aPath);
    iClient.Channel().Send(EngineProtocol::ESaveImage, iView);
    if (!iClient.Sync(KSaveTimeout))
        User::Leave(KErrTimedOut);
    // The engine leaves no file that is not complete.
    TEntry entry;
    User::LeaveIfError(CCoeEnv::Static()->FsSession().Entry(aPath, entry));
    }

void CPageImage::SaveTemporaryL(TFileName& aPath)
    {
    RFs& fs = CCoeEnv::Static()->FsSession();
    BaflUtils::EnsurePathExistsL(fs, KTemporaryDirectory);
    CFileMan* files = CFileMan::NewL(fs);
    files->Delete(TFileName(KTemporaryDirectory));
    delete files;
    aPath = KTemporaryDirectory;
    aPath.Append(iFileName);
    SaveL(aPath);
    }

void CPageImage::ViewL()
    {
    delete iViewer;
    iViewer = NULL;
    TFileName path;
    SaveTemporaryL(path);
    iViewer = CDocumentHandler::NewL();
    TDataType type = ImageType(iFileName);
    User::LeaveIfError(iViewer->OpenFileEmbeddedL(path, type));
    }
