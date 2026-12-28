// The two packages of this library: BrowserEngine.dll in the phone's own
// browser, and BrowserWebKit.dll in the copy of it that is a program of its own.
#ifndef VARIANT_H
#define VARIANT_H

#include <e32std.h>

const TInt KBrowserUid = 0x10008D39;
const TInt KStandaloneBrowserUid = 0xE1A5C004;

inline TBool IsStandalone()
    {
    return RProcess().SecureId().iId == TUint32(KStandaloneBrowserUid);
    }

inline TPtrC EngineName()
    {
    _LIT(KIntegrated, "brwebkit.exe");
    _LIT(KStandalone, "wkbrowserengine.exe");
    return IsStandalone() ? TPtrC(KStandalone) : TPtrC(KIntegrated);
    }

// What a person may read or edit: logs and settings.
inline TPtrC DataDirectory()
    {
    _LIT(KIntegrated, "c:\\data\\browserengine\\");
    _LIT(KStandalone, "c:\\data\\webkitbrowser\\");
    return IsStandalone() ? TPtrC(KStandalone) : TPtrC(KIntegrated);
    }

#endif
