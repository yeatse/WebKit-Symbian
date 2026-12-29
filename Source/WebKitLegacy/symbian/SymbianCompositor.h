/* Copyright (C) 2026 The symbian-webkit authors. All rights reserved.
 * SPDX-License-Identifier: BSD-2-Clause
 */
#pragma once

#if USE(GRAPHICS_LAYER_TEXTURE_MAPPER)
#include <WebCore/GraphicsLayerClient.h>
#include "PresentationThread.h"
#include "WebKitSymbianFrameStats.h"
#include <WebCore/Timer.h>
#include <cstdint>
#include <memory>
#include <wtf/MonotonicTime.h>
#include <wtf/RefPtr.h>
#include <wtf/WeakHashMap.h>
#include <wtf/symbian/MainThreadProfile.h>

namespace WebCore {
class Damage;
class GLContext;
class GraphicsLayer;
class RenderLayer;
class RenderView;
class ScrollableArea;
class SkiaCompositingLayer;
class TextureMapper;
}

namespace WebKitSymbian {
class WebViewImpl;

class SymbianCompositor final : public WebCore::GraphicsLayerClient, private PresentationThread::Client {
public:
    static std::unique_ptr<SymbianCompositor> create(WebViewImpl&, void* nativeWindow);
    ~SymbianCompositor();
    void setRootLayer(WebCore::GraphicsLayer*);
    void setOverlayLayer(WebCore::GraphicsLayer*);
    void invalidate(const WebCore::IntRect&);
    void scheduleRenderingUpdate();
    // The next frame starts at once, even while idle frames are slowed down.
    void noteInput();
    bool resize();
    bool render();
    // The last frame in premultiplied ARGB words. False if only software painting has it.
    bool readPicture(uint8_t* pixels, int stride);
    void prepareForDestruction();
    // The number of a box if the presentation thread scrolls it.
    std::optional<uint32_t> presentedScroller(const WebCore::RenderLayer&);
    // Off keeps a context of the compositor's own beside Skia's.
    static void setSharedGLContextEnabled(bool);

private:
    explicit SymbianCompositor(WebViewImpl&, void*);
    bool initialize();
    void updateChildren();
    void notifyFlushRequired(const WebCore::GraphicsLayer*) final;
    void notifySubsequentFlushRequired(const WebCore::GraphicsLayer*) final;
    void paintContents(const WebCore::GraphicsLayer&, WebCore::GraphicsContext&, const WebCore::FloatRect&, OptionSet<WebCore::GraphicsLayerPaintBehavior>) final;
    float deviceScaleFactor() const final;

    // PresentationThread::Client
    void presentationDidScroll() final;
    void presentationDidFail() final;
    bool usesPresentationThread();
    void updateScrollPosition();
    void updateZoom();
    void updatePageState();
    // The number of a box that the presentation thread can scroll, or none.
    uint32_t threadScroller(const WebCore::RenderLayer&);
    void addScrollers(WebCore::RenderView&, WebCore::PageSceneBuilder&);
    // Null when the thread cannot show the page.
    RefPtr<WebCore::PageScene> createScene();
    bool giveWindowToThread();
    bool takeWindowFromThread();
    bool renderAnimations();
    enum class ThreadResult { NotPresented, Presented, Unchanged };
    ThreadResult presentOnThread();

    WebViewImpl& m_view;
    void* m_nativeWindow;
    // Skia's own context drawing into the window, or a context of the
    // compositor's that shares textures with it.
    WebCore::GLContext* m_context { nullptr };
    std::unique_ptr<WebCore::GLContext> m_ownedContext;
    std::unique_ptr<WebCore::TextureMapper> m_textureMapper;
    RefPtr<WebCore::GraphicsLayer> m_root;
    RefPtr<WebCore::GraphicsLayer> m_content;
    RefPtr<WebCore::GraphicsLayer> m_overlay;
    WebCore::Timer m_flushTimer;
    WebCore::Timer m_glCheckTimer;
    WebCore::Timer m_quietTimer; // paints tiles far from the view
    bool m_rendering { false };
    bool m_logNextPresentation { true };
    bool glStageFailed(const char* stage);
    bool retryAfterGLError();
    void checkGLAfterFrames();
    void setCheckGLStages(bool);
    bool initializeSkiaPresentation();
    bool composeSkiaFrame(WebCore::SkiaCompositingLayer&, bool& hasRunningAnimations, bool& emptyDamage);
    bool composeSkiaFrameIntoWindow(WebCore::SkiaCompositingLayer&, bool& hasRunningAnimations, bool& emptyDamage);
    bool presentSkiaFrame();
    bool wrapWindowForSkia();
    void recordDamage(const WebCore::Damage&, bool fullDamage, bool emptyDamage);
    void releaseSkiaFrame();

    bool m_attachedToThread { false };
    bool m_threadHasWindow { false };
    bool m_animationFrame { false };
    bool m_pageMayHaveChanged { true };
    RefPtr<WebCore::PageScene> m_presentedScene;
    WeakHashMap<WebCore::ScrollableArea, uint32_t> m_scrollers;
    uint32_t m_lastScroller { 0 };
    ASCIILiteral m_unsupportedReason;
    // Until then the main thread keeps the window.
    MonotonicTime m_threadPausedUntil;
    unsigned m_threadScenes { 0 };
    bool m_retryThread { false };

    struct SkiaFrame;
    std::unique_ptr<SkiaFrame> m_skiaFrame;
    bool m_forceFullDamage { true };
    bool m_needsPresentation { true };
    bool m_logSkiaInitialization { true };
    unsigned m_frameNumber { 0 };
    unsigned m_lastDamageKind { 3 };
    unsigned m_fullDamageFrames { 0 };
    unsigned m_partialDamageFrames { 0 };
    unsigned m_emptyDamageFrames { 0 };
    uint64_t m_damagedPixels { 0 };

    // Set after a GL error: each stage and each GL step of drawing then
    // checks for errors, to name the one that fails if it happens again.
    bool m_checkGLStages { false };
    unsigned m_cleanCheckedFrames { 0 };
    unsigned m_framesSinceGLCheck { 0 };
    unsigned m_glFailures { 0 };
    FrameStats m_stats;
    MonotonicTime m_lastFrame;
    MonotonicTime m_frameStart;
    void scheduleAnimationFrame();
    Seconds idleFrameDelay() const;
    // Frames in a row that changed nothing on screen: an animation out of
    // sight, or a script redrawing what is already there.
    unsigned m_idleFrames { 0 };
    bool m_inputPending { false };
    bool m_flushTimerSlowed { false };
    unsigned m_slowedFrames { 0 };
    // Presented frames' wall and CPU time since the last stats line.
    double m_frameWallMs { 0 };
    double m_frameCpuMs { 0 };
    double m_gpuFinishMs { 0 };
    unsigned m_gpuSampleCountdown { 0 };

    // The render stage's main-thread time by kind, summed since the last log.
    void logRenderSplit();
    double m_renderSplit[WTF::MainThreadProfile::categoryCount] { };
    double m_worstRenderSplit[WTF::MainThreadProfile::categoryCount] { };
    double m_worstRender { 0 };
    unsigned m_renderSplitFrames { 0 };
};
}
#endif
