// DevVideo probe: lists the DevVideoPlay decoders and post-processors, then
// decodes elementary streams from C:\Data\devvideoprobe with each decoder that
// claims their format, into memory, and reports the output formats offered,
// the pictures returned and the decoding rate. It runs several accelerated
// H.264 decoders at once to find how many the hardware allows, then plays MP4
// clips with the MMF video player utilities, alone and next to a DevVideo
// decoder. Every decode or playback stops after 20 s, so the probe always
// exits. Results: C:\Data\devvideoprobe.txt; pictures in C:\Data\devvideoprobe\out.
#include <e32base.h>
#include <e32std.h>
#include <f32file.h>
#include <hal.h>
#include <ecom/ecom.h>
#include <mmf/devvideo/devvideoplay.h>
#include <videoplayer.h>
#include <w32std.h>
#include <fbs.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

// Exported by mediaclientvideo but missing from the SDK headers.
class CVideoPlayerUtility2 : public CVideoPlayerUtility {
public:
    IMPORT_C static CVideoPlayerUtility2* NewL(MVideoPlayerUtilityObserver&, TInt aPriority, TInt aPreference);
    IMPORT_C void AddDisplayWindowL(RWsSession&, CWsScreenDevice&, RWindow&);
    IMPORT_C void RemoveDisplayWindow(RWindow&);
};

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
TUint32 gDeadline;
TInt gTickPeriod = 1000;
// The DevVideo decodes stop here; the player tests run after them regardless.
const TInt kRunSeconds = 300;
const TInt kDecodeTimeoutMicroseconds = 20000000;

double Milliseconds(TUint32 start, TUint32 end) { return (end - start) * 1000.0 / gCounterFrequency; }

// "devvideoprobe all" runs every test; otherwise only the open questions.
bool gAll = false;

// Last DevVideo step a decoding job entered, reported when the job hangs.
const char* volatile gPhase = "";

bool PastDeadline() { return static_cast<TInt32>(User::NTickCount() - gDeadline) > 0; }

void LogDes(const TDesC& text)
{
    for (TInt i = 0; i < text.Length(); ++i)
        fputc(text[i] < 128 ? static_cast<char>(text[i]) : '?', gLog);
}

void LogBytes(const TDesC8& data)
{
    for (TInt i = 0; i < data.Length(); ++i) {
        TUint8 c = data[i];
        if (c >= 32 && c < 127)
            fputc(c, gLog);
        else
            fprintf(gLog, "\\x%02x", c);
    }
}

void LogFormat(const TUncompressedVideoFormat& format)
{
    if (format.iDataFormat == EYuvRawData) {
        const TYuvFormat& yuv = format.iYuvFormat;
        Log("YUV raw pattern 0x%x layout 0x%x coefficients 0x%x aspect %u/%u", yuv.iPattern, yuv.iDataLayout,
            yuv.iCoefficients, yuv.iAspectRatioNum, yuv.iAspectRatioDenom);
    } else if (format.iDataFormat == ESurfaceBuffer)
        Log("surface buffer");
    else
        Log("RGB 0x%08x", static_cast<unsigned>(format.iRgbFormat));
}

// Several decoders list each format once per pixel aspect ratio.
bool SameIgnoringAspect(const TUncompressedVideoFormat& a, const TUncompressedVideoFormat& b)
{
    if (a.iDataFormat != b.iDataFormat)
        return false;
    if (a.iDataFormat != EYuvRawData)
        return a.iDataFormat == ESurfaceBuffer || a.iRgbFormat == b.iRgbFormat;
    return a.iYuvFormat.iPattern == b.iYuvFormat.iPattern && a.iYuvFormat.iDataLayout == b.iYuvFormat.iDataLayout
        && a.iYuvFormat.iCoefficients == b.iYuvFormat.iCoefficients;
}

bool SameButAspect(const RArray<TUncompressedVideoFormat>& formats, TInt index)
{
    for (TInt i = 0; i < index; ++i) {
        if (SameIgnoringAspect(formats[i], formats[index]))
            return true;
    }
    return false;
}

// How a decode deviates from the default: the first memory format, with timestamps.
struct Variant {
    bool planar { false };
    // Asks for pictures every 20 ms besides on MdvpoNewPictures.
    bool poll { false };
    // Room for 16 decoded pictures after the decoder, for reordering.
    bool postDecodeBuffer { false };
    // Declares the input as arbitrary stream sections instead of coded pictures.
    bool arbitrary { false };
    // Declares the input as not in decoding order.
    bool notInOrder { false };
    // Synchronized decoding against a clock that starts with the decode.
    bool clock { false };
    // Asks for at least 16 input buffers.
    bool inputBuffers { false };
};

// Builds a variant from the label suffix naming it, such as "poll+clock".
Variant ParseVariant(const char* flags)
{
    Variant variant;
    variant.planar = strstr(flags, "420p");
    variant.poll = strstr(flags, "poll");
    variant.postDecodeBuffer = strstr(flags, "postbuffer");
    variant.arbitrary = strstr(flags, "arbitrary");
    variant.notInOrder = strstr(flags, "notinorder");
    variant.clock = strstr(flags, "clock");
    variant.inputBuffers = strstr(flags, "inputs16");
    return variant;
}

class TDecodeClock : public MMMFClockSource {
public:
    TAny* CustomInterface(TUid) override { return nullptr; }
    TTimeIntervalMicroSeconds Time() override
    {
        return TInt64(User::FastCounter() - iStart) * 1000000 / gCounterFrequency;
    }
    TUint32 iStart { 0 };
};

// One elementary stream split into the units DevVideo takes as coded pictures.
struct Stream {
    char name[40];
    char mime[40];
    TUint8* data { nullptr };
    TInt size { 0 };
    RArray<TInt> starts;
    TInt maxUnit { 0 };
    TSize picture;
    // Decoding and presentation timestamps per unit, in microseconds, from <stream>.ts.
    RArray<TInt64> dts;
    RArray<TInt64> pts;

    TInt Units() const { return starts.Count(); }
    TPtrC8 Unit(TInt i) const
    {
        TInt end = i + 1 < starts.Count() ? starts[i + 1] : size;
        return TPtrC8(data + starts[i], end - starts[i]);
    }
};

TInt StartCodeLength(const TUint8* p, TInt left)
{
    if (left >= 4 && !p[0] && !p[1] && !p[2] && p[3] == 1)
        return 4;
    if (left >= 3 && !p[0] && !p[1] && p[2] == 1)
        return 3;
    return 0;
}

// H.264: an access unit starts at an access unit delimiter (the streams are
// encoded with them). MPEG-4 Visual: at a VOP start code. H.263: at a picture
// start code. Headers before the first picture go with it.
void Split(Stream& stream)
{
    bool avc = strstr(stream.mime, "264");
    bool h263 = strstr(stream.mime, "263");
    bool first = true;
    for (TInt i = 0; i + 4 < stream.size; ++i) {
        const TUint8* p = stream.data + i;
        bool start = false;
        if (h263)
            start = !p[0] && !p[1] && (p[2] & 0xfc) == 0x80;
        else if (TInt length = StartCodeLength(p, stream.size - i)) {
            TUint8 code = p[length];
            start = avc ? (code & 0x1f) == 9 : code == 0xb6;
        }
        if (!start)
            continue;
        stream.starts.Append(first ? 0 : i);
        first = false;
        i += 3;
    }
    for (TInt u = 0; u < stream.Units(); ++u)
        stream.maxUnit = Max(stream.maxUnit, stream.Unit(u).Length());
}

// One "dts pts" line per unit; dropped unless it covers every unit.
void LoadTimestamps(RFs& fs, const TDesC& path, Stream& stream)
{
    TFileName name(path);
    name.Append(_L(".ts"));
    RFile file;
    if (file.Open(fs, name, EFileRead | EFileShareReadersOnly) != KErrNone)
        return;
    TInt size = 0;
    file.Size(size);
    HBufC8* text = HBufC8::New(size);
    if (text) {
        TPtr8 buffer = text->Des();
        if (file.Read(buffer, size) == KErrNone) {
            TLex8 lex(buffer);
            TInt64 dts, pts;
            while (lex.Val(dts) == KErrNone) {
                lex.SkipSpace();
                if (lex.Val(pts) != KErrNone)
                    break;
                lex.SkipSpace();
                stream.dts.Append(dts);
                stream.pts.Append(pts);
            }
        }
        User::Free(text);
    }
    file.Close();
    if (stream.pts.Count() != stream.Units()) {
        Log("%s: %d timestamps for %d units, ignored\n", stream.name, stream.pts.Count(), stream.Units());
        stream.dts.Reset();
        stream.pts.Reset();
    }
}

bool Load(RFs& fs, const TDesC& path, const char* mime, Stream& stream)
{
    RFile file;
    if (file.Open(fs, path, EFileRead | EFileShareReadersOnly) != KErrNone)
        return false;
    TInt size = 0;
    file.Size(size);
    stream.data = static_cast<TUint8*>(User::Alloc(size));
    TPtr8 buffer(stream.data, size);
    if (!stream.data || file.Read(buffer, size) != KErrNone || buffer.Length() != size) {
        file.Close();
        User::Free(stream.data);
        stream.data = nullptr;
        return false;
    }
    file.Close();
    stream.size = size;
    TBuf8<40> name;
    name.Copy(path.Mid(path.LocateReverse('\\') + 1).Left(39));
    snprintf(stream.name, sizeof stream.name, "%s", reinterpret_cast<const char*>(name.PtrZ()));
    snprintf(stream.mime, sizeof stream.mime, "%s", mime);
    Split(stream);
    LoadTimestamps(fs, path, stream);
    return stream.Units() > 0;
}

void Release(Stream& stream)
{
    User::Free(stream.data);
    stream.starts.Close();
    stream.dts.Close();
    stream.pts.Close();
}

void SavePicture(RFs& fs, const char* label, const TPictureData& data)
{
    if (data.iDataFormat != EYuvRawData && data.iDataFormat != ERgbRawData)
        return;
    if (!data.iRawData)
        return;
    char name[128];
    snprintf(name, sizeof name, "c:\\data\\devvideoprobe\\out\\%s-%dx%d.%s", label, data.iDataSize.iWidth,
        data.iDataSize.iHeight, data.iDataFormat == EYuvRawData ? "yuv" : "rgb");
    TBuf<128> path;
    path.Copy(TPtrC8(reinterpret_cast<const TUint8*>(name)));
    fs.MkDirAll(path);
    RFile file;
    if (file.Replace(fs, path, EFileWrite) == KErrNone) {
        file.Write(*data.iRawData);
        file.Close();
    }
}

class CDecodeSession;

class MSessionOwner {
public:
    virtual void SessionDone(CDecodeSession&) = 0;
};

// One CMMFDevVideoPlay decoding one stream into memory.
class CDecodeSession : public CBase, public MMMFDevVideoPlayObserver {
public:
    // CBase's new takes the native user heap; free there, not with the C++ runtime.
    static void operator delete(TAny* pointer) noexcept { User::Free(pointer); }
    static void operator delete(TAny* pointer, TLeave) noexcept { User::Free(pointer); }
    enum class State { Created, Initializing, Decoding, Ended, Failed };

    CDecodeSession(MSessionOwner& owner, RFs& fs, TUid decoder, const Stream& stream, TInt unitLimit, const char* label,
        Variant variant)
        : iOwner(owner), iFs(fs), iDecoder(decoder), iStream(stream), iVariant(variant)
        , iUnitLimit(unitLimit > 0 ? Min(unitLimit, stream.Units()) : stream.Units())
    {
        snprintf(iLabel, sizeof iLabel, "%s", label);
    }
    ~CDecodeSession()
    {
        CBase::Delete(iPoller);
        CBase::Delete(iFeeder);
        CBase::Delete(iDevVideo);
    }

    // Selects and configures the decoder, then starts the asynchronous Initialize().
    void StartL(bool verbose)
    {
        iVerbose = verbose;
        gPhase = "CMMFDevVideoPlay::NewL";
        iDevVideo = CMMFDevVideoPlay::NewL(*this);
        gPhase = "SelectDecoderL";
        TRAP(iError, iHwDevice = iDevVideo->SelectDecoderL(iDecoder));
        if (Fail("SelectDecoderL"))
            return;
        CCompressedVideoFormat* format = CCompressedVideoFormat::NewL(TPtrC8(reinterpret_cast<const TUint8*>(iStream.mime)));
        gPhase = "SetInputFormatL";
        TVideoDataUnitType unit = iVariant.arbitrary ? EDuArbitraryStreamSection : EDuCodedPicture;
        TRAP(iError, iDevVideo->SetInputFormatL(iHwDevice, *format, unit, EDuElementaryStream, !iVariant.notInOrder));
        CBase::Delete(format);
        if (Fail("SetInputFormatL"))
            return;
        RArray<TUncompressedVideoFormat> formats;
        gPhase = "GetOutputFormatListL";
        TRAP(iError, iDevVideo->GetOutputFormatListL(iHwDevice, formats));
        if (iError && iVerbose)
            Log("    GetOutputFormatListL %d\n", iError);
        TInt chosen = -1;
        for (TInt i = 0; i < formats.Count(); ++i) {
            if (iVerbose && !SameButAspect(formats, i)) {
                TInt aspects = 1;
                for (TInt j = i + 1; j < formats.Count(); ++j)
                    aspects += SameIgnoringAspect(formats[i], formats[j]);
                Log("    output format %d: ", i);
                LogFormat(formats[i]);
                Log(aspects > 1 ? " (%d aspect ratios)\n" : "\n", aspects);
            }
            bool memory = formats[i].iDataFormat == EYuvRawData || formats[i].iDataFormat == ERgbRawData;
            if (iVariant.planar)
                memory = formats[i].iDataFormat == EYuvRawData && formats[i].iYuvFormat.iDataLayout == EYuvDataPlanar;
            if (chosen < 0 && memory)
                chosen = i;
        }
        if (chosen < 0) {
            formats.Close();
            iError = KErrNotSupported;
            Fail(iVariant.planar ? "no planar output format" : "no memory output format");
            return;
        }
        if (iVerbose)
            Log("    using output format %d\n", chosen);
        gPhase = "SetOutputFormatL";
        TRAP(iError, iDevVideo->SetOutputFormatL(iHwDevice, formats[chosen]));
        formats.Close();
        if (Fail("SetOutputFormatL"))
            return;
        gPhase = "SetVideoDestScreenL";
        TRAP(iError, iDevVideo->SetVideoDestScreenL(EFalse));
        if (Fail("SetVideoDestScreenL(EFalse)"))
            return;
        if (iVariant.clock)
            iDevVideo->SetClockSource(&iClock);
        iDevVideo->SynchronizeDecoding(iVariant.clock);
        CMMFDevVideoPlay::TBufferOptions options;
        gPhase = "GetBufferOptions";
        iDevVideo->GetBufferOptions(options);
        if (iVerbose)
            Log("    buffer options: pre-decode %u, max post-decode %u, max input %u, min input buffers %u\n",
                static_cast<unsigned>(options.iPreDecodeBufferSize), static_cast<unsigned>(options.iMaxPostDecodeBufferSize),
                static_cast<unsigned>(options.iMaxInputBufferSize), static_cast<unsigned>(options.iMinNumInputBuffers));
        if (options.iMaxInputBufferSize < static_cast<TUint>(iStream.maxUnit) || iVariant.postDecodeBuffer
            || iVariant.inputBuffers) {
            if (options.iMaxInputBufferSize < static_cast<TUint>(iStream.maxUnit))
                options.iMaxInputBufferSize = iStream.maxUnit;
            if (iVariant.postDecodeBuffer)
                options.iMaxPostDecodeBufferSize = 16 * 2 * iStream.picture.iWidth * iStream.picture.iHeight;
            if (iVariant.inputBuffers && options.iMinNumInputBuffers < 16)
                options.iMinNumInputBuffers = 16;
            TRAP(iError, iDevVideo->SetBufferOptionsL(options));
            if (iVerbose)
                Log("    SetBufferOptionsL(max input %u, max post-decode %u, min input buffers %u) %d\n",
                    static_cast<unsigned>(options.iMaxInputBufferSize),
                    static_cast<unsigned>(options.iMaxPostDecodeBufferSize),
                    static_cast<unsigned>(options.iMinNumInputBuffers), iError);
            iError = KErrNone;
        }
        iState = State::Initializing;
        iStart = User::FastCounter();
        gPhase = "Initialize";
        iDevVideo->Initialize();
    }

    bool Finished() const { return iState == State::Ended || iState == State::Failed; }

    void Report()
    {
        Log("    %s: %s, error %d (%s), init %.1f ms, %d/%d units written, %d pictures", iLabel,
            iState == State::Ended ? "ended" : iState == State::Failed ? "failed" : "unfinished", iError, iFailedAt,
            iInitMilliseconds, iWritten, iUnitLimit, iPictures);
        if (iPictures) {
            double milliseconds = Milliseconds(iDecodeStart, iLastPicture);
            Log(", last after %.1f ms, %.1f fps", milliseconds, milliseconds > 0 ? iPictures * 1000.0 / milliseconds : 0.0);
        }
        Log("\n");
        if (iLosses || iVariant.poll)
            Log("      %d picture or slice losses reported, %d pictures found by polling\n", iLosses, iPolled);
        if (iVerbose && iPictures) {
            Log("      output timestamps (ms):");
            for (TInt i = 0; i < Min(iPictures, kLoggedTimestamps); ++i)
                Log(" %d", iTimestamps[i]);
            Log("\n");
        }
        if (iPictures)
            Log("      first picture: format 0x%08x, %dx%d, %d bytes, luma mean %d, timestamp %d ms\n",
                static_cast<unsigned>(iFirstFormat), iFirstSize.iWidth, iFirstSize.iHeight, iFirstBytes, iFirstLumaMean, iFirstTimestamp);
        if (iDevVideo && iState != State::Failed && iState != State::Created) {
            CMMFDevVideoPlay::TPictureCounters counters;
            iDevVideo->GetPictureCounters(counters);
            Log("      counters: decoded %u, skipped %u, displayed %u, total %u\n",
                static_cast<unsigned>(counters.iPicturesDecoded), static_cast<unsigned>(counters.iPicturesSkipped),
                static_cast<unsigned>(counters.iPicturesDisplayed), static_cast<unsigned>(counters.iTotalPictures));
        }
    }

    // A decoder that neither takes input nor returns pictures for this long is given up on.
    bool Idle(TUint32 now) const { return iState == State::Decoding && Milliseconds(iLastActivity, now) > 3000; }

    State iState { State::Created };
    TInt iError { KErrNone };
    TInt iPictures { 0 };
    TUint32 iLastActivity { 0 };

private:
    bool Fail(const char* step)
    {
        if (iError == KErrNone)
            return false;
        iFailedAt = step;
        iState = State::Failed;
        return true;
    }

    void Finish(State state)
    {
        if (Finished())
            return;
        iState = state;
        iOwner.SessionDone(*this);
    }

    static TInt FeedCallback(TAny* self) { return static_cast<CDecodeSession*>(self)->Feed(); }

    // Writes as many units as there are free input buffers; runs again when
    // DevVideo reports new buffers.
    TInt Feed()
    {
        while (iState == State::Decoding && iWritten < iUnitLimit) {
            TPtrC8 unit = iStream.Unit(iWritten);
            TVideoInputBuffer* buffer = nullptr;
            gPhase = "GetBufferL";
            TRAPD(error, buffer = iDevVideo->GetBufferL(unit.Length()));
            if (error) {
                iError = error;
                iFailedAt = "GetBufferL";
                Finish(State::Failed);
                return 0;
            }
            if (!buffer)
                return 0;
            buffer->iData.Copy(unit);
            TInt64 timestamp = TInt64(iWritten) * 1000000 / 15;
            bool known = iStream.pts.Count();
            buffer->iOptions = TVideoInputBuffer::EDecodingTimestamp | TVideoInputBuffer::EPresentationTimestamp;
            buffer->iDecodingTimestamp = known ? iStream.dts[iWritten] : timestamp;
            buffer->iPresentationTimestamp = known ? iStream.pts[iWritten] : timestamp;
            gPhase = "WriteCodedDataL";
            TRAP(error, iDevVideo->WriteCodedDataL(buffer));
            if (error) {
                iError = error;
                iFailedAt = "WriteCodedDataL";
                Finish(State::Failed);
                return 0;
            }
            ++iWritten;
            iLastActivity = User::FastCounter();
        }
        if (iState == State::Decoding && iWritten == iUnitLimit && !iInputEnded) {
            iInputEnded = true;
            gPhase = "InputEnd";
            iDevVideo->InputEnd();
        }
        return 0;
    }

    void MdvpoNewBuffers() override
    {
        if (iFeeder && !iFeeder->IsActive())
            iFeeder->Start(TCallBack(FeedCallback, this));
    }
    void MdvpoReturnPicture(TVideoPicture*) override { }
    void MdvpoSupplementalInformation(const TDesC8&, const TTimeIntervalMicroSeconds&, const TPictureId&) override { }
    void MdvpoPictureLoss() override { ++iLosses; }
    void MdvpoPictureLoss(const TArray<TPictureId>&) override { ++iLosses; }
    void MdvpoSliceLoss(TUint, TUint, const TPictureId&) override { ++iLosses; }
    void MdvpoReferencePictureSelection(const TDesC8&) override { }
    void MdvpoTimedSnapshotComplete(TInt, TPictureData*, const TTimeIntervalMicroSeconds&, const TPictureId&) override { }

    void MdvpoNewPictures() override
    {
        for (;;) {
            TVideoPicture* picture = nullptr;
            gPhase = "NextPictureL";
            TRAPD(error, picture = iDevVideo->NextPictureL());
            if (error || !picture)
                return;
            const TPictureData& data = picture->iData;
            if (!iPictures) {
                iFirstFormat = data.iDataFormat;
                iFirstSize = data.iDataSize;
                iFirstTimestamp = static_cast<TInt>(picture->iTimestamp.Int64() / 1000);
                if ((data.iDataFormat == EYuvRawData || data.iDataFormat == ERgbRawData) && data.iRawData) {
                    iFirstBytes = data.iRawData->Length();
                    TInt luma = Min(iFirstBytes, data.iDataSize.iWidth * data.iDataSize.iHeight);
                    TInt64 sum = 0;
                    for (TInt i = 0; i < luma; ++i)
                        sum += (*data.iRawData)[i];
                    iFirstLumaMean = luma ? static_cast<TInt>(sum / luma) : -1;
                }
            }
            if (iPictures < kLoggedTimestamps)
                iTimestamps[iPictures] = static_cast<TInt>(picture->iTimestamp.Int64() / 1000);
            iLastPicture = iLastActivity = User::FastCounter();
            if (iPolling)
                ++iPolled;
            if (iVerbose && iPictures == iUnitLimit / 2) {
                TUint32 before = User::FastCounter();
                SavePicture(iFs, iLabel, data);
                // The rate leaves out the file write.
                iDecodeStart += User::FastCounter() - before;
            }
            ++iPictures;
            iDevVideo->ReturnPicture(picture);
        }
    }

    void MdvpoFatalError(TInt error) override
    {
        iError = error;
        iFailedAt = iState == State::Initializing ? "fatal error while initializing" : "fatal error";
        Finish(State::Failed);
    }

    void MdvpoInitComplete(TInt error) override
    {
        iInitMilliseconds = Milliseconds(iStart, User::FastCounter());
        if (error) {
            iError = error;
            iFailedAt = "Initialize";
            Finish(State::Failed);
            return;
        }
        iState = State::Decoding;
        iDecodeStart = iLastActivity = iClock.iStart = User::FastCounter();
        iFeeder = CIdle::New(CActive::EPriorityStandard);
        if (!iFeeder) {
            iError = KErrNoMemory;
            iFailedAt = "CIdle";
            Finish(State::Failed);
            return;
        }
        gPhase = "Start";
        iDevVideo->Start();
        iFeeder->Start(TCallBack(FeedCallback, this));
        if (iVariant.poll) {
            iPoller = CPeriodic::New(CActive::EPriorityStandard);
            if (iPoller)
                iPoller->Start(20000, 20000, TCallBack(PollCallback, this));
        }
    }

    static TInt PollCallback(TAny* self)
    {
        CDecodeSession* session = static_cast<CDecodeSession*>(self);
        if (session->iState == State::Decoding) {
            session->iPolling = true;
            session->MdvpoNewPictures();
            session->iPolling = false;
        }
        return 1;
    }

    void MdvpoStreamEnd() override { Finish(State::Ended); }

    MSessionOwner& iOwner;
    RFs& iFs;
    TUid iDecoder;
    const Stream& iStream;
    TInt iUnitLimit;
    char iLabel[64];
    Variant iVariant;
    const char* iFailedAt { "" };
    bool iVerbose { false };
    bool iInputEnded { false };
    CMMFDevVideoPlay* iDevVideo { nullptr };
    THwDeviceId iHwDevice { 0 };
    CIdle* iFeeder { nullptr };
    TInt iWritten { 0 };
    TInt iLosses { 0 };
    CPeriodic* iPoller { nullptr };
    bool iPolling { false };
    TInt iPolled { 0 };
    TDecodeClock iClock;
    TUint32 iStart { 0 };
    TUint32 iDecodeStart { 0 };
    double iInitMilliseconds { 0 };
    TUint32 iLastPicture { 0 };
    static const TInt kLoggedTimestamps = 24;
    TInt iTimestamps[kLoggedTimestamps] {};
    TUint32 iFirstFormat { 0 };
    TSize iFirstSize;
    TInt iFirstBytes { 0 };
    TInt iFirstLumaMean { -1 };
    TInt iFirstTimestamp { 0 };
};

// Runs sessions together until all finish or the timeout passes.
class CRunner : public CBase, public MSessionOwner {
public:
    // CBase's new takes the native user heap; free there, not with the C++ runtime.
    static void operator delete(TAny* pointer) noexcept { User::Free(pointer); }
    static void operator delete(TAny* pointer, TLeave) noexcept { User::Free(pointer); }
    void RunL(RPointerArray<CDecodeSession>& sessions, bool verbose)
    {
        iSessions = &sessions;
        for (TInt i = 0; i < sessions.Count(); ++i) {
            TRAPD(error, sessions[i]->StartL(verbose));
            if (error) {
                sessions[i]->iError = error;
                sessions[i]->iState = CDecodeSession::State::Failed;
            }
        }
        if (AllFinished())
            return;
        iStarted = User::FastCounter();
        CPeriodic* check = CPeriodic::NewL(CActive::EPriorityStandard);
        check->Start(500000, 500000, TCallBack(CheckCallback, this));
        iWait.Start();
        CBase::Delete(check);
    }

private:
    static TInt CheckCallback(TAny* self) { return static_cast<CRunner*>(self)->Check(); }
    TInt Check()
    {
        TUint32 now = User::FastCounter();
        bool idle = true;
        for (TInt i = 0; i < iSessions->Count(); ++i) {
            const CDecodeSession& session = *(*iSessions)[i];
            if (!session.Finished() && !session.Idle(now))
                idle = false;
        }
        if ((idle || Milliseconds(iStarted, now) * 1000 > kDecodeTimeoutMicroseconds) && iWait.IsStarted())
            iWait.AsyncStop();
        return 1;
    }

    bool AllFinished() const
    {
        for (TInt i = 0; i < iSessions->Count(); ++i) {
            if (!(*iSessions)[i]->Finished())
                return false;
        }
        return true;
    }
    void SessionDone(CDecodeSession&) override
    {
        if (AllFinished() && iWait.IsStarted())
            iWait.AsyncStop();
    }

    RPointerArray<CDecodeSession>* iSessions { nullptr };
    CActiveSchedulerWait iWait;
    TUint32 iStarted { 0 };
};

struct DecoderEntry {
    TUid uid;
    bool accelerated;
    TSize maxPicture;
    RPointerArray<HBufC8> mimes;
};

void ListL(CMMFDevVideoPlay& devVideo, RArray<DecoderEntry>& decoders)
{
    RArray<TUid> uids;
    CleanupClosePushL(uids);
    devVideo.GetDecoderListL(uids);
    Log("\n%d decoders\n", uids.Count());
    for (TInt i = 0; i < uids.Count(); ++i) {
        CVideoDecoderInfo* info = nullptr;
        TRAPD(error, info = devVideo.VideoDecoderInfoLC(uids[i]); CleanupStack::Pop(info));
        if (error) {
            Log("decoder 0x%08x: info error %d\n", static_cast<unsigned>(uids[i].iUid), error);
            continue;
        }
        DecoderEntry entry { uids[i], static_cast<bool>(info->Accelerated()), info->MaxPictureSize(), RPointerArray<HBufC8>() };
        TVersion version = info->Version();
        Log("decoder 0x%08x \"", static_cast<unsigned>(uids[i].iUid));
        LogDes(info->Identifier());
        Log("\" by \"");
        LogDes(info->Manufacturer());
        Log("\" %d.%d.%d: accelerated %d, direct display %d, content protected %d, max %dx%d, max bitrate %u, "
            "picture loss %d, slice loss %d\n",
            version.iMajor, version.iMinor, version.iBuild, info->Accelerated(), info->SupportsDirectDisplay(),
            info->SupportsContentProtected(), info->MaxPictureSize().iWidth, info->MaxPictureSize().iHeight,
            static_cast<unsigned>(info->MaxBitrate()), info->SupportsPictureLoss(), info->SupportsSliceLoss());
        const RArray<TPictureRateAndSize>& rates = info->MaxPictureRates();
        for (TInt r = 0; r < rates.Count(); ++r)
            Log("  max rate %.2f fps at %dx%d\n", rates[r].iPictureRate, rates[r].iPictureSize.iWidth,
                rates[r].iPictureSize.iHeight);
        const RPointerArray<CCompressedVideoFormat>& formats = info->SupportedFormats();
        for (TInt f = 0; f < formats.Count(); ++f) {
            Log("  format \"");
            LogBytes(formats[f]->MimeType());
            Log("\"");
            if (formats[f]->OptionalData().Length()) {
                Log(" optional ");
                LogBytes(formats[f]->OptionalData());
            }
            Log("\n");
            HBufC8* mime = formats[f]->MimeType().Alloc();
            if (mime)
                entry.mimes.Append(mime);
        }
        RArray<TInt> screens;
        TRAP(error, info->GetSupportedScreensL(screens));
        for (TInt s = 0; s < screens.Count(); ++s)
            Log("  screen %d\n", screens[s]);
        screens.Close();
        if (info->CodingStandardSpecificInfo().Length()) {
            Log("  coding standard info: ");
            LogBytes(info->CodingStandardSpecificInfo());
            Log("\n");
        }
        if (info->ImplementationSpecificInfo().Length()) {
            Log("  implementation info: ");
            LogBytes(info->ImplementationSpecificInfo());
            Log("\n");
        }
        CBase::Delete(info);
        decoders.Append(entry);
    }
    CleanupStack::PopAndDestroy(&uids);

    RArray<TUid> postProcessors;
    CleanupClosePushL(postProcessors);
    devVideo.GetPostProcessorListL(postProcessors);
    Log("\n%d post-processors\n", postProcessors.Count());
    for (TInt i = 0; i < postProcessors.Count(); ++i) {
        CPostProcessorInfo* info = nullptr;
        TRAPD(error, info = devVideo.PostProcessorInfoLC(postProcessors[i]); CleanupStack::Pop(info));
        if (error) {
            Log("post-processor 0x%08x: info error %d\n", static_cast<unsigned>(postProcessors[i].iUid), error);
            continue;
        }
        Log("post-processor 0x%08x \"", static_cast<unsigned>(postProcessors[i].iUid));
        LogDes(info->Identifier());
        Log("\" by \"");
        LogDes(info->Manufacturer());
        Log("\": accelerated %d, direct display %d, arbitrary scaling %d, rotations 0x%x\n", info->Accelerated(),
            info->SupportsDirectDisplay(), info->SupportsArbitraryScaling(), static_cast<unsigned>(info->SupportedRotations()));
        const RArray<TUncompressedVideoFormat>& formats = info->SupportedFormats();
        for (TInt f = 0; f < formats.Count(); ++f) {
            Log("  input format: ");
            LogFormat(formats[f]);
            Log("\n");
        }
        const RArray<TUint32>& combinations = info->SupportedCombinations();
        for (TInt c = 0; c < combinations.Count(); ++c)
            Log("  combination 0x%08x\n", static_cast<unsigned>(combinations[c]));
        const TYuvToRgbCapabilities& yuv = info->YuvToRgbCapabilities();
        Log("  YUV to RGB: patterns 0x%x, coefficients 0x%x, RGB formats 0x%x\n",
            static_cast<unsigned>(yuv.iSamplingPatterns), static_cast<unsigned>(yuv.iCoefficients),
            static_cast<unsigned>(yuv.iRgbFormats));
        CBase::Delete(info);
    }
    CleanupStack::PopAndDestroy(&postProcessors);
}

bool Claims(const DecoderEntry& decoder, const char* mime)
{
    TPtrC8 wanted(reinterpret_cast<const TUint8*>(mime));
    for (TInt i = 0; i < decoder.mimes.Count(); ++i) {
        const TDesC8& offered = *decoder.mimes[i];
        TInt end = offered.Locate(';');
        TPtrC8 base = end < 0 ? TPtrC8(offered) : offered.Left(end);
        if (base.CompareF(wanted) == 0)
            return true;
    }
    return false;
}

struct Fixture {
    const TText* path;
    const char* mime;
    TSize picture;
};

const Fixture kFixtures[] = {
    { _S("c:\\data\\devvideoprobe\\avc-baseline-320x180.264"), "video/H264", TSize(320, 180) },
    { _S("c:\\data\\devvideoprobe\\avc-main-640x360.264"), "video/H264", TSize(640, 360) },
    { _S("c:\\data\\devvideoprobe\\avc-main-ipp-640x360.264"), "video/H264", TSize(640, 360) },
    { _S("c:\\data\\devvideoprobe\\avc-main-b1-640x360.264"), "video/H264", TSize(640, 360) },
    { _S("c:\\data\\devvideoprobe\\avc-main-flat-640x360.264"), "video/H264", TSize(640, 360) },
    { _S("c:\\data\\devvideoprobe\\avc-high-1280x720.264"), "video/H264", TSize(1280, 720) },
    { _S("c:\\data\\devvideoprobe\\avc-high-ipp-1280x720.264"), "video/H264", TSize(1280, 720) },
    { _S("c:\\data\\devvideoprobe\\avc-high-1920x1080.264"), "video/H264", TSize(1920, 1080) },
    { _S("c:\\data\\devvideoprobe\\avc-high-ipp-1920x1080.264"), "video/H264", TSize(1920, 1080) },
    { _S("c:\\data\\devvideoprobe\\avc-main-r0-640x360.264"), "video/H264", TSize(640, 360) },
    { _S("c:\\data\\devvideoprobe\\avc-high-r0-1280x720.264"), "video/H264", TSize(1280, 720) },
    { _S("c:\\data\\devvideoprobe\\avc-high-r0-1920x1080.264"), "video/H264", TSize(1920, 1080) },
    { _S("c:\\data\\devvideoprobe\\mpeg4-simple-640x360.m4v"), "video/mp4v-es", TSize(640, 360) },
    { _S("c:\\data\\devvideoprobe\\h263-352x288.263"), "video/H263-2000", TSize(352, 288) },
};

// One decoding job, run in a thread of its own so that a decoder blocking in
// a synchronous call cannot stop the probe.
struct DecodeJob {
    TUid decoder;
    const Stream* stream;
    TInt count;
    TInt unitLimit;
    bool verbose;
    char label[64];
    Variant variant;
    TInt working { 0 };
};

void RunJobL(DecodeJob& job)
{
    RFs fs;
    User::LeaveIfError(fs.Connect());
    CleanupClosePushL(fs);
    CRunner* runner = new (ELeave) CRunner;
    CleanupStack::PushL(runner);
    RPointerArray<CDecodeSession> sessions;
    for (TInt i = 0; i < job.count; ++i) {
        char label[64];
        if (!job.label[0])
            snprintf(label, sizeof label, "instance %d", static_cast<int>(i + 1));
        else
            snprintf(label, sizeof label, "%s", job.label);
        sessions.Append(new (ELeave) CDecodeSession(*runner, fs, job.decoder, *job.stream, job.unitLimit, label, job.variant));
    }
    runner->RunL(sessions, job.verbose);
    gPhase = "report";
    for (TInt i = 0; i < sessions.Count(); ++i) {
        sessions[i]->Report();
        if (sessions[i]->iPictures > 0 && sessions[i]->iState != CDecodeSession::State::Failed)
            ++job.working;
    }
    gPhase = "destroying the decoders";
    sessions.ResetAndDestroy();
    CleanupStack::PopAndDestroy(2, &fs);
    gPhase = "";
}

TInt JobThread(TAny* argument)
{
    CTrapCleanup* cleanup = CTrapCleanup::New();
    CActiveScheduler* scheduler = new CActiveScheduler;
    if (!cleanup || !scheduler)
        return KErrNoMemory;
    CActiveScheduler::Install(scheduler);
    TRAPD(error, RunJobL(*static_cast<DecodeJob*>(argument)));
    if (error)
        Log("    job left with %d at %s\n", static_cast<int>(error), gPhase);
    CBase::Delete(scheduler);
    CBase::Delete(cleanup);
    REComSession::FinalClose();
    return error;
}

const TInt kJobTimeoutMicroseconds = kDecodeTimeoutMicroseconds + 10000000;

struct JobThreadHandle {
    RThread thread;
    TRequestStatus exit;
    const char* const volatile* phase;
    bool started { false };
};

bool StartJob(TThreadFunction function, TAny* argument, const char* const volatile& phase, JobThreadHandle& handle)
{
    static TInt serial;
    TBuf<24> name;
    name.Format(_L("devvideojob%d"), ++serial);
    // A heap of its own, so that killing the thread cannot leave a shared heap locked.
    TInt error = handle.thread.Create(name, function, 0x10000, 0x10000, 0x1000000, argument);
    if (error) {
        Log("    RThread::Create %d\n", static_cast<int>(error));
        return false;
    }
    handle.phase = &phase;
    handle.thread.Logon(handle.exit);
    handle.thread.Resume();
    handle.started = true;
    return true;
}

void FinishJob(JobThreadHandle& handle, TInt timeoutMicroseconds)
{
    if (!handle.started)
        return;
    RThread& thread = handle.thread;
    RTimer timer;
    timer.CreateLocal();
    TRequestStatus timeout;
    timer.After(timeout, timeoutMicroseconds);
    User::WaitForRequest(handle.exit, timeout);
    if (handle.exit == KRequestPending) {
        Log("    stuck in %s after %d s: killed\n", *handle.phase, timeoutMicroseconds / 1000000);
        thread.Kill(KErrTimedOut);
        User::WaitForRequest(handle.exit);
    } else {
        timer.Cancel();
        User::WaitForRequest(timeout);
        if (thread.ExitType() == EExitPanic) {
            TExitCategoryName category = thread.ExitCategory();
            TBuf8<32> category8;
            category8.Copy(category.Left(31));
            Log("    panicked %s %d at %s\n", reinterpret_cast<const char*>(category8.PtrZ()),
                static_cast<int>(thread.ExitReason()), *handle.phase);
        }
    }
    timer.Close();
    thread.Close();
}

void RunJob(DecodeJob& job)
{
    gPhase = "starting";
    JobThreadHandle handle;
    if (StartJob(JobThread, &job, gPhase, handle))
        FinishJob(handle, kJobTimeoutMicroseconds);
}

void DecodeAll(RArray<DecoderEntry>& decoders, Stream* streams, TInt streamCount)
{
    for (TInt s = 0; s < streamCount && !PastDeadline(); ++s) {
        Stream& stream = streams[s];
        if (!gAll && !strstr(stream.name, "-r0-"))
            continue;
        Log("\n%s (%s): %d bytes, %d units, largest %d\n", stream.name, stream.mime, stream.size, stream.Units(),
            stream.maxUnit);
        for (TInt d = 0; d < decoders.Count() && !PastDeadline(); ++d) {
            if (!Claims(decoders[d], stream.mime))
                continue;
            unsigned uid = static_cast<unsigned>(decoders[d].uid.iUid);
            Log("  decoder 0x%08x%s\n", uid, decoders[d].accelerated ? " (accelerated)" : "");
            // A decoder given a picture above its maximum can end the whole process.
            const TSize& max = decoders[d].maxPicture;
            if (max.iWidth && (stream.picture.iWidth > max.iWidth || stream.picture.iHeight > max.iHeight)) {
                Log("    skipped: larger than the maximum %dx%d\n", max.iWidth, max.iHeight);
                continue;
            }
            DecodeJob job { decoders[d].uid, &stream, 1, 0, true, "" };
            snprintf(job.label, sizeof job.label, "%08x-%s", uid, stream.name);
            RunJob(job);
            if (!decoders[d].accelerated || !gAll)
                continue;
            // Planar 4:2:0 moves a quarter less than the default 4:2:2 interleaved output.
            if (strstr(stream.name, "-ipp-")) {
                DecodeJob planar { decoders[d].uid, &stream, 1, 0, true, "", ParseVariant("420p") };
                snprintf(planar.label, sizeof planar.label, "%08x-%s-420p", uid, stream.name);
                RunJob(planar);
            }
            // Which change, if any, lets the decoder get past the first B-frames.
            if (!strcmp(stream.name, "avc-main-640x360.264")) {
                const char* const kTries[] = { "poll", "postbuffer", "arbitrary", "notinorder", "clock", "inputs16",
                    "poll+postbuffer+clock+inputs16" };
                for (const char* attempt : kTries) {
                    DecodeJob job { decoders[d].uid, &stream, 1, 0, true, "", ParseVariant(attempt) };
                    snprintf(job.label, sizeof job.label, "%08x-%s-%s", uid, stream.name, attempt);
                    RunJob(job);
                }
            }
        }
    }
}

// Runs 1..4 accelerated decoders of one kind together on the first 30 units of a stream.
void Concurrency(RArray<DecoderEntry>& decoders, const Stream& stream)
{
    for (TInt d = 0; d < decoders.Count(); ++d) {
        if (!decoders[d].accelerated || !Claims(decoders[d], stream.mime))
            continue;
        Log("\nconcurrent decoders 0x%08x on %s\n", static_cast<unsigned>(decoders[d].uid.iUid), stream.name);
        for (TInt count = 1; count <= 4 && !PastDeadline(); ++count) {
            Log("  %d at once\n", static_cast<int>(count));
            DecodeJob job { decoders[d].uid, &stream, count, 30, false, "" };
            RunJob(job);
            if (job.working < count)
                break;
        }
    }
}

// Last player step entered, reported when a player job hangs.
const char* volatile gPlayerPhase = "";

// Writes a bitmap as 24-bit BGR rows and returns its mean blue, green and red.
void SaveBitmap(RFs& fs, const char* label, const CFbsBitmap& bitmap, TInt mean[3])
{
    TSize size = bitmap.SizeInPixels();
    mean[0] = mean[1] = mean[2] = -1;
    HBufC8* row = HBufC8::New(size.iWidth * 3);
    if (!row || !size.iWidth || !size.iHeight) {
        User::Free(row);
        return;
    }
    char name[128];
    snprintf(name, sizeof name, "c:\\data\\devvideoprobe\\out\\%s-%dx%d.bgr", label, size.iWidth, size.iHeight);
    TBuf<128> path;
    path.Copy(TPtrC8(reinterpret_cast<const TUint8*>(name)));
    fs.MkDirAll(path);
    RFile file;
    bool write = file.Replace(fs, path, EFileWrite) == KErrNone;
    TInt64 sum[3] = { 0, 0, 0 };
    TPtr8 line = row->Des();
    for (TInt y = 0; y < size.iHeight; ++y) {
        bitmap.GetScanLine(line, TPoint(0, y), size.iWidth, EColor16M);
        for (TInt i = 0; i + 2 < line.Length(); i += 3) {
            sum[0] += line[i];
            sum[1] += line[i + 1];
            sum[2] += line[i + 2];
        }
        if (write)
            file.Write(line);
    }
    if (write)
        file.Close();
    User::Free(row);
    TInt64 pixels = TInt64(size.iWidth) * size.iHeight;
    for (TInt c = 0; c < 3; ++c)
        mean[c] = static_cast<TInt>(sum[c] / pixels);
}

struct PlayerJob {
    const TText* path;
    bool utility2;
    // Pauses at 1 s, takes five GetFrameL frames, then resumes.
    bool frames;
    char label[48];
};

// Plays one clip into a full-screen window, sampling the position, asking
// for decoded frames with GetFrameL and copying the screen once.
class CPlayer : public CBase, public MVideoPlayerUtilityObserver {
public:
    // CBase's new takes the native user heap; free there, not with the C++ runtime.
    static void operator delete(TAny* pointer) noexcept { User::Free(pointer); }
    static void operator delete(TAny* pointer, TLeave) noexcept { User::Free(pointer); }

    CPlayer(const PlayerJob& job, RFs& fs, RWsSession& ws, CWsScreenDevice& screen, RWindow& window)
        : iJob(job), iFs(fs), iWs(ws), iScreen(screen), iWindow(window)
    {
    }
    ~CPlayer()
    {
        CBase::Delete(iTicker);
        if (iUtility) {
            gPlayerPhase = "Close";
            iUtility->Close();
            if (iUtility2 && iWindowAdded)
                iUtility2->RemoveDisplayWindow(iWindow);
            gPlayerPhase = "destroying the player";
            CBase::Delete(iUtility);
        }
    }

    void RunL()
    {
        iStart = User::FastCounter();
        TRect rect(TPoint(0, 0), iScreen.SizeInPixels());
        gPlayerPhase = "NewL";
        if (iJob.utility2) {
            iUtility2 = CVideoPlayerUtility2::NewL(*this, EMdaPriorityNormal, EMdaPriorityPreferenceTimeAndQuality);
            iUtility = iUtility2;
        } else
            iUtility = CVideoPlayerUtility::NewL(*this, EMdaPriorityNormal, EMdaPriorityPreferenceTimeAndQuality, iWs,
                iScreen, iWindow, rect, rect);
        gPlayerPhase = "OpenFileL";
        iUtility->OpenFileL(TPtrC(iJob.path));
        iTicker = CPeriodic::NewL(CActive::EPriorityStandard);
        iTicker->Start(250000, 250000, TCallBack(TickCallback, this));
        gPlayerPhase = "waiting";
        iWait.Start();
        Report();
    }

private:
    TInt Now() const { return static_cast<TInt>(Milliseconds(iStart, User::FastCounter())); }

    void Stop()
    {
        if (iWait.IsStarted())
            iWait.AsyncStop();
    }

    void Fail(const char* step, TInt error)
    {
        iFailedAt = step;
        iError = error;
        Stop();
    }

    void MvpuoOpenComplete(TInt error) override
    {
        iOpenMs = Now();
        if (error)
            return Fail("open", error);
        gPlayerPhase = "Prepare";
        iUtility->Prepare();
    }

    void MvpuoPrepareComplete(TInt error) override
    {
        iPrepareMs = Now();
        if (error)
            return Fail("prepare", error);
        TRAP_IGNORE(iUtility->VideoFrameSizeL(iSize));
        TRAP_IGNORE(iRate = iUtility->VideoFrameRateL());
        TRAP_IGNORE(iBitrate = iUtility->VideoBitRateL());
        TRAP_IGNORE(iDurationMs = static_cast<TInt>(iUtility->DurationL().Int64() / 1000));
        iMime.Copy(iUtility->VideoFormatMimeType().Left(iMime.MaxLength()));
        if (iUtility2) {
            gPlayerPhase = "AddDisplayWindowL";
            TRAPD(added, iUtility2->AddDisplayWindowL(iWs, iScreen, iWindow));
            if (added)
                return Fail("AddDisplayWindowL", added);
            iWindowAdded = true;
        }
        gPlayerPhase = "Play";
        iPlayMs = Now();
        iUtility->Play();
        gPlayerPhase = "playing";
    }

    void MvpuoFrameReady(CFbsBitmap& frame, TInt error) override
    {
        TInt latency = Now() - iFrameRequestMs;
        iFrameRequestMs = -1;
        if (error) {
            iFrameError = error;
            Resume();
            return;
        }
        if (!iFrames) {
            iFrameSize = frame.SizeInPixels();
            iFrameMode = frame.DisplayMode();
            char label[64];
            snprintf(label, sizeof label, "%s-frame", iJob.label);
            SaveBitmap(iFs, label, frame, iFrameMean);
        }
        iFrameLatencyMs[iFrames++] = latency;
        if (iFrames < kFrames)
            RequestFrame();
        else
            Resume();
    }

    void Resume()
    {
        if (!iPaused)
            return;
        iPaused = false;
        gPlayerPhase = "Play after pause";
        iUtility->Play();
        gPlayerPhase = "playing";
    }

    void RequestFrame()
    {
        gPlayerPhase = "GetFrameL";
        iFrameRequestMs = Now();
        TRAPD(error, iUtility->GetFrameL(EColor16M));
        if (error) {
            iFrameError = error;
            iFrameRequestMs = -1;
            Resume();
        }
        gPlayerPhase = "playing";
    }

    void MvpuoPlayComplete(TInt error) override
    {
        iCompleteMs = Now();
        iCompleteError = error;
        Stop();
    }

    void MvpuoEvent(const TMMFEvent& event) override
    {
        if (iEvents < kEvents) {
            iEventType[iEvents] = event.iEventType.iUid;
            iEventError[iEvents] = event.iErrorCode;
            iEventMs[iEvents] = Now();
        }
        ++iEvents;
    }

    static TInt TickCallback(TAny* self) { return static_cast<CPlayer*>(self)->Tick(); }
    TInt Tick()
    {
        TInt now = Now();
        if (now > kDecodeTimeoutMicroseconds / 1000) {
            Stop();
            return 0;
        }
        if (!iPlayMs || iCompleteMs)
            return 1;
        TInt played = now - iPlayMs;
        if (iSamples < kSamples) {
            TTimeIntervalMicroSeconds position(0);
            TRAPD(error, position = iUtility->PositionL());
            iSampleMs[iSamples] = played;
            iSamplePosition[iSamples++] = error ? error : static_cast<TInt>(position.Int64() / 1000);
        }
        if (iFrameRequestMs >= 0 && now - iFrameRequestMs > 3000) {
            iFrameTimedOut = true;
            iFrameRequestMs = -1;
            Resume();
        }
        if (iJob.frames && played >= 1000 && !iFrameAsked) {
            iFrameAsked = true;
            gPlayerPhase = "PauseL";
            TRAP(iPauseError, iUtility->PauseL());
            iPaused = !iPauseError;
            RequestFrame();
        }
        if (played >= 1500 && !iScreenCopied) {
            iScreenCopied = true;
            CopyScreen();
        }
        return 1;
    }

    void CopyScreen()
    {
        gPlayerPhase = "CopyScreenToBitmap";
        CFbsBitmap* bitmap = new CFbsBitmap;
        if (!bitmap)
            return;
        iScreenError = bitmap->Create(iScreen.SizeInPixels(), EColor16MU);
        if (!iScreenError)
            iScreenError = iScreen.CopyScreenToBitmap(bitmap);
        if (!iScreenError) {
            char label[64];
            snprintf(label, sizeof label, "%s-screen", iJob.label);
            SaveBitmap(iFs, label, *bitmap, iScreenMean);
        }
        CBase::Delete(bitmap);
        gPlayerPhase = "playing";
    }

    void Report()
    {
        Log("    %s: %s%s error %d, open %d ms, prepare %d ms", iJob.label, iError ? "failed at " : "ok", iFailedAt, iError,
            iOpenMs, iPrepareMs);
        if (iPrepareMs && !iError) {
            TBuf8<41> mime(iMime);
            Log(", \"%s\" %dx%d %.2f fps %d bit/s, duration %d ms", reinterpret_cast<const char*>(mime.PtrZ()),
                iSize.iWidth, iSize.iHeight, iRate, iBitrate, iDurationMs);
        }
        Log("\n");
        if (iPlayMs) {
            if (iCompleteMs)
                Log("      play complete %d after %d ms of playing\n", iCompleteError, iCompleteMs - iPlayMs);
            else
                Log("      no play complete\n");
            Log("      position (played ms:position ms):");
            for (TInt i = 0; i < iSamples; ++i)
                Log(" %d:%d", iSampleMs[i], iSamplePosition[i]);
            Log("\n");
            if (iJob.frames) {
                Log("      PauseL %d, GetFrameL: %d frames, error %d%s", iPauseError, iFrames, iFrameError,
                    iFrameTimedOut                 ? ", gave up on a request after 3 s"
                        : iFrameRequestMs >= 0 ? ", a request never completed"
                                               : "");
                if (iFrames) {
                    Log(", mode %d, %dx%d, mean BGR %d %d %d, latency ms", iFrameMode, iFrameSize.iWidth,
                        iFrameSize.iHeight, iFrameMean[0], iFrameMean[1], iFrameMean[2]);
                    for (TInt i = 0; i < iFrames; ++i)
                        Log(" %d", iFrameLatencyMs[i]);
                }
                Log("\n");
            }
            if (iScreenCopied)
                Log("      screen copy: error %d, mean BGR %d %d %d\n", iScreenError, iScreenMean[0], iScreenMean[1],
                    iScreenMean[2]);
        }
        for (TInt i = 0; i < Min(iEvents, kEvents); ++i)
            Log("      event 0x%08x error %d at %d ms\n", static_cast<unsigned>(iEventType[i]), iEventError[i], iEventMs[i]);
    }

    const PlayerJob& iJob;
    RFs& iFs;
    RWsSession& iWs;
    CWsScreenDevice& iScreen;
    RWindow& iWindow;
    CVideoPlayerUtility* iUtility { nullptr };
    CVideoPlayerUtility2* iUtility2 { nullptr };
    bool iWindowAdded { false };
    CPeriodic* iTicker { nullptr };
    CActiveSchedulerWait iWait;
    TUint32 iStart { 0 };
    const char* iFailedAt { "" };
    TInt iError { 0 };
    TInt iOpenMs { 0 };
    TInt iPrepareMs { 0 };
    TInt iPlayMs { 0 };
    TInt iCompleteMs { 0 };
    TInt iCompleteError { 0 };
    TSize iSize;
    TReal32 iRate { 0 };
    TInt iBitrate { 0 };
    TInt iDurationMs { 0 };
    TBuf8<40> iMime;
    static const TInt kSamples = 48;
    TInt iSamples { 0 };
    TInt iSampleMs[kSamples] {};
    TInt iSamplePosition[kSamples] {};
    static const TInt kFrames = 5;
    TInt iFrames { 0 };
    bool iFrameAsked { false };
    bool iPaused { false };
    bool iFrameTimedOut { false };
    TInt iPauseError { 0 };
    TInt iFrameRequestMs { -1 };
    TInt iFrameError { 0 };
    TInt iFrameLatencyMs[kFrames] {};
    TSize iFrameSize;
    TInt iFrameMode { 0 };
    TInt iFrameMean[3] { -1, -1, -1 };
    bool iScreenCopied { false };
    TInt iScreenError { 0 };
    TInt iScreenMean[3] { -1, -1, -1 };
    static const TInt kEvents = 8;
    TInt iEvents { 0 };
    TInt32 iEventType[kEvents] {};
    TInt iEventError[kEvents] {};
    TInt iEventMs[kEvents] {};
};

void RunPlayerL(const PlayerJob& job)
{
    RFs fs;
    User::LeaveIfError(fs.Connect());
    CleanupClosePushL(fs);
    gPlayerPhase = "RFbsSession::Connect";
    User::LeaveIfError(RFbsSession::Connect());
    gPlayerPhase = "RWsSession::Connect";
    RWsSession ws;
    User::LeaveIfError(ws.Connect());
    CleanupClosePushL(ws);
    CWsScreenDevice* screen = new (ELeave) CWsScreenDevice(ws);
    CleanupStack::PushL(screen);
    User::LeaveIfError(screen->Construct());
    RWindowGroup group(ws);
    User::LeaveIfError(group.Construct(reinterpret_cast<TUint32>(&group), EFalse));
    CleanupClosePushL(group);
    // In front of the shell that started the probe.
    TInt front = group.SetOrdinalPositionErr(0, 10);
    if (front)
        Log("    %s: SetOrdinalPositionErr %d\n", job.label, front);
    RWindow window(ws);
    User::LeaveIfError(window.Construct(group, reinterpret_cast<TUint32>(&window)));
    CleanupClosePushL(window);
    window.SetExtent(TPoint(0, 0), screen->SizeInPixels());
    window.SetBackgroundColor(KRgbBlack);
    window.Activate();
    window.BeginRedraw();
    window.EndRedraw();
    ws.Flush();
    CPlayer* player = new (ELeave) CPlayer(job, fs, ws, *screen, window);
    CleanupStack::PushL(player);
    player->RunL();
    CleanupStack::PopAndDestroy(player);
    CleanupStack::PopAndDestroy(&window);
    CleanupStack::PopAndDestroy(&group);
    CleanupStack::Pop(screen);
    CBase::Delete(screen);
    CleanupStack::PopAndDestroy(&ws);
    RFbsSession::Disconnect();
    CleanupStack::PopAndDestroy(&fs);
    gPlayerPhase = "";
}

TInt PlayerThread(TAny* argument)
{
    CTrapCleanup* cleanup = CTrapCleanup::New();
    CActiveScheduler* scheduler = new CActiveScheduler;
    if (!cleanup || !scheduler)
        return KErrNoMemory;
    CActiveScheduler::Install(scheduler);
    const PlayerJob& job = *static_cast<PlayerJob*>(argument);
    TRAPD(error, RunPlayerL(job));
    if (error)
        Log("    %s: left with %d at %s\n", job.label, static_cast<int>(error), gPlayerPhase);
    CBase::Delete(scheduler);
    CBase::Delete(cleanup);
    REComSession::FinalClose();
    return error;
}

PlayerJob MakePlayerJob(const TText* path, bool utility2, bool frames = false)
{
    PlayerJob job { path, utility2, frames, "" };
    TPtrC name(path);
    TBuf8<40> file;
    file.Copy(name.Mid(name.LocateReverse('\\') + 1).Left(39));
    snprintf(job.label, sizeof job.label, "%s-%s%s", utility2 ? "player2" : "player",
        reinterpret_cast<const char*>(file.PtrZ()), frames ? "-frames" : "");
    return job;
}

void RunPlayer(const TText* path, bool utility2, bool frames = false)
{
    PlayerJob job = MakePlayerJob(path, utility2, frames);
    JobThreadHandle handle;
    gPlayerPhase = "starting";
    if (StartJob(PlayerThread, &job, gPlayerPhase, handle))
        FinishJob(handle, kJobTimeoutMicroseconds);
}

const TText* const kClip360 = _S("c:\\data\\devvideoprobe\\avc-main-640x360.mp4");
const TText* const kClip720 = _S("c:\\data\\devvideoprobe\\avc-high-1280x720.mp4");
const TText* const kClip1080 = _S("c:\\data\\devvideoprobe\\avc-high-1920x1080.mp4");

// The MMF players on clips with B-frames, then GetFrameL, then a player and an
// accelerated DevVideo decoder at once, each order.
void Players(RArray<DecoderEntry>& decoders, const Stream* ipp)
{
    Log("\nCVideoPlayerUtility with a window\n");
    RunPlayer(kClip360, false);
    RunPlayer(kClip720, false);
    RunPlayer(kClip1080, false);
    Log("\nCVideoPlayerUtility2 with a display window\n");
    RunPlayer(kClip720, true);
    RunPlayer(kClip1080, true);
    Log("\nGetFrameL while paused\n");
    RunPlayer(kClip720, false, true);
    RunPlayer(kClip720, true, true);
    if (!gAll)
        return;

    TInt accelerated = -1;
    for (TInt d = 0; d < decoders.Count() && accelerated < 0; ++d) {
        if (decoders[d].accelerated && ipp && Claims(decoders[d], ipp->mime))
            accelerated = d;
    }
    if (accelerated < 0)
        return;
    unsigned uid = static_cast<unsigned>(decoders[accelerated].uid.iUid);

    Log("\nCVideoPlayerUtility2 playing, then decoder 0x%08x starting 1.5 s later\n", uid);
    PlayerJob player = MakePlayerJob(kClip1080, true);
    JobThreadHandle playerThread;
    gPlayerPhase = "starting";
    if (StartJob(PlayerThread, &player, gPlayerPhase, playerThread)) {
        User::After(1500000);
        DecodeJob decode { decoders[accelerated].uid, ipp, 1, 0, false, "" };
        snprintf(decode.label, sizeof decode.label, "%08x-%s-beside-player", uid, ipp->name);
        RunJob(decode);
        FinishJob(playerThread, kJobTimeoutMicroseconds);
    }

    Log("\ndecoder 0x%08x decoding, then CVideoPlayerUtility starting 0.5 s later\n", uid);
    DecodeJob decode { decoders[accelerated].uid, ipp, 1, 0, false, "" };
    snprintf(decode.label, sizeof decode.label, "%08x-%s-before-player", uid, ipp->name);
    JobThreadHandle decodeThread;
    gPhase = "starting";
    if (StartJob(JobThread, &decode, gPhase, decodeThread)) {
        User::After(500000);
        RunPlayer(kClip720, false);
        FinishJob(decodeThread, kJobTimeoutMicroseconds);
    }
}

class CNullObserver : public CBase, public MMMFDevVideoPlayObserver {
public:
    // CBase's new takes the native user heap; free there, not with the C++ runtime.
    static void operator delete(TAny* pointer) noexcept { User::Free(pointer); }
    static void operator delete(TAny* pointer, TLeave) noexcept { User::Free(pointer); }
private:
    void MdvpoNewBuffers() override { }
    void MdvpoReturnPicture(TVideoPicture*) override { }
    void MdvpoSupplementalInformation(const TDesC8&, const TTimeIntervalMicroSeconds&, const TPictureId&) override { }
    void MdvpoPictureLoss() override { }
    void MdvpoPictureLoss(const TArray<TPictureId>&) override { }
    void MdvpoSliceLoss(TUint, TUint, const TPictureId&) override { }
    void MdvpoReferencePictureSelection(const TDesC8&) override { }
    void MdvpoTimedSnapshotComplete(TInt, TPictureData*, const TTimeIntervalMicroSeconds&, const TPictureId&) override { }
    void MdvpoNewPictures() override { }
    void MdvpoFatalError(TInt) override { }
    void MdvpoInitComplete(TInt) override { }
    void MdvpoStreamEnd() override { }
};

void RunL()
{
    RFs fs;
    User::LeaveIfError(fs.Connect());
    CleanupClosePushL(fs);

    RArray<DecoderEntry> decoders;
    {
        CNullObserver* observer = new (ELeave) CNullObserver;
        CleanupStack::PushL(observer);
        CMMFDevVideoPlay* devVideo = CMMFDevVideoPlay::NewL(*observer);
        CleanupStack::PushL(devVideo);
        TRAPD(error, ListL(*devVideo, decoders));
        if (error)
            Log("listing failed: %d\n", error);
        CleanupStack::PopAndDestroy(2, observer);
    }

    const TInt fixtureCount = sizeof kFixtures / sizeof kFixtures[0];
    Stream streams[fixtureCount];
    TInt loaded = 0;
    for (TInt i = 0; i < fixtureCount; ++i) {
        TPtrC path(kFixtures[i].path);
        if (Load(fs, path, kFixtures[i].mime, streams[loaded])) {
            streams[loaded].picture = kFixtures[i].picture;
            ++loaded;
        }
        else {
            Log("\nmissing or unreadable: ");
            LogDes(path);
            Log("\n");
            Release(streams[loaded]);
            streams[loaded] = Stream();
        }
    }

    DecodeAll(decoders, streams, loaded);
    const Stream* ipp = nullptr;
    for (TInt i = 0; i < loaded; ++i) {
        if (!strcmp(streams[i].name, "avc-main-ipp-640x360.264"))
            ipp = &streams[i];
    }
    if (ipp && gAll && !PastDeadline())
        Concurrency(decoders, *ipp);
    if (PastDeadline())
        Log("\nDevVideo decodes stopped at the %d s limit\n", kRunSeconds);
    Players(decoders, ipp);

    for (TInt i = 0; i < loaded; ++i)
        Release(streams[i]);
    for (TInt i = 0; i < decoders.Count(); ++i) {
        for (TInt m = 0; m < decoders[i].mimes.Count(); ++m)
            User::Free(decoders[i].mimes[m]);
        decoders[i].mimes.Close();
    }
    decoders.Close();
    CleanupStack::PopAndDestroy(&fs);
}

}

int main()
{
    gLog = fopen("c:/data/devvideoprobe.txt", "w");
    if (!gLog)
        return 1;
    HAL::Get(HALData::EFastCounterFrequency, gCounterFrequency);
    HAL::Get(HALData::ENanoTickPeriod, gTickPeriod);
    gDeadline = User::NTickCount() + kRunSeconds * (1000000 / (gTickPeriod > 0 ? gTickPeriod : 1000));
    TBuf<16> arguments;
    if (User::CommandLineLength() <= arguments.MaxLength())
        User::CommandLine(arguments);
    arguments.Trim();
    gAll = arguments.CompareF(_L("all")) == 0;
    Log("devvideoprobe start%s, fast counter %d Hz\n", gAll ? " (all)" : "", gCounterFrequency);

    CTrapCleanup* cleanup = CTrapCleanup::New();
    CActiveScheduler* scheduler = new CActiveScheduler;
    CActiveScheduler::Install(scheduler);
    TRAPD(error, RunL());
    Log("\ndone %d\n", error);
    CBase::Delete(scheduler);
    CBase::Delete(cleanup);
    REComSession::FinalClose();
    fclose(gLog);
    return 0;
}
