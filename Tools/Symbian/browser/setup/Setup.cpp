// Copies the engine's library for the phone's browser to \sys\bin, or removes
// it. A program of its own because only one with TCB can write there, and that
// one can load no library but those of the kernel's side: euser and efsrv.
// Its exit reason is the result.
#include "Setup.h"

#include <e32base.h>
#include <f32file.h>
#include <u32std.h>

namespace {

_LIT(KTemporary, "c:\\sys\\bin\\BrowserEngine.new");
const TUint32 KPhoneBrowser = 0x10008D39;
const TInt KAttempts = 20;
const TInt KAttemptInterval = 250000;

void EndPhoneBrowser()
{
    TFindProcess find;
    TFullName name;
    while (find.Next(name) == KErrNone) {
        RProcess process;
        if (process.Open(find) != KErrNone)
            continue;
        if (process.SecureId().iId == KPhoneBrowser)
            process.Kill(KErrNone);
        process.Close();
    }
}

TInt CopyLibrary(RFs& aFs)
{
    RFile source;
    TInt error = source.Open(aFs, KBundledLibrary, EFileRead | EFileShareReadersOnly);
    if (error)
        return error;
    RFile target;
    error = target.Replace(aFs, KTemporary, EFileWrite | EFileShareExclusive);
    TBuf8<4096> buffer;
    while (!error) {
        error = source.Read(buffer);
        if (error || !buffer.Length())
            break;
        error = target.Write(buffer);
    }
    if (!error)
        error = target.Flush();
    target.Close();
    source.Close();
    return error;
}

TInt Run()
{
    TBuf<16> command;
    if (User::CommandLineLength() > command.MaxLength())
        return KErrArgument;
    User::CommandLine(command);
    const TBool install = command == KInstallCommand;
    if (!install && command != KRemoveCommand)
        return KErrArgument;
    RFs fs;
    TInt error = fs.Connect();
    if (error)
        return error;
    if (install)
        error = CopyLibrary(fs);
    for (TInt attempt = 0; !error; ++attempt) {
        error = install ? fs.Replace(KTemporary, KInstalledLibrary) : fs.Delete(KInstalledLibrary);
        if ((error != KErrInUse && error != KErrAccessDenied) || attempt == KAttempts)
            break;
        EndPhoneBrowser();
        User::After(KAttemptInterval);
        error = KErrNone;
    }
    if (install && error)
        fs.Delete(KTemporary);
    if (!install && error == KErrNotFound)
        error = KErrNone;
    fs.Close();
    return error;
}

} // namespace

extern "C" void SetupStart(TInt aReason, SStdEpocThreadCreateInfo* aInfo)
{
    TInt error = aReason ? KErrNotSupported : UserHeap::SetupThreadHeap(EFalse, *aInfo);
    if (!error) {
        User::InitProcess();
        error = Run();
    }
    User::Exit(error);
}
