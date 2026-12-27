#include "BrowserProfiler.h"

#include "BrowserLog.h"

#include <e32base.h>
#include <e32std.h>
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

// JavaScriptCore's (jit/ExecutableAllocator.h), whose headers the browser
// does not otherwise include.
namespace JSC {
void* startOfFixedExecutableMemoryPoolImpl();
void* endOfFixedExecutableMemoryPoolImpl();
}

namespace {

// What a table entry counts, in the low bits of its key.
enum Kind : uint32_t {
    Image = 0, // The program counter, in this executable.
    Jit = 1, // In JIT code, by 4 KB.
    Foreign = 2, // In a system library or the kernel's user-side stubs.
    ForeignCaller = 3, // Who in this executable called the code of a Foreign sample.
};

struct Entry {
    uint32_t key;
    uint32_t count;
};

const unsigned KTableBits = 16;
const unsigned KTableSize = 1 << KTableBits;
const unsigned KBucketShift = 4;
const TInt KPeriodMicroseconds = 5000;
const unsigned KMaximumSamples = 10 * 60 * 200;
const unsigned KSamplesPerWrite = 60 * 200;
// Also after a page has settled: five seconds of waiting.
const unsigned KSamplesPerSettledWrite = 5 * 200;
const unsigned KSettledPeriods = 5 * 200;
// A page that keeps animating never settles.
const unsigned KPeriodsPerWrite = 30 * 200;
// Where the ROM is mapped on Symbian^3 and Belle.
const uint32_t KRomBase = 0x80000000;
const uint32_t KRomEnd = 0x90000000;
const uint32_t KRamCodeBase = 0x70000000;

// Who made each system call a sample waits in or returns from.
const unsigned KCallTableSize = 4096;
const unsigned KCallBits = 9;
const unsigned KFastCall = 0x100;
const uint32_t KNoCaller = 0x3fffff;

Entry* table;
Entry* sorted;
Entry* callTable;
unsigned callsDropped;
unsigned samplesWritten;
unsigned tableUsed;
unsigned samplesBusy;
unsigned samplesIdle;
unsigned samplesDropped;
unsigned samplesFailed;
unsigned kindCounts[4];
uintptr_t imageBase;
uintptr_t imageEnd;
uintptr_t stackBound;
uintptr_t stackOrigin;
TThreadId uiThreadId;
volatile bool stopRequested;
volatile bool stopped;

void count(uint32_t key)
{
    uint32_t index = (key * 2654435761u) >> (32 - KTableBits);
    for (unsigned probes = 0; probes < 64; ++probes, index = (index + 1) & (KTableSize - 1)) {
        Entry& entry = table[index];
        if (entry.key == key) {
            ++entry.count;
            return;
        }
        if (!entry.count) {
            entry.key = key;
            entry.count = 1;
            ++tableUsed;
            return;
        }
    }
    ++samplesDropped;
}

bool isInImage(uintptr_t address)
{
    return address >= imageBase && address < imageEnd;
}

// An import stub: add ip, pc, #a; add ip, ip, #b; ldr pc, [ip, #c]!
bool isImportStub(uintptr_t address)
{
    if (address & 3 || !isInImage(address) || address + 12 > imageEnd)
        return false;
    auto* code = reinterpret_cast<const uint32_t*>(address);
    return (code[0] & 0xfffff000) == 0xe28fc000
        && (code[1] & 0xfffff000) == 0xe28cc000
        && (code[2] & 0xfffff000) == 0xe5bcf000;
}

// Whether returnAddress follows a call that leaves this executable: bl to an
// import stub or blx through a register (Skia reaches GL by pointer). Stale
// returns from calls between our own functions don't qualify.
bool isCallOut(uintptr_t returnAddress)
{
    if (returnAddress & 3 || !isInImage(returnAddress) || returnAddress - 4 < imageBase)
        return false;
    uintptr_t site = returnAddress - 4;
    uint32_t instruction = *reinterpret_cast<const uint32_t*>(site);
    if ((instruction & 0x0ffffff0) == 0x012fff30)
        return true;
    if ((instruction & 0x0f000000) != 0x0b000000 || (instruction >> 28) == 0xf)
        return false;
    int32_t offset = static_cast<int32_t>(instruction << 8) >> 6;
    return isImportStub(site + 8 + offset);
}

// The return address into this executable nearest the top of the stack that
// follows a call out of it. Driver requests sit under deep Skia frames.
uintptr_t callerInImage(uintptr_t lr, uintptr_t sp)
{
    if (isCallOut(lr))
        return lr;
    if (sp & 3 || sp < stackBound || sp >= stackOrigin)
        return 0;
    auto* words = reinterpret_cast<const uint32_t*>(sp);
    unsigned count = (stackOrigin - sp) / sizeof(uint32_t);
    if (count > 1024)
        count = 1024;
    for (unsigned i = 0; i < count; ++i) {
        if (isCallOut(words[i]))
            return words[i];
    }
    return 0;
}

// Which system code a blocking call was made from: the link register, then
// the nearest words of the stack that point into the ROM.
const unsigned KWaitTableSize = 2048;
const unsigned KWaitDepths = 4;
Entry* waitTable;

void countWait(unsigned kind, unsigned depth, uint32_t address)
{
    uint32_t key = address >> KBucketShift << 4 | depth << 2 | kind;
    uint32_t index = (key * 2654435761u) >> 21;
    for (unsigned probes = 0; probes < 64; ++probes, index = (index + 1) & (KWaitTableSize - 1)) {
        Entry& entry = waitTable[index];
        if (entry.count && entry.key != key)
            continue;
        entry.key = key;
        ++entry.count;
        return;
    }
}

void countWaitChain(int call, uintptr_t lr, uintptr_t sp)
{
    unsigned kind;
    if (call == 0x13 || call == 0x14)
        kind = 0;
    else if (call == 0x21 || call == 0x22)
        kind = 1;
    else if (call == 0x4f)
        kind = 2;
    else
        return;
    unsigned depth = 0;
    if (lr >= KRomBase && lr < KRomEnd)
        countWait(kind, depth++, lr);
    if (sp & 3 || sp < stackBound || sp >= stackOrigin)
        return;
    auto* words = reinterpret_cast<const uint32_t*>(sp);
    unsigned count = (stackOrigin - sp) / sizeof(uint32_t);
    if (count > 256)
        count = 256;
    // Above the link register only callers outside the ROM are kept: they name who took the lock.
    depth = 1;
    for (unsigned i = 0; i < count && depth < KWaitDepths; ++i) {
        if ((words[i] >= KRamCodeBase && words[i] < KRomBase) || isInImage(words[i]))
            countWait(kind, depth++, words[i]);
    }
}

void countCall(uint32_t key)
{
    uint32_t index = (key * 2654435761u) >> 20;
    for (unsigned probes = 0; probes < 64; ++probes, index = (index + 1) & (KCallTableSize - 1)) {
        Entry& entry = callTable[index];
        if (entry.count && entry.key != key)
            continue;
        entry.key = key;
        ++entry.count;
        return;
    }
    ++callsDropped;
}

// The executive call a program counter in the ROM returns from, in
// KCallBits bits, or -1.
int systemCall(uintptr_t pc, uint32_t flags)
{
    const uint32_t thumbState = 0x20;
    if (pc < KRomBase + 4 || pc >= KRomEnd || pc & 3 || flags & thumbState)
        return -1;
    uint32_t instruction = *reinterpret_cast<const uint32_t*>(pc - 4);
    if (instruction >> 24 != 0xef)
        return -1;
    return instruction & 0x800000 ? KFastCall | (instruction & 0xff) : instruction & 0xff;
}

void sample(RThread& thread)
{
    // TArmRegSet: r0-r15, then the flags.
    uint32_t registers[32];
    TPtr8 context(reinterpret_cast<TUint8*>(registers), 0, sizeof(registers));
    thread.Context(context);
    if (context.Length() < static_cast<TInt>(16 * sizeof(uint32_t))) {
        ++samplesFailed;
        return;
    }
    uintptr_t pc = registers[15];
    uintptr_t lr = registers[14];
    auto jitStart = reinterpret_cast<uintptr_t>(JSC::startOfFixedExecutableMemoryPoolImpl());
    auto jitEnd = reinterpret_cast<uintptr_t>(JSC::endOfFixedExecutableMemoryPoolImpl());
    ++samplesBusy;
    if (isInImage(pc)) {
        ++kindCounts[Image];
        count(((pc - imageBase) >> KBucketShift << 2) | Image);
    } else if (pc >= jitStart && pc < jitEnd) {
        ++kindCounts[Jit];
        count(((pc - jitStart) >> 12 << 2) | Jit);
    } else {
        ++kindCounts[Foreign];
        count((pc >> KBucketShift << 2) | Foreign);
        uintptr_t caller = callerInImage(lr, registers[13]);
        if (caller) {
            ++kindCounts[ForeignCaller];
            count(((caller - imageBase) >> KBucketShift << 2) | ForeignCaller);
        }
        bool hasFlags = context.Length() >= static_cast<TInt>(17 * sizeof(uint32_t));
        int call = systemCall(pc, hasFlags ? registers[16] : 0);
        if (call >= 0)
            countWaitChain(call, lr, registers[13]);
        if (call >= 0)
            countCall((caller ? (caller - imageBase) >> KBucketShift : KNoCaller) << KCallBits | call);
    }
}

int compareEntries(const void* a, const void* b)
{
    uint32_t left = static_cast<const Entry*>(a)->count;
    uint32_t right = static_cast<const Entry*>(b)->count;
    return left < right ? 1 : left > right ? -1 : 0;
}

int compareKeys(const void* a, const void* b)
{
    uint32_t left = static_cast<const Entry*>(a)->key;
    uint32_t right = static_cast<const Entry*>(b)->key;
    return left < right ? -1 : left > right ? 1 : 0;
}

struct LineWriter {
    char line[480];
    int used { 0 };
    unsigned written { 0 };

    void add(char kind, unsigned offset, unsigned count)
    {
        used += snprintf(line + used, sizeof(line) - used, " %c:%x:%u", kind, offset, count);
        ++written;
        if (used > 440)
            flush();
    }

    void flush()
    {
        if (used)
            BrowserLog("profile:%s", line);
        used = 0;
    }
};

// The instructions around the system addresses with most samples: in the ROM
// they tell a system call's number or a copy loop, which no symbol does.
void writeSystemCode()
{
    unsigned lines = 0;
    for (unsigned i = 0; i < KTableSize && sorted[i].count && lines < 16; ++i) {
        uint32_t key = sorted[i].key;
        uint32_t address = key >> 2 << KBucketShift;
        if ((key & 3) != Foreign || address < KRomBase || address >= KRomEnd)
            continue;
        const uint32_t* code = reinterpret_cast<const uint32_t*>(address - 16);
        BrowserLog("profile: code %x: %08x %08x %08x %08x %08x %08x %08x %08x %08x %08x", address - 16,
            code[0], code[1], code[2], code[3], code[4], code[5], code[6], code[7], code[8], code[9]);
        ++lines;
    }
}

// "kind:depth:address:count" for mutex (0), semaphore (1) and server request
// (2) samples, then where the libraries that could hold those addresses are.
void writeWaits()
{
    qsort(waitTable, KWaitTableSize, sizeof(Entry), compareEntries);
    char line[480];
    int used = 0;
    for (unsigned i = 0; i < 120 && waitTable[i].count; ++i) {
        uint32_t key = waitTable[i].key;
        used += snprintf(line + used, sizeof(line) - used, " %u:%u:%x:%u", key & 3, key >> 2 & 3, key >> 4 << KBucketShift, waitTable[i].count);
        if (used > 440) {
            BrowserLog("profile-wait:%s", line);
            used = 0;
        }
    }
    if (used)
        BrowserLog("profile-wait:%s", line);
    _LIT(KNames, "euser libc libm libpthread libdl backend libstdcpp libGLESv2 libEGL efsrv estor ws32 fbscli gdi bitgdi hal esock insock charconv sgresource surfaceupdateclient drtaeabi dfpaeabi");
    TLex names(KNames);
    used = 0;
    while (!names.Eos()) {
        TPtrC name = names.NextToken();
        if (!name.Length())
            break;
        RLibrary library;
        if (library.Load(name) != KErrNone)
            continue;
        TBuf8<32> narrow;
        narrow.Copy(name);
        used += snprintf(line + used, sizeof(line) - used, " %.*s=%x", narrow.Length(), narrow.Ptr(), reinterpret_cast<unsigned>(library.Lookup(1)));
        library.Close();
        if (used > 440) {
            BrowserLog("profile-dll:%s", line);
            used = 0;
        }
    }
    if (used)
        BrowserLog("profile-dll:%s", line);
}

// "x:call:offset:count": the samples in executive call `call` (fast ones from
// 0x100) made from the code at `offset` of this executable, or from none found.
void writeSystemCalls()
{
    qsort(callTable, KCallTableSize, sizeof(Entry), compareEntries);
    char line[480];
    int used = 0;
    for (unsigned i = 0; i < 240 && callTable[i].count; ++i) {
        uint32_t key = callTable[i].key;
        uint32_t caller = key >> KCallBits;
        used += snprintf(line + used, sizeof(line) - used, " x:%x:%x:%u", key & ((1 << KCallBits) - 1),
            caller == KNoCaller ? 0xffffffffu : caller << KBucketShift, callTable[i].count);
        if (used > 440) {
            BrowserLog("profile:%s", line);
            used = 0;
        }
    }
    if (used)
        BrowserLog("profile:%s", line);
    if (callsDropped)
        BrowserLog("profile: %u system call samples dropped", callsDropped);
}

// Writes every sample so far; a later profile in the log replaces this one.
// "kind:offset:count", most samples first. Unless complete, the many
// addresses with one sample each are counted by 4 KB, in capitals.
void write(bool complete)
{
    samplesWritten = samplesBusy + samplesFailed;
    BrowserLog("profile: samples busy=%u idle=%u image=%u jit=%u foreign=%u foreign-caller=%u dropped=%u failed=%u buckets=%u",
        samplesBusy, samplesIdle, kindCounts[Image], kindCounts[Jit], kindCounts[Foreign], kindCounts[ForeignCaller],
        samplesDropped, samplesFailed, tableUsed);
    memcpy(sorted, table, KTableSize * sizeof(Entry));
    qsort(sorted, KTableSize, sizeof(Entry), compareEntries);
    static const char kinds[] = "ijfc";
    static const char pageKinds[] = "IJFC";
    LineWriter writer;
    unsigned i = 0;
    for (; i < KTableSize && sorted[i].count >= (complete ? 1u : 2u); ++i) {
        uint32_t key = sorted[i].key;
        unsigned shift = (key & 3) == Jit ? 12 : KBucketShift;
        writer.add(kinds[key & 3], key >> 2 << shift, sorted[i].count);
    }
    unsigned first = i;
    for (; i < KTableSize && sorted[i].count; ++i) {
        uint32_t key = sorted[i].key;
        unsigned shift = (key & 3) == Jit ? 0 : 12 - KBucketShift;
        sorted[i].key = (key >> 2 >> shift << 2) | (key & 3);
    }
    qsort(sorted + first, i - first, sizeof(Entry), compareKeys);
    for (unsigned j = first; j < i;) {
        unsigned count = 0;
        uint32_t key = sorted[j].key;
        for (; j < i && sorted[j].key == key; ++j)
            count += sorted[j].count;
        writer.add(pageKinds[key & 3], key >> 2 << 12, count);
    }
    writer.flush();
    if (complete) {
        writeSystemCode();
        writeSystemCalls();
        writeWaits();
    }
    BrowserLog("profile: end, %u counts written", writer.written);
}

void* sampler(void*)
{
    RThread().SetPriority(EPriorityAbsoluteHigh);
    RThread thread;
    if (thread.Open(uiThreadId) != KErrNone) {
        stopped = true;
        return nullptr;
    }
    TTimeIntervalMicroSeconds lastCpu(0);
    bool hasCpuTime = thread.GetCpuTime(lastCpu) == KErrNone;
    unsigned idlePeriods = 0;
    unsigned periodsSinceWrite = 0;
    auto writeSoFar = [&] {
        periodsSinceWrite = 0;
        RThread().SetPriority(EPriorityNormal);
        write(false);
        RThread().SetPriority(EPriorityAbsoluteHigh);
        thread.GetCpuTime(lastCpu);
    };
    while (!stopRequested && samplesBusy + samplesFailed < KMaximumSamples) {
        User::AfterHighRes(KPeriodMicroseconds);
        ++periodsSinceWrite;
        if (hasCpuTime) {
            // A thread that did not run since the last sample is waiting.
            TTimeIntervalMicroSeconds cpu(0);
            thread.GetCpuTime(cpu);
            bool ran = cpu.Int64() - lastCpu.Int64() >= KPeriodMicroseconds / 4;
            lastCpu = cpu;
            if (!ran) {
                ++samplesIdle;
                if (++idlePeriods == KSettledPeriods && samplesBusy + samplesFailed - samplesWritten >= KSamplesPerSettledWrite)
                    writeSoFar();
                continue;
            }
            // A blinking caret or a ping is no activity.
            idlePeriods = idlePeriods > 4 ? idlePeriods - 4 : 0;
        }
        sample(thread);
        // Also while running, as not every exit comes through
        // BrowserProfilerDump. At the UI thread's priority, as it takes a
        // while.
        unsigned newSamples = samplesBusy + samplesFailed - samplesWritten;
        if (newSamples >= KSamplesPerWrite || (periodsSinceWrite >= KPeriodsPerWrite && newSamples >= KSamplesPerSettledWrite))
            writeSoFar();
    }
    thread.Close();
    stopped = true;
    return nullptr;
}

} // namespace

void BrowserProfilerStart()
{
    if (table)
        return;
    TModuleMemoryInfo info;
    if (RProcess().GetMemoryInfo(info) != KErrNone)
        return;
    imageBase = info.iCodeBase;
    imageEnd = imageBase + info.iCodeSize;
    table = static_cast<Entry*>(calloc(KTableSize, sizeof(Entry)));
    sorted = static_cast<Entry*>(calloc(KTableSize, sizeof(Entry)));
    callTable = static_cast<Entry*>(calloc(KCallTableSize, sizeof(Entry)));
    waitTable = static_cast<Entry*>(calloc(KWaitTableSize, sizeof(Entry)));
    if (!table || !sorted || !callTable || !waitTable) {
        free(waitTable);
        free(table);
        free(sorted);
        free(callTable);
        table = nullptr;
        return;
    }
    uiThreadId = RThread().Id();
    TThreadStackInfo stack;
    if (RThread().StackInfo(stack) == KErrNone) {
        stackBound = stack.iLimit;
        stackOrigin = stack.iBase;
    }
    BrowserLog("profile: sampling the UI thread every %d ms, image 0x%08x+0x%x",
        static_cast<int>(KPeriodMicroseconds / 1000), static_cast<unsigned>(imageBase), static_cast<unsigned>(info.iCodeSize));

    pthread_attr_t attributes;
    pthread_attr_init(&attributes);
    pthread_attr_setstacksize(&attributes, 16 * 1024);
    pthread_t thread;
    if (pthread_create(&thread, &attributes, sampler, nullptr))
        stopped = true;
    else
        pthread_detach(thread);
    pthread_attr_destroy(&attributes);
}

void BrowserProfilerDump()
{
    if (!table)
        return;
    stopRequested = true;
    for (int waits = 0; !stopped && waits < 400; ++waits)
        User::AfterHighRes(KPeriodMicroseconds);
    if (!stopped)
        return;
    write(true);
    free(table);
    free(sorted);
    free(waitTable);
    free(callTable);
    table = nullptr;
}
