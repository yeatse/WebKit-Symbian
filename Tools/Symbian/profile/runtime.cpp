// Writes the counters of an instrumented engine. Create
// C:\Data\brwebkit-profile.request while it runs; the file is gone and
// C:\Data\brwebkit.profraw is there when the counters are written.
#include <e32std.h>
#include <f32file.h>

extern "C" {
#include "InstrProfiling.h"
#include "InstrProfilingInternal.h"
// The compiler asks for this one, so that the runtime gets linked.
extern int __llvm_profile_runtime;
int __llvm_profile_runtime = 0;
}

// Sections that this build does not have.
asm(".macro empty_section name\n"
    ".global __start___llvm_\\name, __stop___llvm_\\name\n"
    ".hidden __start___llvm_\\name, __stop___llvm_\\name\n"
    ".type __start___llvm_\\name, %object\n .size __start___llvm_\\name, 8\n"
    ".type __stop___llvm_\\name, %object\n .size __stop___llvm_\\name, 8\n"
    "__start___llvm_\\name:\n __stop___llvm_\\name:\n"
    ".endm\n"
    ".pushsection .data\n .balign 8\n"
    "empty_section prf_bits\n empty_section prf_vns\n empty_section prf_vtab\n"
    ".popsection\n");

namespace {

_LIT(KRequest, "C:\\Data\\brwebkit-profile.request");
_LIT(KPartial, "C:\\Data\\brwebkit.partial");
_LIT(KProfile, "C:\\Data\\brwebkit.profraw");

uint32_t Write(ProfDataWriter* aWriter, ProfDataIOVec* aParts, uint32_t aCount)
{
    RFile& file = *static_cast<RFile*>(aWriter->WriterCtx);
    static const TUint8 zeros[64] = { 0 };
    for (uint32_t i = 0; i < aCount; ++i) {
        const TUint8* data = static_cast<const TUint8*>(aParts[i].Data);
        TInt left = aParts[i].ElmSize * aParts[i].NumElm;
        while (left > 0) {
            const TInt size = Min(left, data ? 0x40000 : TInt(sizeof(zeros)));
            if (file.Write(TPtrC8(data ? data : zeros, size)) != KErrNone)
                return 1;
            if (data)
                data += size;
            left -= size;
        }
    }
    return 0;
}

TInt WaitForRequests(TAny*)
{
    RFs fs;
    TInt error = fs.Connect();
    TEntry entry;
    for (; error == KErrNone; User::After(500000)) {
        if (fs.Entry(KRequest, entry) != KErrNone)
            continue;
        RFile file;
        if (file.Replace(fs, KPartial, EFileWrite) != KErrNone)
            continue;
        ProfDataWriter writer;
        writer.Write = Write;
        writer.WriterCtx = &file;
        const TInt failed = lprofWriteData(&writer, 0, 0);
        file.Close();
        fs.Delete(KProfile);
        if (!failed)
            fs.Rename(KPartial, KProfile);
        fs.Delete(KRequest);
    }
    return error;
}

struct Starter {
    Starter()
    {
        RThread thread;
        if (thread.Create(KNullDesC, WaitForRequests, 0x4000, 0, 0) != KErrNone)
            return;
        thread.SetPriority(EPriorityMuchMore);
        thread.Resume();
        thread.Close();
    }
} gStarter;

} // namespace
