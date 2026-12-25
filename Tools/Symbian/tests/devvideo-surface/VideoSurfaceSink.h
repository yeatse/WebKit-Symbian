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

#pragma once

#include <e32base.h>
#include <graphics/surface.h>
#include <mmf/common/mmfvideo.h>
#include <mmf/devvideo/devvideoplay.h>
#include <w32std.h>

#include "ScreenPlayWindowServer.h"

// The post-processor surface custom interface of Symbian^3, missing from the SDK headers.
const TUid KUidMMFVideoSurfaceSupport = { 0x1028340E };

class MMMFVideoSurfaceObserver {
public:
    virtual void MmvsoSurfaceCreated() = 0;
    virtual void MmvsoSurfaceParametersChanged() = 0;
    virtual void MmvsoRemoveSurface() = 0;
};

class MMMFVideoSurfaceSupport {
public:
    virtual void MmvssUseSurfaces() = 0;
    virtual void MmvssSetObserver(MMMFVideoSurfaceObserver&) = 0;
    virtual void MmvssGetSurfaceParametersL(TSurfaceId&, TRect& aCropRect, TVideoAspectRatio&) = 0;
    virtual void MmvssSurfaceRemovedL(const TSurfaceId&) = 0;
};

class MVideoSurfaceSinkObserver {
public:
    virtual void SinkInitialized(TInt error) = 0;
    // Input buffers are free again after WriteL returned EFalse.
    virtual void SinkWantsInput() = 0;
    virtual void SinkEnded() = 0;
    virtual void SinkFailed(TInt error) = 0;
};

// Decodes compressed video with a DevVideo decoder and shows it through a
// post-processor on the background surface of a window, each picture at its
// presentation time on the sink's clock. The decoder and the post-processor
// handle reordering; the client writes coded pictures in decoding order.
class CVideoSurfaceSink : public CBase, public MMMFDevVideoPlayObserver, public MMMFVideoSurfaceObserver {
public:
    // CBase's new takes the native user heap; free there, not with the C++ runtime.
    static void operator delete(TAny* pointer) noexcept { User::Free(pointer); }
    static void operator delete(TAny* pointer, TLeave) noexcept { User::Free(pointer); }

    static CVideoSurfaceSink* NewL(MVideoSurfaceSinkObserver&, RWsSession&, CWsScreenDevice&, RWindow&);
    ~CVideoSurfaceSink();

    // Configures the pair and starts the asynchronous initialization; leaves
    // with the step that failed recorded in FailedStep().
    void InitializeL(const TDesC8& mime, TUid decoder, TUid postProcessor);
    // Starts decoding with the clock at zero.
    void Start();
    // Copies one coded picture with its timestamps in microseconds. Returns
    // EFalse when no input buffer is free.
    TBool WriteL(const TDesC8& data, TInt64 decodingTimestamp, TInt64 presentationTimestamp);
    void InputEnd();
    void Pause();
    void Resume();

    TInt64 ClockTime();
    void GetPictureCounters(CMMFDevVideoPlay::TPictureCounters&);
    const char* FailedStep() const { return iStep; }
    const TSurfaceId& Surface() const { return iSurface; }
    const TRect& CropRect() const { return iCropRect; }
    TInt SurfaceEvents() const { return iSurfaceEvents; }

private:
    CVideoSurfaceSink(MVideoSurfaceSinkObserver&, RWsSession&, CWsScreenDevice&, RWindow&);
    void ShowSurface();
    void HideSurface();

    void MdvpoNewBuffers() override;
    void MdvpoReturnPicture(TVideoPicture*) override { }
    void MdvpoSupplementalInformation(const TDesC8&, const TTimeIntervalMicroSeconds&, const TPictureId&) override { }
    void MdvpoPictureLoss() override { }
    void MdvpoPictureLoss(const TArray<TPictureId>&) override { }
    void MdvpoSliceLoss(TUint, TUint, const TPictureId&) override { }
    void MdvpoReferencePictureSelection(const TDesC8&) override { }
    void MdvpoTimedSnapshotComplete(TInt, TPictureData*, const TTimeIntervalMicroSeconds&, const TPictureId&) override { }
    void MdvpoNewPictures() override;
    void MdvpoFatalError(TInt) override;
    void MdvpoInitComplete(TInt) override;
    void MdvpoStreamEnd() override;

    void MmvsoSurfaceCreated() override;
    void MmvsoSurfaceParametersChanged() override;
    void MmvsoRemoveSurface() override;

    MVideoSurfaceSinkObserver& iObserver;
    RWsSession& iWs;
    CWsScreenDevice& iScreen;
    RWindow& iWindow;
    RScreenPlayWindowServer iWindowServer;
    CMMFDevVideoPlay* iDevVideo { nullptr };
    CSystemClockSource* iClock { nullptr };
    THwDeviceId iDecoder { 0 };
    THwDeviceId iPostProcessor { 0 };
    MMMFVideoSurfaceSupport* iSurfaceSupport { nullptr };
    TSurfaceId iSurface;
    TRect iCropRect;
    bool iSurfaceShown { false };
    bool iWaitingForInput { false };
    TInt iSurfaceEvents { 0 };
    const char* iStep { "" };
};
