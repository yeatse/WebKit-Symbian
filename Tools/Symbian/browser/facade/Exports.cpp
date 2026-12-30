// The exports of the ROM's BrowserEngine.dll, by its ordinals. The phone's
// browser gets the engine process; every other program, and the browser when
// that engine cannot start, gets the ROM's own library.
#include "EngineBrCtl.h"
#include "ClientProgram.h"
#include "PhoneTrace.h"
#include "Trace.h"

#include <aknnotewrappers.h>
#include <f32file.h>

const TUint32 KBrowserUid = 0x10008D39;
const TInt KExportCount = 86;
_LIT(KRomLibrary, "z:\\sys\\bin\\browserengine.dll");

TInt ClientKind()
    {
    return EngineProtocol::EPhoneBrowser;
    }

TPtrC ClientTraceFile()
    {
    _LIT(KFile, "c:\\data\\browserengine\\facade.txt");
    return KFile();
    }

enum TMode { EUndecided, EEngine, ERom };
static TMode gMode;
static TLibraryFunction gRom[KExportCount + 1];

static struct TLoaded
    {
    TLoaded() { TraceLoaded(); }
    } gLoaded;

static void ShowFailureL(TInt aError)
    {
    TBuf<80> text;
    text.Format(_L("Web engine did not start (%d). Using the phone's own."), aError);
    CAknErrorNote* note = new (ELeave) CAknErrorNote(EFalse);
    note->ExecuteLD(text);
    }

extern "C" TLibraryFunction RomExport(TInt aOrdinal)
    {
    if (!gRom[aOrdinal])
        {
        // Kept open: the browser runs in it from now on.
        RLibrary library;
        TInt error = library.Load(KRomLibrary);
        if (error != KErrNone)
            User::Panic(_L("BrowserEngine"), error);
        for (TInt i = 1; i <= KExportCount; ++i)
            gRom[i] = library.Lookup(i);
        }
    return gRom[aOrdinal];
    }

#define FORWARD(name, ordinal) \
    extern "C" EXPORT_C void ord##name() __attribute__((naked)); \
    void ord##name() \
        { \
        asm("push {r0-r3, r12, lr}\n" \
            "mov r0, #" #ordinal "\n" \
            "bl RomExport\n" \
            "mov r12, r0\n" \
            "pop {r0-r3}\n" \
            "str r12, [sp]\n" \
            "ldr lr, [sp, #4]\n" \
            "ldr r12, [sp], #8\n" \
            "bx r12"); \
        }
#include "ForwardedExports.inc"

static TBool WantsEngine()
    {
    if (RProcess().SecureId().iId != KBrowserUid)
        return EFalse;
    RFs fs;
    if (fs.Connect() != KErrNone)
        return EFalse;
    TEntry entry;
    // Its presence keeps the phone's own engine.
    TBool stock = fs.Entry(_L("c:\\data\\browserengine\\stock-engine"), entry) == KErrNone;
    fs.Close();
    return !stock;
    }

typedef CBrCtlInterface* (*TCreate)(CCoeControl*, TRect, TUint, TUint, MBrCtlSoftkeysObserver*, MBrCtlLinkResolver*,
    MBrCtlSpecialLoadObserver*, MBrCtlLayoutObserver*, MBrCtlDialogsProvider*, MBrCtlWindowObserver*, MBrCtlDownloadObserver*);

// CreateBrowserControlL
extern "C" EXPORT_C CBrCtlInterface* ord01(CCoeControl* aParent, TRect aRect, TUint aCapabilities, TUint aCommandBase,
    MBrCtlSoftkeysObserver* aSoftkeys, MBrCtlLinkResolver* aLinkResolver, MBrCtlSpecialLoadObserver* aSpecialLoad,
    MBrCtlLayoutObserver* aLayout, MBrCtlDialogsProvider* aDialogs, MBrCtlWindowObserver* aWindow, MBrCtlDownloadObserver* aDownload)
    {
    if (gMode == EUndecided && !WantsEngine())
        {
        Trace("the phone's engine is wanted");
        gMode = ERom;
        }
    if (gMode != ERom)
        {
        CEngineBrCtl::TObservers observers = { aSoftkeys, aLinkResolver, aSpecialLoad, aLayout, aDialogs, aWindow, aDownload };
        CEngineBrCtl* control = NULL;
        if (gMode == EUndecided)
            TraceEngineFiles();
        TRAPD(error, control = CEngineBrCtl::NewL(aParent, aRect, aCapabilities, aCommandBase, observers));
        if (!error)
            {
            if (gMode == EUndecided)
                Trace("engine control created");
            gMode = EEngine;
            return control;
            }
        Trace("engine unavailable", error);
        // Controls of both kinds in one browser would not work together.
        if (gMode == EEngine)
            User::Leave(error);
        gMode = ERom;
        // Not after the engine's package has been removed.
        if (error != KErrNotFound)
            TRAP_IGNORE(ShowFailureL(error));
        }
    return reinterpret_cast<TCreate>(RomExport(1))(aParent, aRect, aCapabilities, aCommandBase, aSoftkeys, aLinkResolver,
        aSpecialLoad, aLayout, aDialogs, aWindow, aDownload);
    }

// CBrowserControlExtension, which no public header declares.
class CEngineExtension : public CBase
    {
public:
    CEngineExtension(CEngineBrCtl& aControl) : iControl(aControl) { }
    CEngineBrCtl& iControl;
    };

typedef TInt (*TExtensionFunction)(CEngineExtension*, TInt, TInt, TInt);

// An extension function this engine has no use for.
#define IGNORED(name, ordinal) \
    extern "C" EXPORT_C TInt ord##name(CEngineExtension* aThis, TInt a1, TInt a2, TInt a3) \
        { \
        return gMode == ERom ? reinterpret_cast<TExtensionFunction>(RomExport(ordinal))(aThis, a1, a2, a3) : 0; \
        }

IGNORED(68, 68)
IGNORED(69, 69)
IGNORED(70, 70)
IGNORED(75, 75)
IGNORED(77, 77)
IGNORED(78, 78)

// SetGestureObserver, with a rectangle that the observer moves itself
extern "C" EXPORT_C TInt ord54(CEngineExtension* aThis, TInt a1, TInt a2, TInt a3)
    {
    if (gMode == ERom)
        return reinterpret_cast<TExtensionFunction>(RomExport(54))(aThis, a1, a2, a3);
    aThis->iControl.SetGestureObserver(reinterpret_cast<MGestureObserver*>(a1));
    return 0;
    }

// SetContextMenuObserver
extern "C" EXPORT_C TInt ord58(CEngineExtension* aThis, TInt a1, TInt a2, TInt a3)
    {
    if (gMode == ERom)
        return reinterpret_cast<TExtensionFunction>(RomExport(58))(aThis, a1, a2, a3);
    aThis->iControl.SetContextMenuObserver(reinterpret_cast<MContextMenuObserver*>(a1));
    return 0;
    }

// GetWebApplication
extern "C" EXPORT_C TInt ord61(CEngineExtension* aThis, TInt a1, TInt a2, TInt a3)
    {
    if (gMode == ERom)
        return reinterpret_cast<TExtensionFunction>(RomExport(61))(aThis, a1, a2, a3);
    aThis->iControl.GetWebApplication(*reinterpret_cast<TWebApplication*>(a1));
    return 0;
    }

// "Select text" of the page's menu
extern "C" EXPORT_C TInt ord62(CEngineExtension* aThis, TInt a1, TInt a2, TInt a3)
    {
    if (gMode == ERom)
        return reinterpret_cast<TExtensionFunction>(RomExport(62))(aThis, a1, a2, a3);
    if (a1)
        aThis->iControl.SelectText();
    return 0;
    }

// SetCacheSize, in bytes
extern "C" EXPORT_C TInt ord59(CEngineExtension* aThis, TInt a1, TInt a2, TInt a3)
    {
    if (gMode == ERom)
        return reinterpret_cast<TExtensionFunction>(RomExport(59))(aThis, a1, a2, a3);
    aThis->iControl.SetCacheSize(a1);
    return 0;
    }

// HandleContentViewSizeChanged: also when the window has moved
extern "C" EXPORT_C TInt ord60(CEngineExtension* aThis, TInt a1, TInt a2, TInt a3)
    {
    if (gMode == ERom)
        return reinterpret_cast<TExtensionFunction>(RomExport(60))(aThis, a1, a2, a3);
    aThis->iControl.SendRect();
    return 0;
    }

// SetHistoryObserver
extern "C" EXPORT_C TInt ord71(CEngineExtension* aThis, TInt a1, TInt a2, TInt a3)
    {
    if (gMode == ERom)
        return reinterpret_cast<TExtensionFunction>(RomExport(71))(aThis, a1, a2, a3);
    aThis->iControl.SetHistoryObserver(reinterpret_cast<MHistoryObserver*>(a1));
    return 0;
    }

// LoadHistoryUrl, with a TPtrC8 by value
extern "C" EXPORT_C TInt ord72(CEngineExtension* aThis, TInt a1, TInt a2, TInt a3)
    {
    if (gMode == ERom)
        return reinterpret_cast<TExtensionFunction>(RomExport(72))(aThis, a1, a2, a3);
    aThis->iControl.LoadHistoryUrl(TPtrC8(reinterpret_cast<const TUint8*>(a2), a1 & 0x0FFFFFFF));
    return 0;
    }

// CBrowserControlExtension::NewL
extern "C" EXPORT_C CEngineExtension* ord55(CBrCtlInterface* aControl)
    {
    if (gMode == ERom)
        return reinterpret_cast<CEngineExtension* (*)(CBrCtlInterface*)>(RomExport(55))(aControl);
    return new (ELeave) CEngineExtension(*static_cast<CEngineBrCtl*>(aControl));
    }

// The browser window becomes active
extern "C" EXPORT_C TInt ord73(CEngineExtension* aThis, TInt a1, TInt a2, TInt a3)
    {
    if (gMode == ERom)
        return reinterpret_cast<TExtensionFunction>(RomExport(73))(aThis, a1, a2, a3);
    aThis->iControl.SetActive(ETrue);
    return 0;
    }

// The browser window becomes inactive
extern "C" EXPORT_C TInt ord74(CEngineExtension* aThis, TInt a1, TInt a2, TInt a3)
    {
    if (gMode == ERom)
        return reinterpret_cast<TExtensionFunction>(RomExport(74))(aThis, a1, a2, a3);
    aThis->iControl.SetActive(EFalse);
    return 0;
    }
