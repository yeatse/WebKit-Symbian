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

#include "VideoSurfaceSink.h"

#include <graphics/surfaceconfiguration.h>
#include <mmf/devvideo/devvideobase.h>

namespace {

bool SameFormat(const TUncompressedVideoFormat& a, const TUncompressedVideoFormat& b)
{
    if (a.iDataFormat != b.iDataFormat)
        return false;
    if (a.iDataFormat != EYuvRawData)
        return a == b;
    const TYuvFormat& x = a.iYuvFormat;
    const TYuvFormat& y = b.iYuvFormat;
    return x.iCoefficients == y.iCoefficients && x.iPattern == y.iPattern && x.iDataLayout == y.iDataLayout;
}

// The first decoder output the post-processor takes as input.
TUncompressedVideoFormat MatchFormatsL(CMMFDevVideoPlay& devVideo, THwDeviceId decoder, TUid postProcessor)
{
    RArray<TUncompressedVideoFormat> outputs;
    CleanupClosePushL(outputs);
    devVideo.GetOutputFormatListL(decoder, outputs);
    if (!outputs.Count())
        User::Leave(KErrNotSupported);
    CPostProcessorInfo* info = devVideo.PostProcessorInfoLC(postProcessor);
    const RArray<TUncompressedVideoFormat>& inputs = info->SupportedFormats();
    TUncompressedVideoFormat chosen = outputs[0];
    for (TInt i = 0; i < outputs.Count(); ++i) {
        TInt j = 0;
        while (j < inputs.Count() && !SameFormat(outputs[i], inputs[j]))
            ++j;
        if (j < inputs.Count()) {
            chosen = outputs[i];
            break;
        }
    }
    CleanupStack::PopAndDestroy(info);
    CleanupStack::PopAndDestroy(&outputs);
    return chosen;
}

} // namespace

CVideoSurfaceSink* CVideoSurfaceSink::NewL(MVideoSurfaceSinkObserver& observer, RWsSession& ws,
    CWsScreenDevice& screen, RWindow& window)
{
    CVideoSurfaceSink* self = new (ELeave) CVideoSurfaceSink(observer, ws, screen, window);
    CleanupStack::PushL(self);
    User::LeaveIfError(self->iWindowServer.Open());
    self->iDevVideo = CMMFDevVideoPlay::NewL(*self);
    self->iClock = CSystemClockSource::NewL();
    CleanupStack::Pop(self);
    return self;
}

CVideoSurfaceSink::CVideoSurfaceSink(MVideoSurfaceSinkObserver& observer, RWsSession& ws, CWsScreenDevice& screen,
    RWindow& window)
    : iObserver(observer)
    , iWs(ws)
    , iScreen(screen)
    , iWindow(window)
{
    iSurface = TSurfaceId::CreateNullId();
}

CVideoSurfaceSink::~CVideoSurfaceSink()
{
    // The post-processor destroys its surface with DevVideo; take it off the window first.
    HideSurface();
    CBase::Delete(iDevVideo);
    CBase::Delete(iClock);
    iWindowServer.Close();
}

void CVideoSurfaceSink::InitializeL(const TDesC8& mime, TUid decoder, TUid postProcessor)
{
    iStep = "SelectDecoderL";
    iDecoder = iDevVideo->SelectDecoderL(decoder);
    iStep = "SelectPostProcessorL";
    iPostProcessor = iDevVideo->SelectPostProcessorL(postProcessor);
    iStep = "SetInputFormatL(decoder)";
    CCompressedVideoFormat* format = CCompressedVideoFormat::NewL(mime);
    CleanupStack::PushL(format);
    iDevVideo->SetInputFormatL(iDecoder, *format, EDuCodedPicture, EDuElementaryStream, ETrue);
    CleanupStack::PopAndDestroy(format);
    iStep = "matching formats";
    TUncompressedVideoFormat picture = MatchFormatsL(*iDevVideo, iDecoder, postProcessor);
    iStep = "SetOutputFormatL(decoder)";
    iDevVideo->SetOutputFormatL(iDecoder, picture);
    iStep = "SetInputFormatL(post-processor)";
    iDevVideo->SetInputFormatL(iPostProcessor, picture);
    iStep = "SetVideoDestScreenL";
    iDevVideo->SetVideoDestScreenL(ETrue);
    iDevVideo->SetClockSource(iClock);
    iDevVideo->SynchronizeDecoding(ETrue);
    iStep = "surface custom interface";
    iSurfaceSupport = static_cast<MMMFVideoSurfaceSupport*>(
        iDevVideo->CustomInterface(iPostProcessor, KUidMMFVideoSurfaceSupport));
    if (!iSurfaceSupport)
        User::Leave(KErrNotSupported);
    iSurfaceSupport->MmvssSetObserver(*this);
    iSurfaceSupport->MmvssUseSurfaces();
    iStep = "Initialize";
    iDevVideo->Initialize();
}

void CVideoSurfaceSink::Start()
{
    iClock->Reset();
    iDevVideo->Start();
}

TBool CVideoSurfaceSink::WriteL(const TDesC8& data, TInt64 decodingTimestamp, TInt64 presentationTimestamp)
{
    TVideoInputBuffer* buffer = iDevVideo->GetBufferL(data.Length());
    if (!buffer) {
        iWaitingForInput = true;
        return EFalse;
    }
    buffer->iData.Copy(data);
    buffer->iOptions = TVideoInputBuffer::EDecodingTimestamp | TVideoInputBuffer::EPresentationTimestamp;
    buffer->iDecodingTimestamp = decodingTimestamp;
    buffer->iPresentationTimestamp = presentationTimestamp;
    iDevVideo->WriteCodedDataL(buffer);
    return ETrue;
}

void CVideoSurfaceSink::InputEnd() { iDevVideo->InputEnd(); }

void CVideoSurfaceSink::Pause()
{
    iClock->Suspend();
    iDevVideo->Pause();
}

void CVideoSurfaceSink::Resume()
{
    iClock->Resume();
    iDevVideo->Resume();
}

TInt64 CVideoSurfaceSink::ClockTime() { return iClock->Time().Int64(); }

void CVideoSurfaceSink::GetPictureCounters(CMMFDevVideoPlay::TPictureCounters& counters)
{
    iDevVideo->GetPictureCounters(counters);
}

void CVideoSurfaceSink::ShowSurface()
{
    TVideoAspectRatio aspect;
    TRAPD(error, iSurfaceSupport->MmvssGetSurfaceParametersL(iSurface, iCropRect, aspect));
    if (!error) {
        error = iWindowServer.RegisterSurface(iWs, iScreen.GetScreenNumber(), iSurface);
        TSurfaceConfiguration configuration;
        if (!error)
            error = configuration.SetSurfaceId(iSurface);
        if (!error)
            error = iWindowServer.SetBackgroundSurface(iWindow, configuration, ETrue);
    }
    if (error) {
        iObserver.SinkFailed(error);
        return;
    }
    iSurfaceShown = true;
    iWs.Flush();
}

void CVideoSurfaceSink::HideSurface()
{
    if (!iSurfaceShown)
        return;
    iSurfaceShown = false;
    iWindowServer.RemoveBackgroundSurface(iWindow, ETrue);
    iWindowServer.UnregisterSurface(iWs, iScreen.GetScreenNumber(), iSurface);
    iWs.Flush();
    TRAP_IGNORE(iSurfaceSupport->MmvssSurfaceRemovedL(iSurface));
}

void CVideoSurfaceSink::MdvpoNewBuffers()
{
    if (!iWaitingForInput)
        return;
    iWaitingForInput = false;
    iObserver.SinkWantsInput();
}

// Only reached when the post-processor does not display the pictures itself.
void CVideoSurfaceSink::MdvpoNewPictures()
{
    for (;;) {
        TVideoPicture* picture = nullptr;
        TRAPD(error, picture = iDevVideo->NextPictureL());
        if (error || !picture)
            return;
        iDevVideo->ReturnPicture(picture);
    }
}

void CVideoSurfaceSink::MdvpoFatalError(TInt error) { iObserver.SinkFailed(error); }
void CVideoSurfaceSink::MdvpoInitComplete(TInt error) { iObserver.SinkInitialized(error); }
void CVideoSurfaceSink::MdvpoStreamEnd() { iObserver.SinkEnded(); }

void CVideoSurfaceSink::MmvsoSurfaceCreated()
{
    ++iSurfaceEvents;
    HideSurface();
    ShowSurface();
}

void CVideoSurfaceSink::MmvsoSurfaceParametersChanged()
{
    ++iSurfaceEvents;
    TVideoAspectRatio aspect;
    TRAP_IGNORE(iSurfaceSupport->MmvssGetSurfaceParametersL(iSurface, iCropRect, aspect));
}

void CVideoSurfaceSink::MmvsoRemoveSurface()
{
    ++iSurfaceEvents;
    HideSurface();
}
