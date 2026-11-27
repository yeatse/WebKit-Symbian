// Loads each padded DLL with RLibrary and starts each shell executable that
// imports one, then writes the results to C:\Data\dllprobe.txt.
#include <e32base.h>
#include <e32std.h>
#include <f32file.h>
#include <hal.h>
#include <stdarg.h>
#include <stdio.h>

namespace {

const unsigned KExpected = 0x600d600du ^ 0x0e0d0e0du;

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

void LoadLibrary(const TDesC& name)
{
    TTime start;
    start.UniversalTime();
    RLibrary library;
    TInt error = library.Load(name);
    TTime end;
    end.UniversalTime();
    TBuf8<33> name8;
    name8.Copy(name);
    name8.ZeroTerminate();
    if (error != KErrNone) {
        Log("load %s: error %d", reinterpret_cast<const char*>(name8.Ptr()), error);
        return;
    }
    TBuf8<4> where = DriveOf(library.FileName());
    TLibraryFunction function = library.Lookup(1);
    unsigned value = function ? static_cast<unsigned>(function()) : 0;
    Log("load %s: ok from %s in %lld ms, value %s", reinterpret_cast<const char*>(name8.Ptr()), reinterpret_cast<const char*>(where.Ptr()),
        static_cast<long long>(end.MicroSecondsFrom(start).Int64() / 1000), value == KExpected ? "right" : "WRONG");
    library.Close();
}

void StartShell(const TDesC& name)
{
    TBuf8<33> name8;
    name8.Copy(name);
    name8.ZeroTerminate();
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
    timer.After(timeout, 20000000);
    User::WaitForRequest(status, timeout);
    if (status == KRequestPending) {
        process.Kill(KErrTimedOut);
        User::WaitForRequest(status);
        Log("start %s: from %s, no exit after 20 s", reinterpret_cast<const char*>(name8.Ptr()), reinterpret_cast<const char*>(where.Ptr()));
    } else {
        timer.Cancel();
        User::WaitForRequest(timeout);
        TExitCategoryName category = process.ExitCategory();
        TBuf8<KMaxExitCategoryName + 1> category8;
        category8.Copy(category);
        category8.ZeroTerminate();
        static const char* const types[] = { "killed", "terminated", "panicked", "running" };
        Log("start %s: from %s, %s %s %d", reinterpret_cast<const char*>(name8.Ptr()), reinterpret_cast<const char*>(where.Ptr()),
            types[Min(static_cast<TInt>(process.ExitType()), 3)], reinterpret_cast<const char*>(category8.Ptr()), process.ExitReason());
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
    TInt free = 0;
    HAL::Get(HALData::EMemoryRAMFree, free);
    Log("dllprobe from %s, free RAM %d KB", reinterpret_cast<const char*>(self8.Ptr()), free / 1024);

    // Ascending, so the first failure brackets the limit.
    static const TText* const libraries[] = {
        _S("dllprobe4.dll"), _S("dllprobe12.dll"), _S("dllprobe16.dll"),
        _S("dllprobe32.dll"), _S("dllprobe56.dll"),
    };
    for (const TText* name : libraries)
        LoadLibrary(TPtrC(name));
    StartShell(_L("dllshell16.exe"));
    StartShell(_L("dllshell56.exe"));
    Log("done");
    file.Close();
    fs.Close();
    return 0;
}
