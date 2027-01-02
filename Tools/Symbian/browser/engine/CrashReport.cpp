#include "CrashReport.h"

#include <e32std.h>
#include <f32file.h>

extern "C" const TUint8 symbian_build_id[8];

// WTF's (wtf/symbian/SymbianSystem.h), whose headers the browser does not include.
namespace WTF::SymbianSystem {
void enterProcessAgainOnFaults();
}

namespace {

// What the kernel puts on the stack of a thread before it enters the process
// again (kernel/eka/euser/epoc/arm/uc_exe.cia).
struct TFault {
    TUint32 iType;
    TUint32 iCode;
    TUint32 iAddress;
    TUint32 iStatus;
    TUint32 iCpsr;
    TUint32 iRegisters[16];
};

const TInt KMaximumFileSize = 64 * 1024;
const TInt KStackWords = 4096;
const TInt KMaximumCallers = 48;
const TInt KMaximumForeign = 12;
const TInt KCodeWords = 4;
// Where libraries run, of the ROM and of the drives.
const TUint32 KLibraryCode = 0x70000000;
const TUint32 KLibraryCodeEnd = 0x90000000;

TFileName path;
TUint32 imageBase;
TUint32 imageSize;
TBool reporting;

// The thread may hold the locks of the heap and of stdio: take neither.
class TReport {
public:
    TInt Open()
    {
        TInt error = iFs.Connect();
        if (error != KErrNone)
            return error;
        TEntry entry;
        if (iFs.Entry(path, entry) == KErrNone && entry.iSize < KMaximumFileSize)
            error = iFile.Open(iFs, path, EFileWrite | EFileShareAny);
        else
            error = iFile.Replace(iFs, path, EFileWrite | EFileShareAny);
        TInt end = 0;
        return error == KErrNone ? iFile.Seek(ESeekEnd, end) : error;
    }
    void Write()
    {
        iLine.Append('\n');
        iFile.Write(iLine);
        iLine.Zero();
    }
    // Each line reaches the file even if the next one faults.
    void Flush() { iFile.Flush(); }

    TBuf8<256> iLine;

private:
    RFs iFs;
    RFile iFile;
};

TBool IsInImage(TUint32 aAddress) { return aAddress - imageBase < imageSize; }
TBool IsInLibrary(TUint32 aAddress) { return aAddress >= KLibraryCode && aAddress < KLibraryCodeEnd && !IsInImage(aAddress); }

// Whether the code before a return address calls: bl or blx, ARM or Thumb.
TBool FollowsCall(TUint32 aAddress)
{
    if (aAddress & 1) {
        const TUint16* code = reinterpret_cast<const TUint16*>(aAddress - 1);
        return (code[-1] & 0xff87) == 0x4780 || ((code[-1] & 0xe800) >= 0xe800 && (code[-2] & 0xf800) == 0xf000);
    }
    if (aAddress & 3)
        return EFalse;
    const TUint32 call = reinterpret_cast<const TUint32*>(aAddress)[-1];
    return (call & 0x0f000000) == 0x0b000000 || (call & 0x0ffffff0) == 0x012fff30;
}

// An offset in the engine, or an address with code to find its library by.
void AppendAddress(TDes8& aLine, TUint32 aAddress)
{
    if (IsInImage(aAddress)) {
        aLine.AppendFormat(_L8(" +%x"), aAddress - imageBase);
        return;
    }
    aLine.AppendFormat(_L8(" %08x"), aAddress);
    if (!IsInLibrary(aAddress))
        return;
    const TUint32* code = reinterpret_cast<const TUint32*>(aAddress & ~3);
    for (TInt i = 0; i < KCodeWords; ++i)
        aLine.AppendFormat(i ? _L8(",%08x") : _L8("=%08x"), code[i]);
}

void WriteStack(TReport& aReport, TUint32 aStack)
{
    TThreadStackInfo stack;
    if (RThread().StackInfo(stack) != KErrNone || (aStack & 3) || aStack < stack.iLimit || aStack >= stack.iBase) {
        aReport.iLine.Append(_L8("the stack pointer is outside of the stack"));
        aReport.Write();
        return;
    }
    const TUint32* words = reinterpret_cast<const TUint32*>(aStack);
    const TInt count = Min<TInt>((stack.iBase - aStack) / 4, KStackWords);
    TInt callers = 0;
    TInt foreign = 0;
    aReport.iLine.Format(_L8("stack %u of %u:"), stack.iBase - aStack, stack.iBase - stack.iLimit);
    for (TInt i = 0; i < count && callers < KMaximumCallers; ++i) {
        const TUint32 word = words[i];
        const TBool library = IsInLibrary(word) && foreign < KMaximumForeign;
        if ((!IsInImage(word) && !library) || word - imageBase < 8 || !FollowsCall(word))
            continue;
        foreign += library;
        ++callers;
        AppendAddress(aReport.iLine, word);
        if (aReport.iLine.Length() > 180) {
            aReport.Write();
            aReport.Flush();
        }
    }
    aReport.Write();
}

void WriteReport(const TFault& aFault)
{
    TReport report;
    if (report.Open() != KErrNone)
        return;
    TTime now;
    now.HomeTime();
    const TDateTime time = now.DateTime();
    report.iLine.Format(_L8("fault %04d-%02d-%02d %02d:%02d:%02d build "), time.Year(), time.Month() + 1, time.Day() + 1,
        time.Hour(), time.Minute(), time.Second());
    for (TInt i = 0; i < 8; ++i)
        report.iLine.AppendFormat(_L8("%02x"), symbian_build_id[i]);
    // log.txt names the thread with this number.
    report.iLine.AppendFormat(_L8(" thread #%u"), static_cast<TUint>(RThread().Id()));
    report.Write();

    report.iLine.Format(_L8("exception %u code %u address %08x status %x cpsr %08x"), aFault.iType, aFault.iCode,
        aFault.iAddress, aFault.iStatus, aFault.iCpsr);
    report.Write();
    for (TInt i = 0; i < 16; ++i)
        report.iLine.AppendFormat(_L8("r%d=%08x "), i, aFault.iRegisters[i]);
    report.Write();
    report.Flush();

    report.iLine.Append(_L8("lr"));
    AppendAddress(report.iLine, aFault.iRegisters[14]);
    report.Write();
    // Last of the two: a jump to a wrong address faults again here.
    report.iLine.Append(_L8("pc"));
    AppendAddress(report.iLine, aFault.iRegisters[15]);
    report.Write();
    report.Flush();
    WriteStack(report, aFault.iRegisters[13]);
    report.Flush();
}

} // namespace

// The SDK's entry calls it, on the stack of the thread; returning runs the instruction again.
extern "C" void __wrap_SymbianHandleException(const TFault* aFault)
{
    if (!__atomic_exchange_n(&reporting, ETrue, __ATOMIC_SEQ_CST))
        WriteReport(*aFault);
    RProcess().Panic(_L("KERN-EXEC"), 3);
}

void CrashReportStart(const char* aDirectory)
{
    path.Copy(TPtrC8(reinterpret_cast<const TUint8*>(aDirectory)));
    for (TInt i = 0; i < path.Length(); ++i) {
        if (path[i] == '/')
            path[i] = '\\';
    }
    path.Append(_L("\\crash.txt"));
    TModuleMemoryInfo info;
    if (RProcess().GetMemoryInfo(info) != KErrNone)
        return;
    imageBase = info.iCodeBase;
    imageSize = info.iCodeSize;
    WTF::SymbianSystem::enterProcessAgainOnFaults();
}
