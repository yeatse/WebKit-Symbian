#include "MediaPlayers.h"

#include "BrowserLog.h"
#include "VideoLibrary.h"

#include <e32debug.h>
#include <f32file.h>
#include <graphics/surface.h>
#include <mdaaudiosampleplayer.h>
#include <surfaceeventhandler.h>
#include <videoplayer2.h>
#include <cmath>
#include <limits>
#include <w32std.h>

using namespace WebKitSymbian;

namespace {

const TReal KMicrosecondsPerSecond = 1000000;

// Loud enough to hear, quiet enough not to startle on the device's speaker.
const TInt KDefaultMediaVolumeLevel = 4;
_LIT(KMediaVolumeFile, "C:\\Data\\WebKit\\media-volume");
TInt gMediaVolumeLevel = -1; // Not read yet.

// The engine process has no CONE environment to take one from.
struct TFileSession {
    TFileSession() { iFs.Connect(); }
    ~TFileSession() { iFs.Close(); }
    RFs iFs;
};

TInt ReadMediaVolumeLevel()
{
    TInt level = KDefaultMediaVolumeLevel;
    TFileSession session;
    RFile file;
    if (file.Open(session.iFs, KMediaVolumeFile, EFileRead | EFileShareReadersOrWriters) == KErrNone) {
        TBuf8<8> text;
        TInt stored;
        if (file.Read(text) == KErrNone && TLex8(text).Val(stored) == KErrNone && stored >= 0 && stored <= KMediaVolumeSteps)
            level = stored;
        file.Close();
    }
    return level;
}

void WriteMediaVolumeLevel(TInt aLevel)
{
    TFileSession session;
    RFile file;
    if (file.Replace(session.iFs, KMediaVolumeFile, EFileWrite) != KErrNone)
        return;
    TBuf8<8> text;
    text.Num(aLevel);
    file.Write(text);
    file.Close();
}

// A player, which applies the browser's media volume again when it changes.
// Players are made, used and deleted on the UI thread.
class TMediaVolumeListener {
public:
    virtual void ApplyMediaVolume() = 0;

    static void ApplyToAll()
    {
        for (TMediaVolumeListener* listener = sFirst; listener; listener = listener->iNext)
            listener->ApplyMediaVolume();
    }

protected:
    TMediaVolumeListener()
        : iNext(sFirst)
    {
        if (iNext)
            iNext->iPrevious = this;
        sFirst = this;
    }

    ~TMediaVolumeListener()
    {
        if (iPrevious)
            iPrevious->iNext = iNext;
        else
            sFirst = iNext;
        if (iNext)
            iNext->iPrevious = iPrevious;
    }

    // The page's volume, 0 to 1, scaled by the browser's, in 0..aMaxVolume.
    static TInt DeviceVolume(double aVolume, TInt aMaxVolume)
    {
        return static_cast<TInt>(aVolume * MediaVolumeLevel() * aMaxVolume / KMediaVolumeSteps + 0.5);
    }

private:
    static TMediaVolumeListener* sFirst;
    TMediaVolumeListener* iPrevious { nullptr };
    TMediaVolumeListener* iNext;
};

TMediaVolumeListener* TMediaVolumeListener::sFirst = nullptr;

// The engine's UTF-8 path, "C:/Data/x.mp3", as a file name.
TFileName FileNameL(const char* aPath)
{
    TFileName name;
    const unsigned char* c = reinterpret_cast<const unsigned char*>(aPath);
    while (*c) {
        unsigned character = *c++;
        unsigned extra = 0, minimum = 0;
        if (character >= 0xf0 && character <= 0xf4) { extra = 3; minimum = 0x10000; character &= 7; }
        else if (character >= 0xe0 && character <= 0xef) { extra = 2; minimum = 0x800; character &= 15; }
        else if (character >= 0xc2 && character <= 0xdf) { extra = 1; minimum = 0x80; character &= 31; }
        else if (character >= 0x80) User::Leave(KErrArgument);
        for (unsigned i = 0; i < extra; ++i) {
            if ((*c & 0xc0) != 0x80) User::Leave(KErrArgument);
            character = (character << 6) | (*c++ & 63);
        }
        if (character < minimum || character > 0x10ffff || (character >= 0xd800 && character <= 0xdfff))
            User::Leave(KErrArgument);
        unsigned units = character > 0xffff ? 2 : 1;
        if (name.Length() + units > name.MaxLength()) User::Leave(KErrBadName);
        if (units == 2) {
            character -= 0x10000;
            name.Append(TChar(0xd800 | (character >> 10)));
            name.Append(TChar(0xdc00 | (character & 1023)));
        } else
            name.Append(TChar(character == '/' ? '\\' : character));
    }
    return name;
}

double Seconds(const TTimeIntervalMicroSeconds& aTime)
{
    return I64REAL(aTime.Int64()) / KMicrosecondsPerSecond;
}

TTimeIntervalMicroSeconds Microseconds(double aSeconds)
{
    return TTimeIntervalMicroSeconds(static_cast<TInt64>(aSeconds * KMicrosecondsPerSecond));
}

// The download, written and read through handles that share the file. The
// session is shared with the MMF server, which reads the file in its own
// process.
class TMediaFile {
public:
    void Close()
    {
        iReader.Close();
        iWriter.Close();
        iFs.Close();
    }

    TInt Create(const char* aPath)
    {
        TRAPD(error, {
            User::LeaveIfError(Connect());
            User::LeaveIfError(iWriter.Replace(iFs, FileNameL(aPath), EFileWrite | EFileShareReadersOrWriters));
        });
        return error;
    }

    TInt Append(const char* aData, unsigned aLength)
    {
        if (aLength > static_cast<unsigned>(KMaxTInt)) return KErrArgument;
        TInt error = iWriter.Write(TPtrC8(reinterpret_cast<const TUint8*>(aData), aLength));
        if (error)
            return error;
        // Flushing every chunk of a download kept the UI thread on the flash
        // for 19 s of a YouTube video's start, 25 ms at a time. The player
        // reads through the file server, which holds the unflushed data too;
        // the caller flushes before it opens the file and at the end.
        iUnflushed += aLength;
        TUint32 now = User::NTickCount();
        if (iUnflushed < KFlushBytes && now - iLastFlush < KFlushTicks)
            return KErrNone;
        return Flush();
    }

    TInt Flush()
    {
        iUnflushed = 0;
        iLastFlush = User::NTickCount();
        return iWriter.SubSessionHandle() ? iWriter.Flush() : KErrNone;
    }

    void CloseWriter() { iWriter.Close(); }

    // A handle to the file for the player, which must have closed the last one.
    const RFile& ReaderL(const char* aPath)
    {
        User::LeaveIfError(Connect());
        iReader.Close();
        User::LeaveIfError(iReader.Open(iFs, FileNameL(aPath), EFileRead | EFileShareReadersOrWriters));
        return iReader;
    }

private:
    TInt Connect()
    {
        if (iFs.Handle())
            return KErrNone;
        TInt error = iFs.Connect();
        if (!error)
            error = iFs.ShareProtected();
        return error;
    }

    static const TUint KFlushBytes = 512 * 1024;
    // In nanokernel ticks, a millisecond each on the phones: two seconds.
    static const TUint32 KFlushTicks = 2000;

    RFs iFs;
    RFile iWriter;
    RFile iReader;
    TUint iUnflushed { 0 };
    TUint32 iLastFlush { 0 };
};

// These adapters use ordinary C++ ownership from WebCore. Do not inherit
// CBase's User::AllocZ operator new while their virtual delete uses the
// browser's portable allocator. The native utility objects keep their own ABI.
class CAudioPlayer final : public MediaPlayer, public MMdaAudioPlayerCallback, private TMediaVolumeListener {
public:
    explicit CAudioPlayer(MediaPlayerClient& aClient)
        : iClient(aClient)
    {
    }

    ~CAudioPlayer()
    {
        if (iUtility)
            iUtility->Close();
        delete iUtility;
        iFile.Close();
    }

    int createFile(const char* aPath) final { return iFile.Create(aPath); }
    int appendToFile(const char* aData, unsigned aLength) final { return iFile.Append(aData, aLength); }
    int flushFile() final { return iFile.Flush(); }
    void closeFile() final { iFile.CloseWriter(); }

    void open(const char* aPath) final
    {
        iOpened = EFalse;
        TRAPD(error, {
            if (iUtility)
                iUtility->Close();
            else
                iUtility = CMdaAudioPlayerUtility::NewL(*this);
            iUtility->OpenFileL(iFile.ReaderL(aPath));
        });
        if (error)
            iClient.mediaPlayerOpened(error, 0, 0, 0, false);
    }

    int play() final { if (!iOpened) return KErrNotReady; iUtility->Play(); return KErrNone; }
    int pause() final { return iOpened ? iUtility->Pause() : KErrNotReady; }

    int position(double& aSeconds) const final
    {
        if (!iOpened) return KErrNotReady;
        TTimeIntervalMicroSeconds position(0);
        TInt error = iUtility->GetPosition(position);
        if (!error) aSeconds = Seconds(position);
        return error;
    }

    int setPosition(double aSeconds) final
    {
        if (!iOpened) return KErrNotReady;
        if (!std::isfinite(aSeconds) || aSeconds < 0) return KErrArgument;
        iUtility->SetPosition(Microseconds(aSeconds));
        return KErrNone;
    }

    int setVolume(double aVolume) final
    {
        if (!std::isfinite(aVolume) || aVolume < 0 || aVolume > 1) return KErrArgument;
        iVolume = aVolume;
        return iOpened ? iUtility->SetVolume(DeviceVolume(aVolume, iUtility->MaxVolume())) : KErrNone;
    }

    void ApplyMediaVolume() final { setVolume(iVolume); }

    // MMdaAudioPlayerCallback
    void MapcInitComplete(TInt aError, const TTimeIntervalMicroSeconds& aDuration) final
    {
        iOpened = !aError;
        if (iOpened) aError = setVolume(iVolume);
        iClient.mediaPlayerOpened(aError, aError ? 0 : Seconds(aDuration), 0, 0, !aError);
    }

    void MapcPlayComplete(TInt aError) final { iClient.mediaPlayerEnded(aError); }

private:
    MediaPlayerClient& iClient;
    TMediaFile iFile;
    CMdaAudioPlayerUtility* iUtility { nullptr };
    TBool iOpened { EFalse };
    double iVolume { 1 };
};

class CVideoPlayer final : public MediaPlayer, public MVideoPlayerUtilityObserver, private MMMFSurfaceEventHandler, private TMediaVolumeListener {
public:
    CVideoPlayer(MediaPlayerClient& aClient, MNativeVideoWindow& aWindow)
        : iClient(aClient)
        , iNativeVideoWindow(aWindow)
        , iWindow(aWindow.ShowsVideoSurface() ? nullptr : &aWindow.VideoWindow())
        , iNextPlayer(sPlayers)
    {
        sPlayers = this;
    }

    ~CVideoPlayer()
    {
        CVideoPlayer** link = &sPlayers;
        while (*link != this)
            link = &(*link)->iNextPlayer;
        *link = iNextPlayer;
        RemoveDisplay();
        if (iUtility)
            iUtility->Close();
        delete iUtility;
        iFile.Close();
    }

    int createFile(const char* aPath) final { return iFile.Create(aPath); }
    int appendToFile(const char* aData, unsigned aLength) final { return iFile.Append(aData, aLength); }
    int flushFile() final { return iFile.Flush(); }
    void closeFile() final { iFile.CloseWriter(); }

    void open(const char* aPath) final
    {
        iPrepared = EFalse;
        iPlaying = EFalse;
        RemoveDisplay();
        TRAPD(error, {
            if (iUtility) {
                iUtility->Close();
            } else {
                // Hidden (an empty clip) until the page paints the element.
                LoadVideoLibraryL();
                iUtility = CVideoPlayerUtility2::NewL(*this, EMdaPriorityNormal, EMdaPriorityPreferenceTimeAndQuality);
            }
            iUtility->OpenFileL(iFile.ReaderL(aPath));
        });
        if (error)
            iClient.mediaPlayerOpened(error, 0, 0, 0, false);
    }

    int play() final
    {
        if (!iPrepared) return KErrNotReady;
        iUtility->Play();
        iPlaying = ETrue;
        if (!iWindow)
            UpdateSurface(ETrue);
        return KErrNone;
    }

    int pause() final
    {
        if (!iPrepared) return KErrNotReady;
        TRAPD(error, iUtility->PauseL());
        if (!error) iPlaying = EFalse;
        return error;
    }

    int position(double& aSeconds) const final
    {
        if (!iPrepared) return KErrNotReady;
        TTimeIntervalMicroSeconds position(0);
        TRAPD(error, position = iUtility->PositionL());
        if (!error) aSeconds = Seconds(position);
        return error;
    }

    int setPosition(double aSeconds) final
    {
        if (!iPrepared) return KErrNotReady;
        if (!std::isfinite(aSeconds) || aSeconds < 0) return KErrArgument;
        TBool playing = iPlaying;
        TInt error = playing ? pause() : KErrNone;
        if (error) return error;
        TRAP(error, iUtility->SetPositionL(Microseconds(aSeconds)));
        if (!error && playing) error = play();
        return error;
    }

    int setVolume(double aVolume) final
    {
        if (!std::isfinite(aVolume) || aVolume < 0 || aVolume > 1) return KErrArgument;
        iVolume = aVolume;
        if (!iPrepared || !iHasAudio) return KErrNone;
        TRAPD(error, iUtility->SetVolumeL(DeviceVolume(aVolume, iUtility->MaxVolume())));
        return error;
    }

    void ApplyMediaVolume() final { setVolume(iVolume); }

    int setVideoRect(const Rect& aRect, const Rect& aClip) final
    {
        iRect = TRect(TPoint(aRect.x, aRect.y), TSize(aRect.width, aRect.height));
        iClip = TRect(TPoint(aClip.x, aClip.y), TSize(aClip.width, aClip.height));
        return UpdateDisplayWindow();
    }

    // MVideoPlayerUtilityObserver
    void MvpuoOpenComplete(TInt aError) final
    {
        if (aError) {
            iClient.mediaPlayerOpened(aError, 0, 0, 0, false);
            return;
        }
        iUtility->Prepare();
    }

    void MvpuoPrepareComplete(TInt aError) final
    {
        TSize size(0, 0);
        TTimeIntervalMicroSeconds duration(0);
        if (!aError) {
            TRAP(aError, {
                iUtility->VideoFrameSizeL(size);
                duration = iUtility->DurationL();
                iHasAudio = iUtility->AudioEnabledL();
            });
        }
        if (!aError) {
            iPrepared = ETrue;
            aError = setVolume(iVolume);
            if (!aError && !iWindow) {
                // Without a picture there is still the sound.
                TRAPD(error, iUtility->AddDisplayL(iNativeVideoWindow.VideoSession(), KVideoDisplay, *this));
                iDisplayAdded = !error;
                BrowserLog("video: %dx%d prepared, display added (%d)", size.iWidth, size.iHeight, error);
            }
            if (!aError) aError = UpdateDisplayWindow();
        }
        if (aError) iPrepared = EFalse;
        iClient.mediaPlayerOpened(aError, aError ? 0 : Seconds(duration), size.iWidth, size.iHeight, !aError && iHasAudio);
    }

    void MvpuoFrameReady(CFbsBitmap&, TInt) final { }

    void MvpuoPlayComplete(TInt aError) final
    {
        iPlaying = EFalse;
        iClient.mediaPlayerEnded(aError);
    }

    void MvpuoEvent(const TMMFEvent& aEvent) final
    {
        if (aEvent.iErrorCode != KErrNone)
            BrowserLog("video: event %08x (%d)", unsigned(aEvent.iEventType.iUid), aEvent.iErrorCode);
        if (aEvent.iErrorCode != KErrNone) iClient.mediaPlayerEnded(aEvent.iErrorCode);
    }

private:
    static const TInt KVideoDisplay = 0;

    // MMMFSurfaceEventHandler
    void MmsehSurfaceCreated(TInt, const TSurfaceId& aId, const TRect& aCropRect, TVideoAspectRatio aAspectRatio) final
    {
        BrowserLog("video: surface %08x:%08x:%08x:%08x crop=%d,%d,%d,%d aspect=%d:%d", unsigned(aId.iInternal[0]), unsigned(aId.iInternal[1]),
            unsigned(aId.iInternal[2]), unsigned(aId.iInternal[3]), aCropRect.iTl.iX, aCropRect.iTl.iY, aCropRect.iBr.iX, aCropRect.iBr.iY,
            int(aAspectRatio.iNumerator), int(aAspectRatio.iDenominator));
        iSurface = aId;
        MmsehSurfaceParametersChanged(aId, aCropRect, aAspectRatio);
    }

    void MmsehSurfaceParametersChanged(const TSurfaceId&, const TRect& aCropRect, TVideoAspectRatio aAspectRatio) final
    {
        iCrop = aCropRect;
        iAspectRatio = aAspectRatio;
        UpdateSurface();
    }

    void MmsehRemoveSurface(const TSurfaceId&) final
    {
        BrowserLog("video: surface removed");
        iSurface = TSurfaceId::CreateNullId();
        UpdateSurface();
    }

    void RemoveDisplay()
    {
        if (iWindowAdded && iUtility)
            iUtility->RemoveDisplayWindow(*iWindow);
        iWindowAdded = EFalse;
        if (iDisplayAdded)
            iUtility->RemoveDisplay(KVideoDisplay);
        iDisplayAdded = EFalse;
        iSurface = TSurfaceId::CreateNullId();
        if (!iWindow)
            UpdateSurface();
    }

    // One video shows at a time: the last one that started playing in view, and
    // when that goes, another in view.
    void UpdateSurface(TBool aTakeOver = EFalse)
    {
        TRect extent, viewport;
        if (!SurfacePlace(extent, viewport)) {
            if (sShown != this)
                return;
            sShown = nullptr;
            iNativeVideoWindow.VideoSurfaceChanged(nullptr, TRect(), TRect());
            for (TInt playing = 1; playing >= 0 && !sShown; --playing) {
                for (CVideoPlayer* player = sPlayers; player && !sShown; player = player->iNextPlayer) {
                    if (player != this && !player->iWindow && (player->iPlaying || !playing))
                        player->UpdateSurface();
                }
            }
            return;
        }
        if (sShown && sShown != this) {
            if (!aTakeOver)
                return;
            if (&sShown->iNativeVideoWindow != &iNativeVideoWindow)
                sShown->iNativeVideoWindow.VideoSurfaceChanged(nullptr, TRect(), TRect());
        }
        sShown = this;
        iNativeVideoWindow.VideoSurfaceChanged(&iSurface, extent, viewport);
    }

    // As much of the video as iClip has room for, in the video's shape.
    TBool SurfacePlace(TRect& aExtent, TRect& aViewport) const
    {
        const double videoWidth = double(iCrop.Width()) * iAspectRatio.iNumerator;
        const double videoHeight = double(iCrop.Height()) * iAspectRatio.iDenominator;
        if (iSurface.IsNull() || iRect.IsEmpty() || iClip.IsEmpty() || videoWidth <= 0 || videoHeight <= 0)
            return EFalse;
        TRect whole(iRect);
        // The page's own rounding must not leave a line along an edge.
        const TInt width = std::lround(iRect.Height() * videoWidth / videoHeight);
        const TInt height = std::lround(iRect.Width() * videoHeight / videoWidth);
        if (width < iRect.Width() - 2)
            whole.Shrink((iRect.Width() - width) / 2, 0);
        else if (height < iRect.Height() - 2)
            whole.Shrink(0, (iRect.Height() - height) / 2);
        aExtent = whole;
        aExtent.Intersection(iClip);
        if (aExtent.IsEmpty())
            return EFalse;
        const double x = double(iCrop.Width()) / whole.Width();
        const double y = double(iCrop.Height()) / whole.Height();
        const TPoint start = aExtent.iTl - whole.iTl;
        const TPoint end = aExtent.iBr - whole.iTl;
        aViewport = TRect(iCrop.iTl.iX + TInt(start.iX * x), iCrop.iTl.iY + TInt(start.iY * y),
            iCrop.iTl.iX + TInt(std::lround(end.iX * x)), iCrop.iTl.iY + TInt(std::lround(end.iY * y)));
        aViewport.Intersection(iCrop);
        return !aViewport.IsEmpty();
    }

    TInt UpdateDisplayWindow()
    {
        if (!iUtility || !iPrepared) return KErrNone;
        if (!iWindow) {
            UpdateSurface();
            return KErrNone;
        }
        if (iClip.IsEmpty()) {
            if (iWindowAdded) iUtility->RemoveDisplayWindow(*iWindow);
            iWindowAdded = EFalse;
            return KErrNone;
        }
        if (!iWindowAdded) {
            TInt error = iNativeVideoWindow.PrepareNativeVideoWindow();
            if (error != KErrNone)
                return error;
        }
        TRAPD(error, {
            if (!iWindowAdded) {
                iUtility->AddDisplayWindowL(iNativeVideoWindow.VideoSession(), iNativeVideoWindow.VideoDevice(), *iWindow, iRect, iClip);
                iWindowAdded = ETrue;
            } else {
                iUtility->SetVideoExtentL(*iWindow, iRect);
                iUtility->SetWindowClipRectL(*iWindow, iClip);
            }
        });
        if (error)
            BrowserLog("video: not shown in the window (%d)", error);
        return error;
    }

    MediaPlayerClient& iClient;
    MNativeVideoWindow& iNativeVideoWindow;
    RWindow* iWindow; // null if the embedding shows the surface
    TSurfaceId iSurface { TSurfaceId::CreateNullId() };
    TRect iCrop;
    TVideoAspectRatio iAspectRatio { 1, 1 };
    TBool iDisplayAdded { EFalse };
    TMediaFile iFile;
    CVideoPlayerUtility2* iUtility { nullptr };
    TRect iRect;
    TRect iClip;
    TBool iPrepared { EFalse };
    TBool iWindowAdded { EFalse };
    TBool iHasAudio { EFalse };
    TBool iPlaying { EFalse };
    double iVolume { 1 };

    static CVideoPlayer* sPlayers;
    static CVideoPlayer* sShown; // of those without a window
    CVideoPlayer* iNextPlayer;
};

CVideoPlayer* CVideoPlayer::sPlayers = nullptr;
CVideoPlayer* CVideoPlayer::sShown = nullptr;

} // namespace

MediaPlayer* CreateMediaPlayer(MNativeVideoWindow& aWindow, MediaPlayerClient& aClient, bool aHasVideo)
{
    if (aHasVideo)
        return new CVideoPlayer(aClient, aWindow);
    return new CAudioPlayer(aClient);
}

TInt MediaVolumeLevel()
{
    if (gMediaVolumeLevel < 0) {
        gMediaVolumeLevel = ReadMediaVolumeLevel();
        WebView::setWebAudioVolume(double(gMediaVolumeLevel) / KMediaVolumeSteps);
    }
    return gMediaVolumeLevel;
}

TInt SetMediaVolumeLevel(TInt aLevel)
{
    aLevel = Max(0, Min(aLevel, KMediaVolumeSteps));
    if (aLevel != MediaVolumeLevel()) {
        gMediaVolumeLevel = aLevel;
        WriteMediaVolumeLevel(aLevel);
        WebView::setWebAudioVolume(double(aLevel) / KMediaVolumeSteps);
        TMediaVolumeListener::ApplyToAll();
    }
    return aLevel;
}
