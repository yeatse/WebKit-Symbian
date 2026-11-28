// Loads each DLL of dlllimits.h on its own with RLibrary, calls its check and
// closes it, then exits. Writes the results to C:\Data\dlllimit.txt; a line
// "load X" without a result means that X took the process down.
#include <e32base.h>
#include <e32std.h>
#include <f32file.h>
#include <hal.h>
#include <stdarg.h>
#include <stdio.h>

#include "dlllimits.h"

namespace {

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

TInt FreeRam()
{
    TInt free = 0;
    HAL::Get(HALData::EMemoryRAMFree, free);
    return free / 1024;
}

void Probe(const char* name)
{
    TBuf<32> name16;
    name16.Copy(TPtrC8(reinterpret_cast<const TUint8*>(name)));
    Log("load %s", name);
    TTime start;
    start.UniversalTime();
    RLibrary library;
    TInt error = library.Load(name16);
    TTime end;
    end.UniversalTime();
    long long milliseconds = end.MicroSecondsFrom(start).Int64() / 1000;
    if (error != KErrNone) {
        Log("  error %d after %lld ms, free RAM %d KB", error, milliseconds, FreeRam());
        return;
    }
    TBuf8<4> drive;
    drive.Copy(library.FileName().Left(2));
    drive.ZeroTerminate();
    TLibraryFunction function = library.Lookup(1);
    unsigned value = function ? static_cast<unsigned>(function()) : 0;
    Log("  %s from %s in %lld ms, check %u, free RAM %d KB", value == 7 ? "ok" : "BAD",
        reinterpret_cast<const char*>(drive.Ptr()), milliseconds, value, FreeRam());
    library.Close();
}

} // namespace

int main()
{
    RFs fs;
    if (fs.Connect() != KErrNone)
        return 1;
    fs.MkDirAll(_L("C:\\Data\\"));
    if (file.Replace(fs, _L("C:\\Data\\dlllimit.txt"), EFileWrite | EFileShareAny) != KErrNone)
        return 2;
    TBuf8<65> self;
    self.Copy(RProcess().FileName().Left(64));
    self.ZeroTerminate();
    Log("dlllimit from %s, free RAM %d KB", reinterpret_cast<const char*>(self.Ptr()), FreeRam());
    for (const char* name : kLimitDlls)
        Probe(name);
    Log("done");
    file.Close();
    fs.Close();
    return 0;
}
