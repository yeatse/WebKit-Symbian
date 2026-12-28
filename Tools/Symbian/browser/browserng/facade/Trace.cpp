#include "Trace.h"
#include "Variant.h"

#include <e32debug.h>
#include <f32file.h>
#include <hal.h>
#include <sysutil.h>

const TInt KMaximumSize = 32 * 1024;

static void Write(const TDesC8& aLine)
    {
    RFs fs;
    if (fs.Connect() != KErrNone)
        return;
    TFileName path(DataDirectory());
    path.Append(_L("facade.txt"));
    fs.MkDirAll(path);
    RFile file;
    TInt error = file.Open(fs, path, EFileWrite | EFileShareAny);
    if (error == KErrNotFound)
        error = file.Create(fs, path, EFileWrite | EFileShareAny);
    if (!error)
        {
        TInt position = 0;
        file.Size(position);
        if (position > KMaximumSize)
            file.SetSize(0);
        position = 0;
        file.Seek(ESeekEnd, position);
        TTime now;
        now.HomeTime();
        TDateTime time = now.DateTime();
        TBuf8<32> stamp;
        stamp.Format(_L8("%02d:%02d:%02d "), time.Hour(), time.Minute(), time.Second());
        file.Write(stamp);
        file.Write(aLine);
        file.Write(_L8("\r\n"));
        file.Close();
        }
    fs.Close();
    }

void Trace(const char* aText, TInt aValue)
    {
    TBuf8<160> line;
    line.Copy(TPtrC8(reinterpret_cast<const TUint8*>(aText)).Left(120));
    line.AppendFormat(_L8(" %d"), aValue);
    RDebug::RawPrint(line);
    Write(line);
    }

void TraceLoaded()
    {
    TFileName name;
    TBuf8<2 * KMaxFileName + 40> line;
    line.Copy(RProcess().FileName());
    line.AppendFormat(_L8(" [%08x] has "), RProcess().SecureId().iId);
    Dll::FileName(name);
    line.Append(name);
    Write(line);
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
    Write(line);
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
    Write(line);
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
        path.Append(EngineName());
        TraceModule(path);
        }
    TraceModule(_L("z:\\sys\\bin\\browserengine.dll"));
    }
