#include "PhoneTrace.h"

#include "Trace.h"

#include <hal.h>
#include <sysutil.h>

void TraceLoaded()
    {
    TFileName name;
    TBuf8<2 * KMaxFileName + 40> line;
    line.Copy(RProcess().FileName());
    line.AppendFormat(_L8(" [%08x] has "), RProcess().SecureId().iId);
    Dll::FileName(name);
    line.Append(name);
    TraceLine(line);
    }

static void TraceModule(const TDesC& aPath)
    {
    RLibrary::TInfoBuf info;
    TInt error = RLibrary::GetInfo(aPath, info);
    TBuf8<KMaxFileName + 80> line;
    line.Copy(aPath);
    line.AppendFormat(_L8(": %d"), error);
    if (!error)
        line.AppendFormat(_L8(", version %08x, uid %08x"), info().iModuleVersion, info().iUids.MostDerived().iUid);
    TraceLine(line);
    }

void TraceEngineFiles()
    {
    TBuf<KSysUtilVersionTextLength> version;
    TInt error = SysUtil::GetSWVersion(version);
    TBuf8<KSysUtilVersionTextLength + 16> line;
    line.Copy(version);
    for (TInt i = 0; i < line.Length(); ++i)
        {
        if (line[i] < ' ')
            line[i] = ' ';
        }
    line.Insert(0, _L8("firmware: "));
    TraceLine(line);
    if (error)
        Trace("GetSWVersion", error);
    TInt memory = 0;
    HAL::Get(HAL::EMemoryRAMFree, memory);
    Trace("free memory, KB:", memory / 1024);
    _LIT(KDrives, "cef");
    for (TInt i = 0; i < KDrives().Length(); ++i)
        {
        TFileName path(KDrives().Mid(i, 1));
        path.Append(_L(":\\sys\\bin\\"));
        path.Append(_L("brwebkit.exe"));
        TraceModule(path);
        }
    TraceModule(_L("z:\\sys\\bin\\browserengine.dll"));
    }
