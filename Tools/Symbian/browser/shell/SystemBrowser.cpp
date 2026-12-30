#include "SystemBrowser.h"

#include "client/Trace.h"
#include "setup/Setup.h"

#include <apgcli.h>
#include <e32base.h>
#include <f32file.h>

namespace SystemBrowser {

namespace {

const TUid KPhoneBrowser = { 0x10008D39 };
const TInt KEngineLibraryUid = 0x101F8712;
// Browsers of other releases have the same library with another interface,
// which shows in its number of exports.
const TInt KMajorVersion = 18;
const TInt KExports = 86;
_LIT(KRomLibrary, "z:\\sys\\bin\\browserengine.dll");
_LIT(KProgramDirectory, "\\sys\\bin\\");
_LIT(KRomDrive, "z:");
_LIT(KSetupProgram, "brwebkitsetup.exe");

class TLibrary {
public:
    ~TLibrary() { iLibrary.Close(); }
    TInt Load(const TDesC& aPath) { return iLibrary.Load(aPath); }
    TBool Has(TInt aOrdinal) const { return iLibrary.Lookup(aOrdinal) != nullptr; }

private:
    RLibrary iLibrary;
};

TInt CheckLibrary(TInt& aDetail)
{
    // Without its imports, or an export it forwards to, it would not load.
    RLibrary::TInfoBuf phone;
    aDetail = 2;
    if (const TInt error = RLibrary::GetInfo(KRomLibrary, phone))
        return error;
    aDetail = 3;
    if (phone().iUids[2].iUid != KEngineLibraryUid || phone().iModuleVersion >> 16 != KMajorVersion)
        return KErrNotSupported;
    aDetail = 4;
    TLibrary library;
    if (const TInt error = library.Load(KRomLibrary))
        return error;
    aDetail = 5;
    if (!library.Has(KExports) || library.Has(KExports + 1))
        return KErrNotSupported;
    aDetail = 6;
    TLibrary bundled;
    return bundled.Load(KBundledLibrary);
}

TInt RunSetup(const TDesC& aCommand)
{
    RProcess process;
    TInt error = process.Create(KSetupProgram, aCommand);
    if (error)
        return error;
    TRequestStatus status;
    process.Logon(status);
    process.Resume();
    User::WaitForRequest(status);
    error = process.ExitType() == EExitKill ? process.ExitReason() : KErrDied;
    process.Close();
    Trace("system browser setup:", error);
    return error;
}

} // namespace

TState State()
{
    RLibrary::TInfoBuf installed;
    if (RLibrary::GetInfo(KInstalledLibrary, installed) != KErrNone)
        return EOwnEngine;
    RLibrary::TInfoBuf bundled;
    if (RLibrary::GetInfo(KBundledLibrary, bundled) != KErrNone)
        return EReplaced;
    return installed().iModuleVersion == bundled().iModuleVersion ? EReplaced : EOutdated;
}

TInt CheckL(TInt& aDetail)
{
    aDetail = 0;
    RApaLsSession apps;
    User::LeaveIfError(apps.Connect());
    CleanupClosePushL(apps);
    TApaAppInfo info;
    TInt error = apps.GetAppInfo(info, KPhoneBrowser);
    CleanupStack::PopAndDestroy(&apps);
    if (!error) {
        // Its capabilities would keep it from loading a library with fewer.
        aDetail = 1;
        RLibrary::TInfoBuf program;
        RLibrary::TInfoBuf bundled;
        // The loader needs a drive and a path, which this name may lack.
        // Programs are always in \sys\bin.
        TParse path;
        error = path.Set(KProgramDirectory, &info.iFullName, &KRomDrive());
        if (!error)
            error = RLibrary::GetInfo(path.FullName(), program);
        if (!error)
            error = RLibrary::GetInfo(KBundledLibrary, bundled);
        if (!error && !bundled().iSecurityInfo.iCaps.HasCapabilities(program().iSecurityInfo.iCaps))
            error = KErrPermissionDenied;
    }
    if (!error)
        error = CheckLibrary(aDetail);
    Trace("system browser check, step", aDetail);
    Trace("system browser check:", error);
    return error;
}

TInt Replace()
{
    return RunSetup(KInstallCommand);
}

TInt Restore()
{
    return RunSetup(KRemoveCommand);
}

} // namespace SystemBrowser
