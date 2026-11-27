// Loads dllpart0..6.dll with RLibrary and keeps them open together, then
// starts dllshell.exe, which imports all of them statically. Writes the
// results to C:\Data\dllprobe.txt.
#include <e32base.h>
#include <e32std.h>
#include <f32file.h>
#include <hal.h>
#include <stdarg.h>
#include <stdio.h>

namespace {

const TInt KParts = 7;

RFs fs;
RFile file;

void Log(const char* format, ...)
{
    char line[256];
    va_list list;
    va_start(list, format);
    int length = vsnprintf(line, sizeof(line) - 1, format, list);
    va_end(list);
    if (length < 0)
        return;
    length = Min(length, static_cast<int>(sizeof(line)) - 2);
    line[length++] = '\n';
    file.Write(TPtrC8(reinterpret_cast<const TUint8*>(line), length));
    file.Flush();
}

TBuf8<4> DriveOf(const TDesC& path)
{
    TBuf8<4> drive;
    drive.Copy(path.Left(2));
    drive.ZeroTerminate();
    return drive;
}

TInt FreeRam()
{
    TInt free = 0;
    HAL::Get(HALData::EMemoryRAMFree, free);
    return free / 1024;
}

// Loads part <part>; its static imports bring in the parts before it.
TInt LoadPart(RLibrary& library, TInt part)
{
    TBuf<16> name;
    name.Format(_L("dllpart%d.dll"), part);
    TTime start;
    start.UniversalTime();
    TInt error = library.Load(name);
    TTime end;
    end.UniversalTime();
    if (error != KErrNone) {
        Log("load dllpart%d.dll: error %d, free RAM %d KB", part, error, FreeRam());
        return error;
    }
    TBuf8<4> where = DriveOf(library.FileName());
    TLibraryFunction function = library.Lookup(1);
    unsigned value = function ? static_cast<unsigned>(function()) : 0;
    Log("load dllpart%d.dll: ok from %s in %lld ms, %u of %d parts right, free RAM %d KB", part,
        reinterpret_cast<const char*>(where.Ptr()),
        static_cast<long long>(end.MicroSecondsFrom(start).Int64() / 1000), value, part + 1, FreeRam());
    return KErrNone;
}

void StartShell(const TDesC& name)
{
    TBuf8<33> name8;
    name8.Copy(name);
    name8.ZeroTerminate();
    TTime start;
    start.UniversalTime();
    RProcess process;
    TInt error = process.Create(name, KNullDesC);
    if (error != KErrNone) {
        Log("start %s: error %d", reinterpret_cast<const char*>(name8.Ptr()), error);
        return;
    }
    TBuf8<4> where = DriveOf(process.FileName());
    TRequestStatus status;
    process.Logon(status);
    process.Resume();
    RTimer timer;
    timer.CreateLocal();
    TRequestStatus timeout;
    timer.After(timeout, 60000000);
    User::WaitForRequest(status, timeout);
    TTime end;
    end.UniversalTime();
    long long milliseconds = end.MicroSecondsFrom(start).Int64() / 1000;
    if (status == KRequestPending) {
        process.Kill(KErrTimedOut);
        User::WaitForRequest(status);
        Log("start %s: from %s, no exit after 60 s", reinterpret_cast<const char*>(name8.Ptr()),
            reinterpret_cast<const char*>(where.Ptr()));
    } else {
        timer.Cancel();
        User::WaitForRequest(timeout);
        TBuf8<KMaxExitCategoryName + 1> category8;
        category8.Copy(process.ExitCategory());
        category8.ZeroTerminate();
        static const char* const types[] = { "killed", "terminated", "panicked", "running" };
        Log("start %s: from %s in %lld ms, %s %s %d", reinterpret_cast<const char*>(name8.Ptr()),
            reinterpret_cast<const char*>(where.Ptr()), milliseconds,
            types[Min(static_cast<TInt>(process.ExitType()), 3)],
            reinterpret_cast<const char*>(category8.Ptr()), process.ExitReason());
    }
    timer.Close();
    process.Close();
}

} // namespace

int main()
{
    if (fs.Connect() != KErrNone)
        return 1;
    fs.MkDirAll(_L("C:\\Data\\"));
    if (file.Replace(fs, _L("C:\\Data\\dllprobe.txt"), EFileWrite | EFileShareAny) != KErrNone)
        return 2;
    TFileName self = RProcess().FileName();
    TBuf8<65> self8;
    self8.Copy(self.Left(64));
    self8.ZeroTerminate();
    Log("dllprobe from %s, free RAM %d KB", reinterpret_cast<const char*>(self8.Ptr()), FreeRam());

    // All seven open together: 84 MiB of code.
    RLibrary libraries[KParts];
    for (TInt part = 0; part < KParts; ++part) {
        if (LoadPart(libraries[part], part) != KErrNone)
            break;
    }
    for (RLibrary& library : libraries)
        library.Close();

    StartShell(_L("dllshell.exe"));
    Log("done");
    file.Close();
    fs.Close();
    return 0;
}
