/* Copyright (C) 2026 The symbian-webkit authors. All rights reserved.
 * SPDX-License-Identifier: BSD-2-Clause
 */
#pragma once

#if USE(GRAPHICS_LAYER_TEXTURE_MAPPER)
#include "WebKitSymbianTouch.h"
#include <EGL/egl.h>
#include <WebCore/FloatPoint.h>
#include <WebCore/PageScene.h>
#include <WebCore/ScrollSnapOffsetsInfo.h>
#include <array>
#include <wtf/Condition.h>
#include <wtf/Lock.h>
#include <wtf/MonotonicTime.h>
#include <wtf/NeverDestroyed.h>
#include <wtf/Threading.h>
#include <wtf/Vector.h>

namespace WebKitSymbian {

// Scrolls the page of the visible view, with or without the main thread:
// follows the finger, flings, and draws the last scene the main thread gave
// at the scroll position of the moment. The main thread takes the position
// over when it next draws a frame. Two fingers zoom that scene, and the main
// thread lays the page out at the new scale as they leave.
class PresentationThread {
    WTF_MAKE_NONCOPYABLE(PresentationThread);
public:
    class Client {
    public:
        virtual ~Client() = default;
        // On the main thread.
        virtual void presentationDidScroll() = 0;
        virtual void presentationDidFail() = 0;
    };

    // Who scrolls for a touch.
    enum class Owner : uint8_t { Undecided, Thread, Main, Nobody };

    // What decides about scrolling besides the scene.
    struct PageState {
        WebCore::IntSize viewSize;
        WebCore::IntPoint scrollPosition;
        WebCore::IntPoint minimum;
        WebCore::IntPoint maximum;
        float scale { 1 };
        float minimumScale { 1 };
        float maximumScale { 1 };
        // A listener or touch-action may keep a touch from scrolling.
        bool mainThreadDecides { false };
        // Boxes that scroll by themselves.
        struct Scroller {
            uint32_t identifier { 0 };
            uint32_t parent { 0 }; // what scrolls when this one is at its end
            WebCore::IntPoint position;
            WebCore::IntPoint maximum;
            bool keepsX { false }; // the end of the box is that of scrolling
            bool keepsY { false };
            WebCore::FloatSize visibleSize;
            WebCore::FloatScrollSnapOffsetsInfo snaps;
        };
        Vector<Scroller> scrollers;
        // Where something other than the page may take a touch, in the view at
        // scrollPosition.
        struct Area {
            WebCore::IntRect rect;
            bool movesX { true };
            bool movesY { true };
            uint32_t scroller { 0 }; // if it is one of these
            bool onlyHandles { false }; // has handlers but scrolls nothing
        };
        Vector<Area> areas;
    };

    static PresentationThread& singleton();
    // Without a source of touches there is no such thread.
    static void setTouchSource(TouchSource*);
    static void setEnabled(bool);
    static bool available();

    // The main thread's part. One client at a time.
    bool attach(Client&, int view);
    void detach(Client&);
    void giveWindow(EGLDisplay, EGLSurface, EGLConfig, EGLContext sharing);
    // Returns once the thread has let go of it.
    void takeWindow();
    void present(Ref<WebCore::PageScene>&&);
    void setPage(PageState&&);
    // current is where the page is; the result, where it should be.
    WebCore::IntPoint scrollPositionForPage(const WebCore::IntPoint& current);
    void pageDidScroll(const WebCore::IntPoint&);
    // The same for a box that scrolls by itself.
    WebCore::IntPoint scrollPositionForScroller(uint32_t, const WebCore::IntPoint& current);
    void scrollerDidScroll(uint32_t, const WebCore::IntPoint&);
    struct Zoom {
        float scale;
        WebCore::IntPoint scrollPosition;
    };
    // What the user zoomed to, until the page has done it.
    std::optional<Zoom> zoomForPage();
    void pageDidZoom(float scale, const WebCore::IntPoint&);
    // The page is another one.
    void resetScroll(const WebCore::IntPoint&, float scale);

    // With the box the finger is on when the thread is to scroll.
    Owner resolveGesture(unsigned gesture, Owner wanted, std::optional<uint32_t> scroller = std::nullopt);
    // Whether two fingers may zoom, for a page that decides by itself.
    void resolveZoom(unsigned gesture, bool allowed);
    // Whether a touch scrolled, or stopped a fling: it is no tap then.
    bool gestureScrolled(unsigned gesture);
    // Whether its only finger is still down where it touched.
    bool gestureRests(unsigned gesture);
    // Pixels a second as the finger left.
    WebCore::FloatSize gestureVelocity(unsigned gesture);

    // The main thread is about to carry out a command to leave the page.
    // Whether scripts had to be stopped for it.
    bool leaveArrived();

    // How a fling goes on, shared with scrolling on the main thread.
    static WebCore::FloatSize flingDistance(const WebCore::FloatSize& velocity, Seconds elapsed);
    static bool flingEnds(const WebCore::FloatSize& velocity, Seconds elapsed);

private:
    friend class NeverDestroyed<PresentationThread>;
    PresentationThread() = default;

    struct Gesture {
        unsigned identifier { 0 };
        Owner owner { Owner::Undecided };
        bool scrolled { false };
        WebCore::FloatSize velocity;
        std::optional<uint32_t> scroller; // under the finger
    };
    struct Scroller {
        PageState::Scroller page; // position is the page's
        WebCore::FloatPoint position;
    };
    struct TrackedPoint {
        uint32_t time { 0 };
        WebCore::IntPoint position;
    };

    void run();
    void handleTouch(const TouchSample&) WTF_REQUIRES_LOCK(m_lock);
    void decide(Owner) WTF_REQUIRES_LOCK(m_lock);
    void beginPan() WTF_REQUIRES_LOCK(m_lock);
    void dragTo(const WebCore::IntPoint&) WTF_REQUIRES_LOCK(m_lock);
    void release() WTF_REQUIRES_LOCK(m_lock);
    void startFling(const WebCore::FloatSize& velocity) WTF_REQUIRES_LOCK(m_lock);
    void stopMotion() WTF_REQUIRES_LOCK(m_lock);
    void advance(MonotonicTime) WTF_REQUIRES_LOCK(m_lock);
    void setPosition(WebCore::FloatPoint) WTF_REQUIRES_LOCK(m_lock);
    Scroller* findScroller(uint32_t) WTF_REQUIRES_LOCK(m_lock);
    bool isMoving(const Scroller&) const WTF_REQUIRES_LOCK(m_lock);
    void followPage(Scroller&, const WebCore::IntPoint&) WTF_REQUIRES_LOCK(m_lock);
    // Changes a velocity so that the box comes to rest where it snaps.
    bool snapFling(WebCore::FloatSize& velocity) WTF_REQUIRES_LOCK(m_lock);
    WebCore::FloatPoint targetPosition() WTF_REQUIRES_LOCK(m_lock);
    void setTargetPosition(WebCore::FloatPoint) WTF_REQUIRES_LOCK(m_lock);
    std::optional<uint32_t> scrollerAt(const WebCore::IntPoint&) WTF_REQUIRES_LOCK(m_lock);
    uint32_t chooseTarget(uint32_t scroller) WTF_REQUIRES_LOCK(m_lock);
    Vector<WebCore::PageScene::ScrollerPosition> scrollerPositions() const WTF_REQUIRES_LOCK(m_lock);
    void handleSecondTouch(const TouchSample&) WTF_REQUIRES_LOCK(m_lock);
    void updateZoom() WTF_REQUIRES_LOCK(m_lock);
    void beginZoom() WTF_REQUIRES_LOCK(m_lock);
    void endZoom() WTF_REQUIRES_LOCK(m_lock);
    bool pageLagsBehind() const WTF_REQUIRES_LOCK(m_lock);
    Seconds timeToDecide() const WTF_REQUIRES_LOCK(m_lock);
    bool scrolling() const WTF_REQUIRES_LOCK(m_lock);
    WebCore::FloatSize velocityAt(uint32_t time) const WTF_REQUIRES_LOCK(m_lock);
    Gesture* findGesture(unsigned) WTF_REQUIRES_LOCK(m_lock);
    Gesture& currentGesture() WTF_REQUIRES_LOCK(m_lock) { return m_gestures[m_lastGesture]; }
    void queueCommit(MonotonicTime) WTF_REQUIRES_LOCK(m_lock);
    void interruptScripts(MonotonicTime) WTF_REQUIRES_LOCK(m_lock);

    void updateWindow();
    bool bindWindow(EGLSurface);
    bool prepareContext();
    bool prepareState();
    bool prepareProgram(unsigned kind);
    // Where the scene appears, at a scale of the document.
    struct Placement {
        WebCore::FloatPoint position;
        float scale { 1 };
        // Of what does not scroll while it is zoomed.
        WebCore::FloatPoint anchor;
        Vector<WebCore::PageScene::ScrollerPosition> scrollers;
        friend bool operator==(const Placement&, const Placement&) = default;
    };
    void draw(const WebCore::PageScene&, const Placement&);
    void fail(ASCIILiteral);

    Lock m_lock;
    Condition m_windowCondition;
    RefPtr<Thread> m_thread;

    Client* m_client WTF_GUARDED_BY_LOCK(m_lock) { nullptr };
    int m_view WTF_GUARDED_BY_LOCK(m_lock) { 0 };
    PageState m_page WTF_GUARDED_BY_LOCK(m_lock);

    // The window as the main thread wants it and as the thread has it.
    EGLDisplay m_display { EGL_NO_DISPLAY };
    EGLConfig m_config { nullptr };
    EGLContext m_sharing { EGL_NO_CONTEXT };
    EGLSurface m_window WTF_GUARDED_BY_LOCK(m_lock) { EGL_NO_SURFACE };
    EGLSurface m_boundWindow WTF_GUARDED_BY_LOCK(m_lock) { EGL_NO_SURFACE };
    bool m_failed WTF_GUARDED_BY_LOCK(m_lock) { false };

    RefPtr<WebCore::PageScene> m_nextScene WTF_GUARDED_BY_LOCK(m_lock);
    RefPtr<WebCore::PageScene> m_scene WTF_GUARDED_BY_LOCK(m_lock);
    // Scenes the GPU may still read, by the frame that replaced them. The
    // main thread drops them: their textures belong to its context.
    Vector<std::pair<unsigned, Ref<WebCore::PageScene>>> m_retiredScenes WTF_GUARDED_BY_LOCK(m_lock);
    unsigned m_frame WTF_GUARDED_BY_LOCK(m_lock) { 0 };

    // The scroll position, ahead of the page's while something moves.
    WebCore::FloatPoint m_position WTF_GUARDED_BY_LOCK(m_lock);
    WebCore::IntPoint m_pagePosition WTF_GUARDED_BY_LOCK(m_lock);
    Vector<Scroller> m_scrollers WTF_GUARDED_BY_LOCK(m_lock);
    uint32_t m_target WTF_GUARDED_BY_LOCK(m_lock) { 0 }; // the one that a finger or fling moves, or none for the page
    bool m_snapping WTF_GUARDED_BY_LOCK(m_lock) { false }; // the fling is to end exactly
    // The scale that m_position belongs to, and the page's.
    float m_scale WTF_GUARDED_BY_LOCK(m_lock) { 1 };
    float m_pageScale WTF_GUARDED_BY_LOCK(m_lock) { 1 };
    enum class ZoomPermission : uint8_t { Undecided, Allowed, Refused };
    ZoomPermission m_zoomPermission WTF_GUARDED_BY_LOCK(m_lock) { ZoomPermission::Undecided };
    bool m_secondTouching WTF_GUARDED_BY_LOCK(m_lock) { false };
    bool m_waitingToZoom WTF_GUARDED_BY_LOCK(m_lock) { false };
    bool m_zooming WTF_GUARDED_BY_LOCK(m_lock) { false };
    WebCore::IntPoint m_secondPosition WTF_GUARDED_BY_LOCK(m_lock);
    // The fingers as they came, and then as the zoom began.
    WebCore::FloatPoint m_zoomCenter WTF_GUARDED_BY_LOCK(m_lock);
    float m_zoomDistance WTF_GUARDED_BY_LOCK(m_lock) { 0 };
    float m_zoomStartScale WTF_GUARDED_BY_LOCK(m_lock) { 1 };
    WebCore::FloatPoint m_zoomStartPosition WTF_GUARDED_BY_LOCK(m_lock);
    WebCore::FloatPoint m_zoomAnchor WTF_GUARDED_BY_LOCK(m_lock); // at m_zoomAnchorScale
    float m_zoomAnchorScale WTF_GUARDED_BY_LOCK(m_lock) { 1 };
    bool m_touching WTF_GUARDED_BY_LOCK(m_lock) { false };
    bool m_severalTouches WTF_GUARDED_BY_LOCK(m_lock) { false };
    bool m_waiting WTF_GUARDED_BY_LOCK(m_lock) { false }; // for the main thread's decision
    bool m_panning WTF_GUARDED_BY_LOCK(m_lock) { false };
    bool m_flinging WTF_GUARDED_BY_LOCK(m_lock) { false };
    bool m_panX WTF_GUARDED_BY_LOCK(m_lock) { true };
    bool m_panY WTF_GUARDED_BY_LOCK(m_lock) { true };
    MonotonicTime m_waitDeadline WTF_GUARDED_BY_LOCK(m_lock);
    MonotonicTime m_waitStart WTF_GUARDED_BY_LOCK(m_lock);
    MonotonicTime m_lastTimeout WTF_GUARDED_BY_LOCK(m_lock);
    WebCore::IntPoint m_touchStart WTF_GUARDED_BY_LOCK(m_lock);
    WebCore::IntPoint m_touchPosition WTF_GUARDED_BY_LOCK(m_lock);
    WebCore::FloatPoint m_grabbedPosition WTF_GUARDED_BY_LOCK(m_lock);
    WebCore::IntPoint m_grabPoint WTF_GUARDED_BY_LOCK(m_lock);
    WebCore::FloatPoint m_flingOrigin WTF_GUARDED_BY_LOCK(m_lock);
    WebCore::FloatSize m_flingVelocity WTF_GUARDED_BY_LOCK(m_lock);
    MonotonicTime m_flingStart WTF_GUARDED_BY_LOCK(m_lock);
    std::array<TrackedPoint, 8> m_track WTF_GUARDED_BY_LOCK(m_lock);
    unsigned m_tracked WTF_GUARDED_BY_LOCK(m_lock) { 0 };
    std::array<Gesture, 8> m_gestures WTF_GUARDED_BY_LOCK(m_lock);
    unsigned m_lastGesture WTF_GUARDED_BY_LOCK(m_lock) { 0 };
    // Commands to leave the page that the main thread has not come to.
    int m_leaves WTF_GUARDED_BY_LOCK(m_lock) { 0 };
    MonotonicTime m_nextInterrupt WTF_GUARDED_BY_LOCK(m_lock);
    bool m_interrupted WTF_GUARDED_BY_LOCK(m_lock) { false };
    bool m_commitQueued WTF_GUARDED_BY_LOCK(m_lock) { false };
    MonotonicTime m_nextCommit WTF_GUARDED_BY_LOCK(m_lock);

    // The thread's own.
    EGLContext m_context { EGL_NO_CONTEXT };
    EGLSurface m_parking { EGL_NO_SURFACE };
    struct Program {
        unsigned name { 0 };
        int viewScale { -1 };
        int offset { -1 };
        int paint { -1 };
        int box { -1 };
        int radius { -1 };
    };
    // By what they draw: a texture, round corners, through a mask.
    static constexpr unsigned drawsTexture = 1;
    static constexpr unsigned drawsRound = 2;
    static constexpr unsigned drawsMasked = 4;
    std::array<Program, 8> m_programs;
    std::array<unsigned, 3> m_vertexBuffers { };
    unsigned m_vertexBuffer { 0 };
    const WebCore::PageScene* m_uploadedScene { nullptr };
    unsigned m_checkedFrames { 0 };

    // Of one scroll, for the frame stats.
    struct Stats {
        unsigned frames { 0 };
        int from { 0 };
        Seconds waited;
        unsigned scenes { 0 };
        unsigned gaps { 0 }; // Frames with tiles missing.
        MonotonicTime start;
        MonotonicTime last;
        Seconds worst;
    };
    Stats m_stats;
    bool m_drewGap { false };
};

} // namespace WebKitSymbian
#endif
