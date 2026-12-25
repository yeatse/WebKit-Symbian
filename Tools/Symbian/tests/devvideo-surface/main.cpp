/*
 * Copyright (C) 2026 The symbian-webkit authors.
 *
 * Redistribution and use in source and binary forms, with or without
 * modification, are permitted provided that the following conditions
 * are met:
 * 1. Redistributions of source code must retain the above copyright
 *    notice, this list of conditions and the following disclaimer.
 * 2. Redistributions in binary form must reproduce the above copyright
 *    notice, this list of conditions and the following disclaimer in the
 *    documentation and/or other materials provided with the distribution.
 *
 * THIS SOFTWARE IS PROVIDED BY THE AUTHORS ``AS IS'' AND ANY EXPRESS OR
 * IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE IMPLIED WARRANTIES
 * OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE ARE DISCLAIMED.
 * IN NO EVENT SHALL THE AUTHORS BE LIABLE FOR ANY DIRECT, INDIRECT,
 * INCIDENTAL, SPECIAL, EXEMPLARY, OR CONSEQUENTIAL DAMAGES (INCLUDING, BUT
 * NOT LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES; LOSS OF USE,
 * DATA, OR PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND ON ANY
 * THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT
 * (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE OF
 * THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.
 */

// Plays H.264 elementary streams through CVideoSurfaceSink, each three times
// in a row, and logs the picture counters to c:\data\devvideosurface.txt.

#include "VideoSurfaceSink.h"

#include <e32std.h>
#include <ecom/ecom.h>
#include <f32file.h>
#include <hal.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

namespace {

FILE* gLog;
void Log(const char* format, ...) __attribute__((format(printf, 1, 2)));
void Log(const char* format, ...)
{
    va_list args;
    va_start(args, format);
    vfprintf(gLog, format, args);
    va_end(args);
    fflush(gLog);
}

TInt gCounterFrequency = 1000;
const char* volatile gPhase = "";

const TUid kDecoder = { 0x10204c21 };
const TUid kPostProcessors[] = { { 0x10273417 }, { 0x2003162a } };
const TInt kLoops = 3;
const TInt kFrameMicroseconds = 33333;
// Displayed pictures not advancing for this long ends the stream.
const TInt kStallMicroseconds = 3000000;

// Access units split at their delimiters, with "dts pts" per unit from <stream>.ts.
struct Stream {
    TUint8* data { nullptr };
    TInt size { 0 };
    RArray<TInt> starts;
    RArray<TInt64> dts;
    RArray<TInt64> pts;
    TInt64 duration { 0 };

    TInt Units() const { return starts.Count(); }
    TPtrC8 Unit(TInt i) const
    {
        TInt end = i + 1 < starts.Count() ? starts[i + 1] : size;
        return TPtrC8(data + starts[i], end - starts[i]);
    }
    ~Stream()
    {
        User::Free(data);
        starts.Close();
        dts.Close();
        pts.Close();
    }
};

HBufC8* ReadFileL(RFs& fs, const TDesC& path)
{
    RFile file;
    User::LeaveIfError(file.Open(fs, path, EFileRead | EFileShareReadersOnly));
    CleanupClosePushL(file);
    TInt size = 0;
    User::LeaveIfError(file.Size(size));
    HBufC8* buffer = HBufC8::NewLC(size);
    TPtr8 data = buffer->Des();
    User::LeaveIfError(file.Read(data, size));
    CleanupStack::Pop(buffer);
    CleanupStack::PopAndDestroy(&file);
    return buffer;
}

void LoadL(RFs& fs, const TDesC& path, Stream& stream)
{
    HBufC8* data = ReadFileL(fs, path);
    stream.size = data->Length();
    stream.data = static_cast<TUint8*>(User::AllocL(stream.size));
    Mem::Copy(stream.data, data->Ptr(), stream.size);
    User::Free(data);
    bool first = true;
    for (TInt i = 0; i + 4 < stream.size; ++i) {
        const TUint8* p = stream.data + i;
        if (p[0] || p[1])
            continue;
        TInt length = p[2] == 1 ? 3 : !p[2] && p[3] == 1 ? 4 : 0;
        if (!length || (p[length] & 0x1f) != 9)
            continue;
        stream.starts.AppendL(first ? 0 : i);
        first = false;
        i += length;
    }
    TFileName name(path);
    name.Append(_L(".ts"));
    HBufC8* text = ReadFileL(fs, name);
    TLex8 lex(*text);
    TInt64 dts, pts;
    while (lex.Val(dts) == KErrNone) {
        lex.SkipSpace();
        if (lex.Val(pts) != KErrNone)
            break;
        lex.SkipSpace();
        stream.dts.AppendL(dts);
        stream.pts.AppendL(pts);
        stream.duration = Max(stream.duration, pts + kFrameMicroseconds);
    }
    User::Free(text);
    if (!stream.Units() || stream.pts.Count() != stream.Units())
        User::Leave(KErrCorrupt);
}

struct Job {
    TFileName path;
    char label[48];
};

class CPlayback : public CBase, public MVideoSurfaceSinkObserver {
public:
    static void operator delete(TAny* pointer) noexcept { User::Free(pointer); }
    static void operator delete(TAny* pointer, TLeave) noexcept { User::Free(pointer); }

    CPlayback(const Stream& stream, RWsSession& ws, CWsScreenDevice& screen, RWindow& window)
        : iStream(stream)
        , iWs(ws)
        , iScreen(screen)
        , iWindow(window)
    {
    }

    ~CPlayback()
    {
        CBase::Delete(iTicker);
        CBase::Delete(iSink);
    }

    // Returns false when the post-processor cannot be set up, to try the next one.
    bool RunL(TUid postProcessor)
    {
        Log("  post-processor 0x%08x\n", static_cast<unsigned>(postProcessor.iUid));
        gPhase = "CVideoSurfaceSink::NewL";
        iSink = CVideoSurfaceSink::NewL(*this, iWs, iScreen, iWindow);
        iStart = User::FastCounter();
        gPhase = "InitializeL";
        TRAPD(error, iSink->InitializeL(_L8("video/H264"), kDecoder, postProcessor));
        if (error) {
            Log("    %s left %d\n", iSink->FailedStep(), error);
            return false;
        }
        gPhase = "initializing";
        iTicker = CPeriodic::NewL(CActive::EPriorityStandard);
        iTicker->Start(500000, 500000, TCallBack(TickCallback, this));
        // Initialize can complete, and fail, before returning.
        if (!iStopped) {
            iSchedulerRunning = true;
            CActiveScheduler::Start();
        }
        if (iInitError) {
            Log("    Initialize %d after %d ms\n", iInitError, iInitMs);
            return false;
        }
        Report();
        return true;
    }

private:
    TInt Now() const { return static_cast<TInt>(TInt64(User::FastCounter() - iStart) * 1000 / gCounterFrequency); }

    void SinkInitialized(TInt error) override
    {
        iInitMs = Now();
        iInitError = error;
        if (error) {
            Stop();
            return;
        }
        Log("    initialized in %d ms\n", iInitMs);
        gPhase = "Start";
        iSink->Start();
        iStartMs = Now();
        gPhase = "playing";
        Feed();
    }

    void SinkWantsInput() override { Feed(); }

    void Feed()
    {
        const TInt total = iStream.Units() * kLoops;
        while (iWritten < total) {
            TInt unit = iWritten % iStream.Units();
            TInt64 offset = TInt64(iWritten / iStream.Units()) * iStream.duration;
            TBool written = EFalse;
            TRAPD(error, written = iSink->WriteL(iStream.Unit(unit), iStream.dts[unit] + offset,
                iStream.pts[unit] + offset));
            if (error) {
                Log("    WriteL %d at unit %d\n", error, iWritten);
                return Stop();
            }
            if (!written)
                return;
            ++iWritten;
        }
        if (!iInputEnded) {
            iInputEnded = true;
            iInputEndMs = Now();
            iSink->InputEnd();
        }
    }

    void SinkEnded() override
    {
        iEndMs = Now();
        Stop();
    }

    void SinkFailed(TInt error) override
    {
        iFatal = error;
        iFatalMs = Now();
        Stop();
    }

    static TInt TickCallback(TAny* self) { return static_cast<CPlayback*>(self)->Tick(); }
    TInt Tick()
    {
        if (!iStartMs) {
            if (iInitMs || Now() < 15000)
                return 1;
            Log("    no InitComplete in 15 s\n");
            Stop();
            return 0;
        }
        CMMFDevVideoPlay::TPictureCounters counters;
        iSink->GetPictureCounters(counters);
        // GetPictureCounters resets the counters.
        iDecoded += counters.iPicturesDecoded;
        iDisplayed += counters.iPicturesDisplayed;
        iSkipped += counters.iPicturesSkipped;
        if (iSamples < kSamples) {
            iSampleMs[iSamples] = Now() - iStartMs;
            iSampleClock[iSamples] = static_cast<TInt>(iSink->ClockTime() / 1000);
            iSampleDecoded[iSamples] = iDecoded;
            iSampleDisplayed[iSamples] = iDisplayed;
            ++iSamples;
        }
        if (iDisplayed != iLastDisplayed || iDecoded != iLastDecoded) {
            iLastDisplayed = iDisplayed;
            iLastDecoded = iDecoded;
            iLastProgressMs = Now();
        } else if (Now() - Max(iLastProgressMs, iStartMs) > kStallMicroseconds / 1000) {
            iStalled = true;
            Stop();
            return 0;
        }
        return 1;
    }

    void Stop()
    {
        if (iTicker)
            iTicker->Cancel();
        if (!iStopped) {
            iStopped = true;
            if (iSchedulerRunning)
                CActiveScheduler::Stop();
        }
    }

    void Report()
    {
        const TSurfaceId& surface = iSink->Surface();
        const TRect& crop = iSink->CropRect();
        Log("    %d surface events, surface %08x %08x %08x %08x, crop %d,%d %dx%d\n", iSink->SurfaceEvents(),
            static_cast<unsigned>(surface.iInternal[0]), static_cast<unsigned>(surface.iInternal[1]),
            static_cast<unsigned>(surface.iInternal[2]), static_cast<unsigned>(surface.iInternal[3]), crop.iTl.iX,
            crop.iTl.iY, crop.Width(), crop.Height());
        Log("    %d/%d units written, input end at %d ms; decoded %d, displayed %d, skipped %d of %d\n", iWritten,
            iStream.Units() * kLoops, iInputEnded ? iInputEndMs - iStartMs : -1, iDecoded, iDisplayed, iSkipped,
            iStream.Units() * kLoops);
        if (iEndMs)
            Log("    stream end at %d ms (%d ms of video)\n", iEndMs - iStartMs,
                static_cast<int>(iStream.duration * kLoops / 1000));
        if (iStalled)
            Log("    stalled: no progress since %d ms\n", iLastProgressMs - iStartMs);
        if (iFatal)
            Log("    fatal error %d at %d ms\n", iFatal, iFatalMs - iStartMs);
        Log("    ms/clock/decoded/displayed:");
        for (TInt i = 0; i < iSamples; ++i)
            Log(" %d/%d/%d/%d", iSampleMs[i], iSampleClock[i], iSampleDecoded[i], iSampleDisplayed[i]);
        Log("\n");
    }

    static const TInt kSamples = 64;
    const Stream& iStream;
    RWsSession& iWs;
    CWsScreenDevice& iScreen;
    RWindow& iWindow;
    CVideoSurfaceSink* iSink { nullptr };
    CPeriodic* iTicker { nullptr };
    TUint32 iStart { 0 };
    TInt iInitMs { 0 };
    TInt iInitError { 0 };
    TInt iStartMs { 0 };
    TInt iInputEndMs { 0 };
    TInt iEndMs { 0 };
    TInt iFatal { 0 };
    TInt iFatalMs { 0 };
    TInt iWritten { 0 };
    bool iInputEnded { false };
    bool iStalled { false };
    bool iStopped { false };
    bool iSchedulerRunning { false };
    TInt iDecoded { 0 };
    TInt iDisplayed { 0 };
    TInt iSkipped { 0 };
    TInt iLastDecoded { -1 };
    TInt iLastDisplayed { -1 };
    TInt iLastProgressMs { 0 };
    TInt iSamples { 0 };
    TInt iSampleMs[kSamples];
    TInt iSampleClock[kSamples];
    TInt iSampleDecoded[kSamples];
    TInt iSampleDisplayed[kSamples];
};

void RunJobL(const Job& job)
{
    RFs fs;
    User::LeaveIfError(fs.Connect());
    CleanupClosePushL(fs);
    Stream stream;
    gPhase = "loading";
    LoadL(fs, job.path, stream);
    Log("\n%s: %d units, %d ms\n", job.label, stream.Units(), static_cast<int>(stream.duration / 1000));
    gPhase = "RWsSession::Connect";
    RWsSession ws;
    User::LeaveIfError(ws.Connect());
    CleanupClosePushL(ws);
    CWsScreenDevice* screen = new (ELeave) CWsScreenDevice(ws);
    CleanupStack::PushL(screen);
    User::LeaveIfError(screen->Construct());
    RWindowGroup group(ws);
    User::LeaveIfError(group.Construct(reinterpret_cast<TUint32>(&group), EFalse));
    CleanupClosePushL(group);
    // In front of the shell that started the test; higher priorities need SwEvent.
    TInt front = group.SetOrdinalPositionErr(0, 750);
    if (front)
        front = group.SetOrdinalPositionErr(0, 10);
    Log("  window group in front: %d\n", front);
    RWindow window(ws);
    User::LeaveIfError(window.Construct(group, reinterpret_cast<TUint32>(&window)));
    CleanupClosePushL(window);
    window.SetExtent(TPoint(0, 0), screen->SizeInPixels());
    window.Activate();
    window.BeginRedraw();
    window.EndRedraw();
    ws.Flush();
    for (TUint i = 0; i < sizeof kPostProcessors / sizeof kPostProcessors[0]; ++i) {
        CPlayback* playback = new (ELeave) CPlayback(stream, ws, *screen, window);
        CleanupStack::PushL(playback);
        bool played = playback->RunL(kPostProcessors[i]);
        gPhase = "destroying the sink";
        CleanupStack::PopAndDestroy(playback);
        if (played)
            break;
    }
    CleanupStack::PopAndDestroy(&window);
    CleanupStack::PopAndDestroy(&group);
    CleanupStack::Pop(screen);
    CBase::Delete(screen);
    CleanupStack::PopAndDestroy(&ws);
    CleanupStack::PopAndDestroy(&fs);
    gPhase = "";
}

TInt JobThread(TAny* argument)
{
    CTrapCleanup* cleanup = CTrapCleanup::New();
    CActiveScheduler* scheduler = new CActiveScheduler;
    if (!cleanup || !scheduler)
        return KErrNoMemory;
    CActiveScheduler::Install(scheduler);
    TRAPD(error, RunJobL(*static_cast<Job*>(argument)));
    if (error)
        Log("  left with %d at %s\n", static_cast<int>(error), gPhase);
    CBase::Delete(scheduler);
    CBase::Delete(cleanup);
    REComSession::FinalClose();
    return error;
}

// Each stream runs in a thread with a heap of its own, killed if it hangs.
void RunJob(Job& job)
{
    static TInt serial;
    TBuf<24> name;
    name.Format(_L("surfacejob%d"), ++serial);
    RThread thread;
    TInt error = thread.Create(name, JobThread, 0x10000, 0x10000, 0x2000000, &job);
    if (error) {
        Log("\n%s: RThread::Create %d\n", job.label, error);
        return;
    }
    TRequestStatus exit;
    thread.Logon(exit);
    thread.Resume();
    RTimer timer;
    timer.CreateLocal();
    TRequestStatus timeout;
    timer.After(timeout, 60000000);
    User::WaitForRequest(exit, timeout);
    if (exit == KRequestPending) {
        Log("  stuck in %s: killed\n", gPhase);
        thread.Kill(KErrTimedOut);
        User::WaitForRequest(exit);
    } else {
        timer.Cancel();
        User::WaitForRequest(timeout);
        if (thread.ExitType() == EExitPanic) {
            TExitCategoryName exitCategory = thread.ExitCategory();
            TBuf8<32> category;
            category.Copy(exitCategory.Left(31));
            Log("  panicked %s %d at %s\n", reinterpret_cast<const char*>(category.PtrZ()),
                static_cast<int>(thread.ExitReason()), gPhase);
        }
    }
    timer.Close();
    thread.Close();
}

const char* const kStreams[] = {
    "avc-high-ipp-1280x720",
    "avc-main-640x360",
    "avc-high-1280x720",
    "avc-high-1920x1080",
    "avc-high-r0-1280x720",
};

} // namespace

// "devvideosurface <name>" plays only the streams whose names contain <name>.
int main()
{
    gLog = fopen("c:/data/devvideosurface.txt", "w");
    if (!gLog)
        return 1;
    HAL::Get(HALData::EFastCounterFrequency, gCounterFrequency);
    TBuf<48> filter;
    if (User::CommandLineLength() <= filter.MaxLength())
        User::CommandLine(filter);
    filter.Trim();
    Log("devvideosurface start\n");
    for (TUint i = 0; i < sizeof kStreams / sizeof kStreams[0]; ++i) {
        Job job;
        snprintf(job.label, sizeof job.label, "%s", kStreams[i]);
        TPtrC8 label(reinterpret_cast<const TUint8*>(job.label));
        job.path.Copy(_L("c:\\data\\devvideosurface\\"));
        TFileName name;
        name.Copy(label);
        if (filter.Length() && name.FindF(filter) < 0)
            continue;
        job.path.Append(name);
        job.path.Append(_L(".264"));
        RunJob(job);
    }
    Log("\ndone\n");
    fclose(gLog);
    return 0;
}
