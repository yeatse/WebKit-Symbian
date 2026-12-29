/* Copyright (C) 2026 The symbian-webkit authors. All rights reserved.
 * SPDX-License-Identifier: BSD-2-Clause
 */
#include "PresentationThread.h"

#if USE(GRAPHICS_LAYER_TEXTURE_MAPPER)
#include "WebKitSymbianFrameStats.h"
#include <GLES2/gl2.h>
#include <JavaScriptCore/JSCInlines.h>
#include <JavaScriptCore/TopExceptionScope.h>
#include <WebCore/CommonVM.h>
#include <cmath>
#include <wtf/MainThread.h>
#include <wtf/symbian/SymbianSystem.h>

namespace WebKitSymbian {
using namespace WebCore;

static TouchSource* s_touchSource;
static bool s_enabled = true;

static constexpr Seconds frameInterval = 1_s / 60;
// While the thread draws, the page itself follows more slowly: its work
// leaves time for loading, and tiles cover more than one step.
static constexpr Seconds commitInterval = 32_ms;
// A page that is too busy to say whether it wants a touch loses it.
// How long a pan waits for the page's touch listeners, and how long while
// the main thread has just been too busy to answer.
static constexpr Seconds decisionTimeout = 100_ms;
static constexpr Seconds decisionTimeoutWhileBusy = 40_ms;
static constexpr Seconds decisionTimeoutOnScroller = 350_ms;
static constexpr Seconds busyTime = 3_s;
// How long a script may keep the user from leaving its page.
static constexpr Seconds leaveTimeout = 500_ms;
static constexpr Seconds interruptInterval = 200_ms;
static constexpr int slop = 8;
static constexpr float flingTimeConstant = 0.45; // s
static constexpr float minimumFlingVelocity = 60; // pixels a second
static constexpr float maximumFlingVelocity = 6000;
static constexpr float endingVelocity = 20;

static FloatRect boundsOf(const std::array<FloatPoint, 4>& points)
{
    float left = std::min({ points[0].x(), points[1].x(), points[2].x(), points[3].x() });
    float top = std::min({ points[0].y(), points[1].y(), points[2].y(), points[3].y() });
    float right = std::max({ points[0].x(), points[1].x(), points[2].x(), points[3].x() });
    float bottom = std::max({ points[0].y(), points[1].y(), points[2].y(), points[3].y() });
    return { left, top, right - left, bottom - top };
}

PresentationThread& PresentationThread::singleton()
{
    static NeverDestroyed<PresentationThread> thread;
    return thread;
}

void PresentationThread::setTouchSource(TouchSource* source) { s_touchSource = source; }
void PresentationThread::setEnabled(bool enabled) { s_enabled = enabled; }
bool PresentationThread::available() { return s_enabled && s_touchSource; }

FloatSize PresentationThread::flingDistance(const FloatSize& velocity, Seconds elapsed)
{
    return velocity * (flingTimeConstant * (1 - std::exp(-elapsed.seconds() / flingTimeConstant)));
}

bool PresentationThread::flingEnds(const FloatSize& velocity, Seconds elapsed)
{
    return velocity.diagonalLength() * std::exp(-elapsed.seconds() / flingTimeConstant) < endingVelocity;
}

// The main thread's part.

bool PresentationThread::attach(Client& client, int view)
{
    if (!available())
        return false;
    {
        Locker locker { m_lock };
        if (m_failed || (m_client && m_client != &client))
            return false;
        m_client = &client;
        m_view = view;
    }
    if (!m_thread)
        m_thread = Thread::create("Presentation"_s, [this] { run(); }, ThreadType::Graphics);
    return true;
}

void PresentationThread::detach(Client& client)
{
    {
        Locker locker { m_lock };
        if (m_client != &client)
            return;
    }
    takeWindow();
    Vector<std::pair<unsigned, Ref<PageScene>>> retired;
    RefPtr<PageScene> scene;
    RefPtr<PageScene> next;
    {
        Locker locker { m_lock };
        m_client = nullptr;
        stopMotion();
        m_touching = false;
        retired = std::exchange(m_retiredScenes, { });
        scene = std::exchange(m_scene, nullptr);
        next = std::exchange(m_nextScene, nullptr);
    }
}

void PresentationThread::giveWindow(EGLDisplay display, EGLSurface window, EGLConfig config, EGLContext sharing)
{
    {
        Locker locker { m_lock };
        m_display = display;
        m_config = config;
        m_sharing = sharing;
        m_window = window;
    }
    s_touchSource->wake();
}

void PresentationThread::takeWindow()
{
    if (!m_thread)
        return;
    {
        Locker locker { m_lock };
        m_window = EGL_NO_SURFACE;
        if (m_boundWindow == EGL_NO_SURFACE)
            return;
    }
    s_touchSource->wake();
    Locker locker { m_lock };
    while (m_boundWindow != EGL_NO_SURFACE)
        m_windowCondition.wait(m_lock);
}

void PresentationThread::present(Ref<PageScene>&& scene)
{
    Vector<Ref<PageScene>> released;
    RefPtr<PageScene> replaced;
    {
        Locker locker { m_lock };
        replaced = std::exchange(m_nextScene, WTF::move(scene));
        constexpr unsigned framesInGPU = 2;
        m_retiredScenes.removeAllMatching([&](auto& entry) {
            if (m_frame - entry.first < framesInGPU)
                return false;
            released.append(entry.second.copyRef());
            return true;
        });
    }
    s_touchSource->wake();
}

void PresentationThread::setPage(PageState&& page)
{
    Locker locker { m_lock };
    m_page = WTF::move(page);
    Vector<Scroller> scrollers;
    for (auto& state : m_page.scrollers) {
        auto* known = findScroller(state.identifier);
        Scroller scroller { state, state.position };
        if (known) {
            scroller = { state, known->position };
            scroller.page.position = known->page.position;
            followPage(scroller, state.position);
        }
        scrollers.append(scroller);
    }
    m_scrollers = WTF::move(scrollers);
    if (m_target && !findScroller(m_target)) {
        stopMotion();
        m_target = 0;
    }
    if (m_page.scale == m_pageScale)
        return;
    // The page changed its scale itself.
    if (!pageLagsBehind()) {
        stopMotion();
        m_zoomAnchor = m_position;
        m_zoomAnchorScale = m_scale;
        m_scale = m_page.scale;
        m_position = m_pagePosition = m_page.scrollPosition;
    }
    m_pageScale = m_page.scale;
}

// Whether the page is still at another scale than the one shown.
bool PresentationThread::pageLagsBehind() const
{
    return m_zooming || m_scale != m_pageScale;
}

auto PresentationThread::zoomForPage() -> std::optional<Zoom>
{
    Locker locker { m_lock };
    if (m_zooming || m_scale == m_pageScale)
        return std::nullopt;
    return Zoom { m_scale, roundedIntPoint(m_position) };
}

void PresentationThread::pageDidZoom(float scale, const IntPoint& position)
{
    Locker locker { m_lock };
    m_pageScale = scale;
    // Fingers may be at it again.
    if (m_zooming)
        return;
    FloatSize change = position - roundedIntPoint(m_position);
    m_scale = scale;
    m_pagePosition = position;
    m_position += change;
    m_grabbedPosition += change;
    m_flingOrigin += change;
}

IntPoint PresentationThread::scrollPositionForPage(const IntPoint& current)
{
    Locker locker { m_lock };
    if (pageLagsBehind())
        return current;
    if (current != m_pagePosition) {
        // The page scrolled itself, or moved what is on screen.
        FloatSize change = current - m_pagePosition;
        m_pagePosition = current;
        if (scrolling()) {
            m_position += change;
            m_grabbedPosition += change;
            m_flingOrigin += change;
        }
    }
    if (!scrolling()) {
        m_position = current;
        return current;
    }
    return roundedIntPoint(m_position);
}

void PresentationThread::pageDidScroll(const IntPoint& position)
{
    Locker locker { m_lock };
    if (pageLagsBehind())
        return;
    m_pagePosition = position;
    if (!m_panning && !m_flinging)
        m_position = position;
}

auto PresentationThread::findScroller(uint32_t identifier) -> Scroller*
{
    for (auto& scroller : m_scrollers) {
        if (scroller.page.identifier == identifier)
            return &scroller;
    }
    return nullptr;
}

bool PresentationThread::isMoving(const Scroller& scroller) const
{
    return ((m_panning || m_flinging) && m_target == scroller.page.identifier) || roundedIntPoint(scroller.position) != scroller.page.position;
}

void PresentationThread::followPage(Scroller& scroller, const IntPoint& current)
{
    const bool moving = isMoving(scroller);
    const FloatSize change = current - std::exchange(scroller.page.position, current);
    if (!moving)
        scroller.position = current;
    else if (!change.isZero()) {
        // The page scrolled it itself.
        scroller.position += change;
        if (m_target == scroller.page.identifier) {
            m_grabbedPosition += change;
            m_flingOrigin += change;
        }
    }
    scroller.position = scroller.position.constrainedBetween(FloatPoint(), scroller.page.maximum);
}

IntPoint PresentationThread::scrollPositionForScroller(uint32_t identifier, const IntPoint& current)
{
    Locker locker { m_lock };
    auto* scroller = findScroller(identifier);
    if (!scroller)
        return current;
    followPage(*scroller, current);
    return roundedIntPoint(scroller->position);
}

void PresentationThread::scrollerDidScroll(uint32_t identifier, const IntPoint& position)
{
    Locker locker { m_lock };
    auto* scroller = findScroller(identifier);
    if (!scroller)
        return;
    scroller->page.position = position;
    if (m_target != identifier || (!m_panning && !m_flinging))
        scroller->position = position;
}

void PresentationThread::resetScroll(const IntPoint& position, float scale)
{
    Locker locker { m_lock };
    stopMotion();
    m_zooming = false;
    m_waitingToZoom = false;
    m_secondTouching = false;
    m_scale = m_pageScale = m_page.scale = scale;
    m_pagePosition = position;
    m_position = position;
    m_scrollers = { };
    m_target = 0;
}

auto PresentationThread::findGesture(unsigned identifier) -> Gesture*
{
    for (auto& gesture : m_gestures) {
        if (gesture.identifier == identifier)
            return &gesture;
    }
    return nullptr;
}

auto PresentationThread::resolveGesture(unsigned identifier, Owner wanted, std::optional<uint32_t> scroller) -> Owner
{
    bool wake = false;
    Owner owner;
    {
        Locker locker { m_lock };
        auto* gesture = identifier ? findGesture(identifier) : nullptr;
        if (!gesture)
            return wanted == Owner::Thread ? Owner::Main : wanted;
        if (gesture->owner == Owner::Undecided) {
            gesture->owner = wanted;
            if (wanted == Owner::Thread && scroller)
                gesture->scroller = scroller;
            wake = gesture == &currentGesture() && m_waiting;
        }
        owner = gesture->owner;
    }
    if (wake)
        s_touchSource->wake();
    return owner;
}

void PresentationThread::resolveZoom(unsigned identifier, bool allowed)
{
    {
        Locker locker { m_lock };
        if (!identifier || currentGesture().identifier != identifier || m_zoomPermission != ZoomPermission::Undecided)
            return;
        m_zoomPermission = allowed ? ZoomPermission::Allowed : ZoomPermission::Refused;
        if (!m_waitingToZoom)
            return;
    }
    s_touchSource->wake();
}

bool PresentationThread::gestureScrolled(unsigned identifier)
{
    Locker locker { m_lock };
    auto* gesture = identifier ? findGesture(identifier) : nullptr;
    return gesture && gesture->scrolled;
}

bool PresentationThread::gestureRests(unsigned identifier)
{
    if (!identifier)
        return true;
    Locker locker { m_lock };
    auto& gesture = currentGesture();
    const IntSize moved = m_touchPosition - m_touchStart;
    return gesture.identifier == identifier && !gesture.scrolled && m_touching && !m_severalTouches
        && std::abs(moved.width()) <= slop && std::abs(moved.height()) <= slop;
}

FloatSize PresentationThread::gestureVelocity(unsigned identifier)
{
    Locker locker { m_lock };
    auto* gesture = identifier ? findGesture(identifier) : nullptr;
    return gesture ? gesture->velocity : FloatSize();
}

bool PresentationThread::leaveArrived()
{
    Locker locker { m_lock };
    --m_leaves;
    if (!std::exchange(m_interrupted, false))
        return false;
    // Until here, the pending exception refused all scripts.
    Ref vm = commonVM();
    vm->traps().clearTrap(JSC::VMTraps::NeedTermination);
    if (!vm->isEntered()) {
        JSC::JSLockHolder lock(vm);
        vm->clearHasTerminationRequest();
        auto scope = DECLARE_TOP_EXCEPTION_SCOPE(vm);
        scope.clearException();
    }
    return true;
}

void PresentationThread::interruptScripts(MonotonicTime now)
{
    if (m_leaves <= 0 || now < m_nextInterrupt)
        return;
    m_nextInterrupt = now + interruptInterval;
    if (auto* vm = commonVMOrNull(); vm && vm->isEntered()) {
        vm->notifyNeedTermination();
        m_interrupted = true;
    }
}

// The thread's part: motion.

bool PresentationThread::scrolling() const
{
    return ((m_panning || m_flinging) && !m_target) || roundedIntPoint(m_position) != m_pagePosition;
}

void PresentationThread::stopMotion()
{
    m_panning = false;
    m_flinging = false;
    m_waiting = false;
}

void PresentationThread::setPosition(FloatPoint position)
{
    if (m_scale == m_page.scale) {
        m_position = position.constrainedBetween(m_page.minimum, m_page.maximum);
        return;
    }
    const float ratio = m_scale / m_page.scale;
    FloatPoint minimum = m_page.minimum;
    minimum.scale(ratio);
    FloatPoint maximum = m_page.maximum + m_page.viewSize;
    maximum.scale(ratio);
    maximum -= FloatSize(m_page.viewSize);
    m_position = position.constrainedBetween(minimum, maximum.expandedTo(minimum));
}

FloatPoint PresentationThread::targetPosition()
{
    auto* scroller = m_target ? findScroller(m_target) : nullptr;
    return scroller ? scroller->position : m_position;
}

void PresentationThread::setTargetPosition(FloatPoint position)
{
    if (!m_target)
        setPosition(position);
    else if (auto* scroller = findScroller(m_target))
        scroller->position = position.constrainedBetween(FloatPoint(), scroller->page.maximum);
}

Vector<PageScene::ScrollerPosition> PresentationThread::scrollerPositions() const
{
    return m_scrollers.map([](auto& scroller) {
        return PageScene::ScrollerPosition { scroller.page.identifier, FloatPoint(roundedIntPoint(scroller.position)) };
    });
}

// The scroller that shows at a point: none for the page, nothing when the
// page has to be asked.
std::optional<uint32_t> PresentationThread::scrollerAt(const IntPoint& point)
{
    if (!m_scene || m_scale != m_scene->scale)
        return std::nullopt;
    const auto offsets = m_scene->groupOffsets(roundedIntPoint(m_position), scrollerPositions().span());
    auto shows = [&](const FloatRect& rect, unsigned group, int clip) {
        FloatRect bounds = rect;
        bounds.move(offsets[group]);
        if (!bounds.contains(point))
            return false;
        for (int i = clip; i >= 0; i = m_scene->clips[i].parent) {
            FloatRect clipRect = m_scene->clips[i].rect;
            clipRect.move(offsets[m_scene->clips[i].group]);
            if (!clipRect.contains(point))
                return false;
        }
        return true;
    };
    std::optional<unsigned> group;
    size_t box = m_scene->scrollerBoxes.size();
    for (size_t index = m_scene->quads.size() + 1; index-- && !group;) {
        // Parts of a box that are not painted yet are of the box too.
        for (; box && m_scene->scrollerBoxes[box - 1].firstQuad >= index && !group; --box) {
            auto& scrollerBox = m_scene->scrollerBoxes[box - 1];
            if (shows(scrollerBox.rect, m_scene->groups[scrollerBox.group].parent, scrollerBox.clip))
                group = scrollerBox.group;
        }
        if (group || !index)
            break;
        auto& quad = m_scene->quads[index - 1];
        if (shows(boundsOf(quad.points), quad.group, quad.clip))
            group = quad.group;
    }
    if (!group)
        return 0;
    while (m_scene->groups[*group].kind == PageScene::Group::Kind::Sticky)
        group = m_scene->groups[*group].parent;
    auto& holder = m_scene->groups[*group];
    if (holder.scroller && (holder.pinned || !findScroller(holder.scroller)))
        return std::nullopt;
    return holder.scroller;
}

// What moves for a pan from the scroller: the first that is not at its end.
uint32_t PresentationThread::chooseTarget(uint32_t identifier)
{
    const IntSize distance = m_touchStart - m_touchPosition;
    auto moves = [](bool pans, int distance, float position, float maximum) {
        return pans && ((distance > 0 && position < maximum) || (distance < 0 && position > 0));
    };
    while (auto* scroller = identifier ? findScroller(identifier) : nullptr) {
        auto& page = scroller->page;
        if (moves(m_panX, distance.width(), scroller->position.x(), page.maximum.x()) || moves(m_panY, distance.height(), scroller->position.y(), page.maximum.y())
            || (m_panX && page.keepsX) || (m_panY && page.keepsY))
            return identifier;
        identifier = page.parent;
    }
    return 0;
}

FloatSize PresentationThread::velocityAt(uint32_t time) const
{
    // Over the last tenth of a second; a finger that rested there has none.
    constexpr uint32_t window = 100;
    constexpr uint32_t rest = 50;
    if (m_tracked < 2)
        return { };
    auto& last = m_track[(m_tracked - 1) % m_track.size()];
    if (time - last.time > rest)
        return { };
    const TrackedPoint* first = &last;
    for (unsigned i = 2; i <= std::min<unsigned>(m_tracked, m_track.size()); ++i) {
        auto& point = m_track[(m_tracked - i) % m_track.size()];
        // The point before the last one counts at any age: the samples between
        // may have been merged into the last.
        if (i > 2 && last.time - point.time > window)
            break;
        first = &point;
    }
    float seconds = (last.time - first->time) / 1000.f;
    if (seconds < 0.008f)
        return { };
    FloatSize velocity = last.position - first->position;
    velocity.scale(-1 / seconds);
    return velocity.constrainedBetween({ -maximumFlingVelocity, -maximumFlingVelocity }, { maximumFlingVelocity, maximumFlingVelocity });
}

void PresentationThread::beginPan()
{
    m_target = chooseTarget(currentGesture().scroller.value_or(0));
    m_panning = true;
    m_grabbedPosition = targetPosition();
    m_stats = { };
    m_stats.start = MonotonicTime::now();
    m_stats.from = m_grabbedPosition.y();
    if (m_waiting)
        m_stats.waited = m_stats.start - m_waitStart;
    m_waiting = false;
}

bool PresentationThread::snapFling(FloatSize& velocity)
{
    auto* scroller = m_target ? findScroller(m_target) : nullptr;
    if (!scroller || scroller->page.snaps.isEmpty())
        return false;
    auto& snaps = scroller->page.snaps;
    const FloatPoint position = scroller->position;
    const FloatPoint end = (position + velocity * flingTimeConstant).constrainedBetween(FloatPoint(), scroller->page.maximum);
    auto snapped = end;
    if (m_panX && !snaps.horizontalSnapOffsets.isEmpty())
        snapped.setX(snaps.closestSnapOffset(ScrollEventAxis::Horizontal, scroller->page.visibleSize, end, velocity.width(), m_grabbedPosition.x()).first);
    if (m_panY && !snaps.verticalSnapOffsets.isEmpty())
        snapped.setY(snaps.closestSnapOffset(ScrollEventAxis::Vertical, scroller->page.visibleSize, end, velocity.height(), m_grabbedPosition.y()).first);
    if (snapped == end)
        return false;
    velocity = (snapped - position) * (1 / flingTimeConstant);
    return true;
}

void PresentationThread::startFling(const FloatSize& velocity)
{
    m_panning = false;
    FloatSize fling(m_panX ? velocity.width() : 0, m_panY ? velocity.height() : 0);
    const bool slow = fling.diagonalLength() < minimumFlingVelocity;
    if (slow)
        fling = { };
    if (m_target)
        fling.scale(1 / m_scale);
    m_snapping = snapFling(fling);
    if (slow && !m_snapping)
        return;
    m_flinging = true;
    m_flingVelocity = fling;
    m_flingOrigin = targetPosition();
    m_flingStart = MonotonicTime::now();
}

void PresentationThread::decide(Owner owner)
{
    auto& gesture = currentGesture();
    if (gesture.owner == Owner::Undecided)
        gesture.owner = owner;
    if (gesture.owner != Owner::Thread) {
        m_waiting = false;
        return;
    }
    gesture.scrolled = true;
    beginPan();
    if (!m_touching) {
        // A flick that was over before the decision.
        dragTo(m_touchPosition);
        startFling(gesture.velocity);
    }
}

void PresentationThread::dragTo(const IntPoint& point)
{
    FloatSize distance(m_panX ? m_grabPoint.x() - point.x() : 0, m_panY ? m_grabPoint.y() - point.y() : 0);
    // Boxes scroll in units of the page.
    if (m_target)
        distance.scale(1 / m_scale);
    setTargetPosition(m_grabbedPosition + distance);
}

void PresentationThread::release()
{
    m_touching = false;
    if (m_panning)
        startFling(currentGesture().velocity);
    else if (m_snapping && currentGesture().scrolled)
        startFling({ }); // a tap stopped it on its way
}

Seconds PresentationThread::timeToDecide() const
{
    return MonotonicTime::now() - m_lastTimeout < busyTime ? decisionTimeoutWhileBusy : decisionTimeout;
}

void PresentationThread::handleSecondTouch(const TouchSample& sample)
{
    switch (sample.type) {
    case TouchSample::Type::Down: {
        if (!m_touching)
            return;
        const bool first = !std::exchange(m_severalTouches, true);
        m_panning = false;
        m_waiting = false;
        auto& owner = currentGesture().owner;
        if (m_page.minimumScale >= m_page.maximumScale)
            m_zoomPermission = ZoomPermission::Refused;
        else if (first) {
            if (owner == Owner::Nobody)
                m_zoomPermission = ZoomPermission::Refused;
            else if (owner != Owner::Undecided || !m_page.mainThreadDecides)
                m_zoomPermission = ZoomPermission::Allowed;
        }
        if (owner == Owner::Undecided)
            owner = Owner::Nobody;
        m_secondTouching = true;
        m_secondPosition = { sample.x, sample.y };
        m_zoomCenter = m_touchPosition + FloatSize(m_secondPosition - m_touchPosition) / 2;
        m_zoomDistance = FloatSize(m_secondPosition - m_touchPosition).diagonalLength();
        break;
    }
    case TouchSample::Type::Move:
        m_secondPosition = { sample.x, sample.y };
        updateZoom();
        break;
    default:
        endZoom();
        break;
    }
}

void PresentationThread::updateZoom()
{
    if (!m_secondTouching)
        return;
    const FloatSize apart = m_secondPosition - m_touchPosition;
    const FloatPoint center = m_touchPosition + apart / 2;
    // Closer fingers would make the scale jump.
    constexpr float minimumDistance = 24;
    const float distance = std::max(apart.diagonalLength(), minimumDistance);
    if (!m_zooming) {
        if (m_waitingToZoom || m_zoomPermission == ZoomPermission::Refused)
            return;
        if (std::abs(distance - m_zoomDistance) <= slop && (center - m_zoomCenter).diagonalLength() <= slop)
            return;
        if (m_zoomPermission == ZoomPermission::Undecided) {
            m_waitingToZoom = true;
            m_waitDeadline = MonotonicTime::now() + timeToDecide();
        } else
            beginZoom();
        return;
    }
    m_scale = clampTo(m_zoomStartScale * distance / m_zoomDistance, m_page.minimumScale, m_page.maximumScale);
    FloatPoint position = m_zoomStartPosition + toFloatSize(m_zoomCenter);
    position.scale(m_scale / m_zoomStartScale);
    setPosition(position - toFloatSize(center));
}

void PresentationThread::beginZoom()
{
    const FloatSize apart = m_secondPosition - m_touchPosition;
    if (!pageLagsBehind()) {
        m_zoomAnchor = m_position;
        m_zoomAnchorScale = m_scale;
    }
    m_waitingToZoom = false;
    m_zooming = true;
    m_zoomCenter = m_touchPosition + apart / 2;
    m_zoomDistance = std::max(apart.diagonalLength(), 24.f);
    m_zoomStartScale = m_scale;
    m_zoomStartPosition = m_position;
    currentGesture().scrolled = true;
}

void PresentationThread::endZoom()
{
    m_secondTouching = false;
    m_waitingToZoom = false;
    if (!std::exchange(m_zooming, false))
        return;
    // Not worth a layout.
    if (std::abs(m_scale / m_pageScale - 1) < 0.02f) {
        FloatPoint position = m_position;
        position.scale(m_pageScale / m_scale);
        m_scale = m_pageScale;
        setPosition(position);
    }
    m_position = roundedIntPoint(m_position);
    m_nextCommit = { };
}

void PresentationThread::handleTouch(const TouchSample& sample)
{
    if (sample.type == TouchSample::Type::Leave) {
        if (++m_leaves == 1)
            m_nextInterrupt = MonotonicTime::now() + leaveTimeout;
        return;
    }
    if (!m_client || sample.view != m_view)
        return;
    const IntPoint point(sample.x, sample.y);
    if (sample.pointer) {
        if (sample.pointer == 1)
            handleSecondTouch(sample);
        return;
    }
    switch (sample.type) {
    case TouchSample::Type::Down: {
        const bool wasFlinging = m_flinging;
        stopMotion();
        m_lastGesture = (m_lastGesture + 1) % m_gestures.size();
        currentGesture() = { sample.gesture, Owner::Undecided, wasFlinging, { } };
        m_touching = true;
        m_severalTouches = false;
        endZoom();
        m_zoomPermission = ZoomPermission::Undecided;
        m_touchStart = m_touchPosition = point;
        m_tracked = 0;
        m_track[m_tracked++] = { sample.time, point };
        break;
    }
    case TouchSample::Type::Move: {
        if (!m_touching || currentGesture().identifier != sample.gesture)
            break;
        if (m_severalTouches) {
            m_touchPosition = point;
            updateZoom();
            break;
        }
        m_track[m_tracked++ % m_track.size()] = { sample.time, point };
        m_touchPosition = point;
        if (m_panning) {
            dragTo(point);
            break;
        }
        if (m_waiting || currentGesture().owner == Owner::Main || currentGesture().owner == Owner::Nobody)
            break;
        const IntSize moved = point - m_touchStart;
        const int distanceX = std::abs(moved.width());
        const int distanceY = std::abs(moved.height());
        if (distanceX <= slop && distanceY <= slop)
            break;
        // Mostly along one axis is along that axis only.
        m_panX = distanceX * 2 > distanceY;
        m_panY = distanceY * 2 > distanceX;
        // One sample can be far away when the browser gets several at once.
        m_grabPoint = m_touchStart + IntSize(clampTo(moved.width(), -slop, slop), clampTo(moved.height(), -slop, slop));
        IntPoint start = m_touchStart + (roundedIntPoint(m_position) - m_page.scrollPosition);
        const auto scroller = scrollerAt(m_touchStart);
        currentGesture().scroller = scroller;
        // Something that the scene does not tell about.
        bool onScroller = false;
        bool onHandlers = m_page.mainThreadDecides;
        for (auto& area : m_page.areas) {
            if (!area.rect.contains(start) || !((m_panX && area.movesX) || (m_panY && area.movesY)))
                continue;
            if (area.onlyHandles)
                onHandlers = true;
            else
                onScroller |= !area.scroller || !scroller || !*scroller;
        }
        const bool ask = onHandlers || onScroller || (pageLagsBehind() && !m_page.areas.isEmpty());
        if (!ask || currentGesture().owner == Owner::Thread)
            decide(Owner::Thread);
        else {
            m_waiting = true;
            m_waitStart = MonotonicTime::now();
            const bool pageCanMove = m_panY || chooseTarget(scroller.value_or(0)) || m_page.minimum.x() != m_page.maximum.x();
            if (!pageCanMove)
                m_waitDeadline = m_waitStart + 2_s;
            else if (onScroller)
                m_waitDeadline = m_waitStart + decisionTimeoutOnScroller;
            else
                m_waitDeadline = m_waitStart + timeToDecide();
        }
        break;
    }
    case TouchSample::Type::Up:
        if (!m_touching || currentGesture().identifier != sample.gesture)
            break;
        endZoom();
        // The point of lifting differs from the last one by the finger's roll.
        currentGesture().velocity = m_severalTouches ? FloatSize() : velocityAt(sample.time);
        release();
        break;
    case TouchSample::Type::Cancel:
        endZoom();
        if (m_touching) {
            currentGesture().velocity = { };
            m_waiting = false;
            release();
        }
        break;
    case TouchSample::Type::Leave:
        break;
    }
}

void PresentationThread::advance(MonotonicTime now)
{
    if (m_waiting && (currentGesture().owner != Owner::Undecided || now >= m_waitDeadline)) {
        if (currentGesture().owner == Owner::Undecided)
            m_lastTimeout = now;
        decide(Owner::Thread);
    }
    if (m_waitingToZoom && (m_zoomPermission != ZoomPermission::Undecided || now >= m_waitDeadline)) {
        m_waitingToZoom = false;
        if (m_zoomPermission == ZoomPermission::Undecided) {
            m_lastTimeout = now;
            m_zoomPermission = ZoomPermission::Allowed;
        }
        if (m_zoomPermission == ZoomPermission::Allowed)
            beginZoom();
    }
    if (!m_flinging)
        return;
    // Drawn a frame from now.
    Seconds elapsed = now + frameInterval - m_flingStart;
    FloatPoint target = m_flingOrigin + flingDistance(m_flingVelocity, elapsed);
    bool ends = flingEnds(m_flingVelocity, elapsed);
    if (m_snapping) {
        const FloatPoint end = m_flingOrigin + m_flingVelocity * flingTimeConstant;
        ends = (end - target).diagonalLength() < 1;
        if (ends)
            target = end;
    }
    setTargetPosition(target);
    const FloatPoint position = targetPosition();
    bool stoppedX = !m_flingVelocity.width() || position.x() != target.x();
    bool stoppedY = !m_flingVelocity.height() || position.y() != target.y();
    if ((stoppedX && stoppedY) || ends) {
        m_flinging = false;
        setTargetPosition(FloatPoint(roundedIntPoint(position)));
    }
}

void PresentationThread::queueCommit(MonotonicTime now)
{
    m_commitQueued = true;
    m_nextCommit = now + (m_boundWindow != EGL_NO_SURFACE ? commitInterval : frameInterval);
    callOnMainThread([this] {
        Client* client;
        {
            Locker locker { m_lock };
            m_commitQueued = false;
            client = m_client;
        }
        if (client)
            client->presentationDidScroll();
    });
}

void PresentationThread::run()
{
    WTF::SymbianSystem::raiseCurrentThreadPriorityAboveUI();
    Placement drawnPlacement;
    bool drawn = false;
    MonotonicTime lastFrame;
    unsigned quickSwaps = 0;
    int timeout = -1;
    while (true) {
        if (timeout)
            s_touchSource->wait(timeout);
        updateWindow();
        MonotonicTime now = MonotonicTime::now();
        RefPtr<PageScene> scene;
        Placement placement;
        bool hasWindow;
        {
            Locker locker { m_lock };
            for (TouchSample sample; s_touchSource->next(sample);)
                handleTouch(sample);
            hasWindow = m_boundWindow != EGL_NO_SURFACE;
            if (!hasWindow)
                drawn = false;
            // Where swapping does not wait for the display.
            Seconds untilFrame = lastFrame + frameInterval - now;
            constexpr unsigned swapsAhead = 4;
            if (m_flinging && quickSwaps > swapsAhead && untilFrame > 1_ms) {
                timeout = std::max(1, static_cast<int>(untilFrame.milliseconds()));
                continue;
            }
            advance(now);
            interruptScripts(now);
            const bool wantsCommit = m_client && !m_zooming && (m_scale != m_pageScale || roundedIntPoint(m_position) != m_pagePosition
                || m_scrollers.containsIf([](auto& scroller) { return roundedIntPoint(scroller.position) != scroller.page.position; }));
            if (wantsCommit && !m_commitQueued && now >= m_nextCommit)
                queueCommit(now);
            bool newScene = false;
            if (hasWindow && m_nextScene) {
                if (m_scene)
                    m_retiredScenes.append({ m_frame, m_scene.releaseNonNull() });
                m_scene = std::exchange(m_nextScene, nullptr);
                newScene = true;
            }
            if (newScene || !drawn)
                m_uploadedScene = nullptr;
            if (m_scene) {
                placement.scale = m_scale;
                placement.scrollers = scrollerPositions();
                if (m_scale == m_scene->scale)
                    placement.position = placement.anchor = roundedIntPoint(m_position);
                else {
                    placement.position = m_position;
                    placement.anchor = m_zoomAnchor;
                    placement.anchor.scale(m_scene->scale / m_zoomAnchorScale);
                }
            }
            if (hasWindow && m_scene && (newScene || !drawn || placement != drawnPlacement)) {
                scene = m_scene;
                m_stats.scenes += newScene;
            }
            timeout = -1;
            auto wakeAt = [&](MonotonicTime time) {
                int wait = std::max(0, static_cast<int>(std::ceil((time - now).milliseconds())));
                timeout = timeout < 0 ? wait : std::min(timeout, wait);
            };
            if (m_waiting || m_waitingToZoom)
                wakeAt(m_waitDeadline);
            if (m_leaves > 0)
                wakeAt(m_nextInterrupt);
            if (m_flinging)
                scene ? wakeAt(now) : wakeAt(now + frameInterval);
            if (wantsCommit && !m_commitQueued)
                wakeAt(m_nextCommit);
            if (!m_flinging && !m_panning && !m_touching && m_stats.start && frameStatsEnabled()) {
                WTFLogAlways("scroll: %u frames in %.0f ms, worst %.0f ms, %u scenes, %u with gaps, from %d to %d of %d, waited %.0f ms", m_stats.frames,
                    m_stats.last ? (m_stats.last - m_stats.start).milliseconds() : 0, m_stats.worst.milliseconds(), m_stats.scenes, m_stats.gaps,
                    m_stats.from, static_cast<int>(targetPosition().y()), m_target && findScroller(m_target) ? findScroller(m_target)->page.maximum.y() : m_page.maximum.y(), m_stats.waited.milliseconds());
                m_stats = { };
            }
        }
        if (!scene)
            continue;
        draw(*scene, placement);
        EGLSurface window = eglGetCurrentSurface(EGL_DRAW);
        if (!eglSwapBuffers(m_display, window)) {
            fail("the window takes no frame"_s);
            continue;
        }
        // An error flag read waits for the GPU: only as the drawing starts.
        if (m_checkedFrames < 2) {
            ++m_checkedFrames;
            if (GLenum error = glGetError(); error != GL_NO_ERROR) {
                WTFLogAlways("Presentation thread: GL error 0x%x", error);
                fail("GL error"_s);
                continue;
            }
            WTFLogAlways("Presentation thread: presented %dx%d, %zu rectangles", scene->viewSize.width(), scene->viewSize.height(), scene->quads.size());
        }
        drawn = true;
        drawnPlacement = placement;
        now = MonotonicTime::now();
        quickSwaps = now - lastFrame < 10_ms ? quickSwaps + 1 : 0;
        lastFrame = now;
        {
            Locker locker { m_lock };
            ++m_frame;
            if (m_panning || m_flinging) {
                ++m_stats.frames;
                m_stats.gaps += m_drewGap;
                if (m_stats.last)
                    m_stats.worst = std::max(m_stats.worst, lastFrame - m_stats.last);
                m_stats.last = lastFrame;
            }
        }
    }
}

// The thread's part: drawing.

void PresentationThread::updateWindow()
{
    EGLSurface wanted;
    EGLSurface bound;
    {
        Locker locker { m_lock };
        wanted = m_window;
        bound = m_boundWindow;
    }
    if (wanted == bound)
        return;
    bool success = bindWindow(wanted);
    {
        Locker locker { m_lock };
        // Never keep one the main thread waits for.
        m_boundWindow = success ? wanted : EGL_NO_SURFACE;
        m_windowCondition.notifyAll();
    }
    if (!success)
        fail("the context does not take the window"_s);
}

bool PresentationThread::bindWindow(EGLSurface window)
{
    if (window == EGL_NO_SURFACE) {
        glFlush();
        return eglMakeCurrent(m_display, m_parking, m_parking, m_context) || eglMakeCurrent(m_display, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
    }
    if (m_context == EGL_NO_CONTEXT && !prepareContext())
        return false;
    if (!eglMakeCurrent(m_display, window, window, m_context))
        return false;
    eglSwapInterval(m_display, 1);
    return m_vertexBuffers[0] || prepareState();
}

bool PresentationThread::prepareContext()
{
    static const EGLint contextAttributes[] = { EGL_CONTEXT_CLIENT_VERSION, 2, EGL_NONE };
    static const EGLint surfaceAttributes[] = { EGL_WIDTH, 1, EGL_HEIGHT, 1, EGL_NONE };
    m_context = eglCreateContext(m_display, m_config, m_sharing, contextAttributes);
    if (m_context == EGL_NO_CONTEXT)
        return false;
    m_parking = eglCreatePbufferSurface(m_display, m_config, surfaceAttributes);
    return true;
}

void PresentationThread::fail(ASCIILiteral reason)
{
    WTFLogAlways("Presentation thread: %s (EGL 0x%x), leaving frames to the main thread", reason.characters(), eglGetError());
    bindWindow(EGL_NO_SURFACE);
    {
        Locker locker { m_lock };
        m_failed = true;
        m_window = EGL_NO_SURFACE;
        m_boundWindow = EGL_NO_SURFACE;
        m_windowCondition.notifyAll();
    }
    callOnMainThread([this] {
        Client* client;
        {
            Locker locker { m_lock };
            client = m_client;
        }
        if (client)
            client->presentationDidFail();
    });
}

static GLuint compile(GLenum type, const char* first, const char* second)
{
    GLuint shader = glCreateShader(type);
    const char* sources[] = { first, second };
    glShaderSource(shader, 2, sources, nullptr);
    glCompileShader(shader);
    GLint compiled = GL_FALSE;
    glGetShaderiv(shader, GL_COMPILE_STATUS, &compiled);
    if (compiled)
        return shader;
    char log[256] { };
    glGetShaderInfoLog(shader, sizeof(log), nullptr, log);
    WTFLogAlways("Presentation thread: shader: %s", log);
    glDeleteShader(shader);
    return 0;
}

bool PresentationThread::prepareProgram(unsigned kind)
{
    constexpr auto* vertexSource =
        "attribute vec4 a_vertex; attribute vec2 a_mask; uniform vec2 u_scale; uniform vec2 u_offset; varying vec2 v_texture; varying vec2 v_mask;"
        "void main() { gl_Position = vec4((a_vertex.xy + u_offset) * u_scale + vec2(-1.0, 1.0), 0.0, 1.0); v_texture = a_vertex.zw; v_mask = a_mask; }";
    constexpr auto* fragmentSource =
        "\nprecision mediump float; varying vec2 v_texture; varying vec2 v_mask; uniform vec4 u_paint;"
        "\n#ifdef TEXTURE\nuniform sampler2D u_texture;\n#endif"
        "\n#ifdef MASK\nuniform sampler2D u_mask;\n#endif"
        "\n#ifdef ROUND\nuniform vec4 u_box; uniform float u_radius;"
        "float cover() { vec2 d = abs(gl_FragCoord.xy - u_box.xy) - u_box.zw + u_radius;"
        "return clamp(u_radius + 0.5 - length(max(d, 0.0)), 0.0, 1.0); }\n#endif"
        "\nvoid main() {\n#ifdef TEXTURE\nvec4 color = texture2D(u_texture, v_texture) * u_paint.a;\n#else\nvec4 color = u_paint;\n#endif"
        "\n#ifdef ROUND\ncolor *= cover();\n#endif\n#ifdef MASK\ncolor *= texture2D(u_mask, v_mask).a;\n#endif\ngl_FragColor = color; }";
    char defines[64];
    snprintf(defines, sizeof(defines), "%s%s%s", kind & drawsTexture ? "#define TEXTURE 1\n" : "", kind & drawsRound ? "#define ROUND 1\n" : "", kind & drawsMasked ? "#define MASK 1\n" : "");
    GLuint vertex = compile(GL_VERTEX_SHADER, "", vertexSource);
    GLuint fragment = compile(GL_FRAGMENT_SHADER, defines, fragmentSource);
    if (!vertex || !fragment)
        return false;
    auto& program = m_programs[kind];
    program.name = glCreateProgram();
    glAttachShader(program.name, vertex);
    glAttachShader(program.name, fragment);
    glBindAttribLocation(program.name, 0, "a_vertex");
    glBindAttribLocation(program.name, 1, "a_mask");
    glLinkProgram(program.name);
    glDeleteShader(vertex);
    glDeleteShader(fragment);
    GLint linked = GL_FALSE;
    glGetProgramiv(program.name, GL_LINK_STATUS, &linked);
    if (!linked)
        return false;
    program.viewScale = glGetUniformLocation(program.name, "u_scale");
    program.offset = glGetUniformLocation(program.name, "u_offset");
    program.paint = glGetUniformLocation(program.name, "u_paint");
    program.box = glGetUniformLocation(program.name, "u_box");
    program.radius = glGetUniformLocation(program.name, "u_radius");
    glUseProgram(program.name);
    if (kind & drawsMasked)
        glUniform1i(glGetUniformLocation(program.name, "u_mask"), 1);
    return true;
}

bool PresentationThread::prepareState()
{
    // The others when a page needs them.
    if (!prepareProgram(0) || !prepareProgram(drawsTexture))
        return false;
    glGenBuffers(m_vertexBuffers.size(), m_vertexBuffers.data());
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_STENCIL_TEST);
    glDisable(GL_CULL_FACE);
    glDisable(GL_DITHER);
    glBlendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
    glActiveTexture(GL_TEXTURE0);
    glEnableVertexAttribArray(0);
    glEnableVertexAttribArray(1);
    return true;
}

void PresentationThread::draw(const PageScene& scene, const Placement& placement)
{
    // The scene is moved at its own scale and then zoomed.
    const float zoom = placement.scale / scene.scale;
    const bool zoomed = zoom != 1;
    const FloatRect view(FloatPoint(), scene.viewSize);
    if (m_uploadedScene != &scene) {
        m_uploadedScene = &scene;
        constexpr unsigned vertexFloats = 6;
        Vector<GLfloat, 1024> vertices;
        vertices.reserveInitialCapacity(scene.quads.size() * 4 * vertexFloats);
        for (auto& quad : scene.quads) {
            constexpr GLfloat corners[4][2] = { { 0, 0 }, { 0, 1 }, { 1, 0 }, { 1, 1 } };
            for (unsigned i = 0; i < 4; ++i) {
                vertices.append(quad.points[i].x());
                vertices.append(quad.points[i].y());
                vertices.append(corners[i][0]);
                vertices.append(corners[i][1]);
                auto mask = quad.mask < 0 ? FloatPoint() : scene.masks[quad.mask].toTexture.mapPoint(quad.points[i]);
                vertices.append(mask.x());
                vertices.append(mask.y());
            }
        }
        // Not the one the last frame reads.
        m_vertexBuffer = (m_vertexBuffer + 1) % m_vertexBuffers.size();
        glBindBuffer(GL_ARRAY_BUFFER, m_vertexBuffers[m_vertexBuffer]);
        glBufferData(GL_ARRAY_BUFFER, vertices.sizeInBytes(), vertices.span().data(), GL_STREAM_DRAW);
        glVertexAttribPointer(0, 4, GL_FLOAT, GL_FALSE, vertexFloats * sizeof(GLfloat), nullptr);
        glVertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, vertexFloats * sizeof(GLfloat), reinterpret_cast<const void*>(4 * sizeof(GLfloat)));
    }
    glDisable(GL_SCISSOR_TEST);
    glViewport(0, 0, scene.viewSize.width(), scene.viewSize.height());
    auto background = scene.background.resolved();
    glClearColor(background.red, background.green, background.blue, 1);
    glClear(GL_COLOR_BUFFER_BIT);

    auto offsets = scene.groupOffsets(roundedIntPoint(placement.anchor), placement.scrollers.span());
    if (zoomed) {
        FloatPoint position = placement.position;
        position.scale(1 / zoom);
        FloatSize moved = roundedIntPoint(placement.anchor) - position;
        for (auto& offset : offsets)
            offset += moved;
    }

    const Program* current = nullptr;
    unsigned preparedPrograms = 0;
    FloatSize offset;
    std::array<SRGBA<float>, 8> paints;
    unsigned texture = 0;
    int blends = -1;
    IntRect scissor;
    bool scissorEnabled = false;
    float documentTop = view.maxY();
    float documentBottom = 0;
    for (unsigned index = 0; index < scene.quads.size(); ++index) {
        auto& quad = scene.quads[index];
        FloatRect bounds = boundsOf(quad.points);
        bounds.move(offsets[quad.group]);
        bounds.scale(zoom);
        FloatRect clip = view;
        FloatRect round;
        float radius = 0;
        for (int i = quad.clip; i >= 0; i = scene.clips[i].parent) {
            FloatRect rect = scene.clips[i].rect;
            // The view itself does not zoom.
            if (zoomed && scene.clips[i].group == PageScene::fixedGroup && rect.contains(view))
                continue;
            rect.move(offsets[scene.clips[i].group]);
            rect.scale(zoom);
            clip.intersect(rect);
            if (scene.clips[i].radius && !radius) {
                round = rect;
                radius = std::min({ scene.clips[i].radius * zoom, rect.width() / 2, rect.height() / 2 });
            }
        }
        FloatRect visible = intersection(clip, bounds);
        if (visible.isEmpty())
            continue;
        if (quad.group == PageScene::documentGroup) {
            documentTop = std::min(documentTop, visible.y());
            documentBottom = std::max(documentBottom, visible.maxY());
        }
        if (radius) {
            // Only what reaches into a corner needs the shader that rounds.
            FloatRect inner = round;
            inner.inflateX(-radius);
            FloatRect middle = round;
            middle.inflateY(-radius);
            if (inner.contains(visible) || middle.contains(visible))
                radius = 0;
        }

        unsigned kind = (quad.texture ? drawsTexture : 0) | (radius ? drawsRound : 0) | (quad.mask >= 0 ? drawsMasked : 0);
        auto& program = m_programs[kind];
        if (!program.name && !prepareProgram(kind))
            continue;
        bool prepared = preparedPrograms & (1 << kind);
        if (current != &program) {
            glUseProgram(program.name);
            current = &program;
            if (!prepared)
                glUniform2f(program.viewScale, 2 * zoom / view.width(), -2 * zoom / view.height());
            offset = offsets[quad.group];
            glUniform2f(program.offset, offset.width(), offset.height());
        } else if (offset != offsets[quad.group]) {
            offset = offsets[quad.group];
            glUniform2f(program.offset, offset.width(), offset.height());
        }
        SRGBA<float> paint = quad.texture ? SRGBA<float> { 0, 0, 0, quad.opacity } : quad.color;
        if (!prepared || paints[kind] != paint) {
            paints[kind] = paint;
            auto components = paint.resolved();
            glUniform4f(program.paint, components.red, components.green, components.blue, components.alpha);
        }
        preparedPrograms |= 1 << kind;
        if (radius) {
            FloatPoint center = round.center();
            glUniform4f(program.box, center.x(), view.height() - center.y(), round.width() / 2, round.height() / 2);
            glUniform1f(program.radius, radius);
        }
        if (quad.texture && quad.texture->id() != texture) {
            texture = quad.texture->id();
            glBindTexture(GL_TEXTURE_2D, texture);
        }
        if (quad.mask >= 0) {
            glActiveTexture(GL_TEXTURE1);
            glBindTexture(GL_TEXTURE_2D, scene.masks[quad.mask].texture->id());
            glActiveTexture(GL_TEXTURE0);
        }
        bool blend = quad.blends || radius;
        if (blends != blend) {
            blends = blend;
            blend ? glEnable(GL_BLEND) : glDisable(GL_BLEND);
        }
        bool clipped = !clip.contains(bounds) && !clip.contains(view);
        if (clipped) {
            IntRect box = roundedIntRect(clip);
            if (!scissorEnabled)
                glEnable(GL_SCISSOR_TEST);
            if (!scissorEnabled || box != scissor)
                glScissor(box.x(), scene.viewSize.height() - box.maxY(), box.width(), box.height());
            scissor = box;
            scissorEnabled = true;
        } else if (scissorEnabled) {
            glDisable(GL_SCISSOR_TEST);
            scissorEnabled = false;
        }
        glDrawArrays(GL_TRIANGLE_STRIP, index * 4, 4);
    }
    m_drewGap = documentTop > 0 || documentBottom < view.maxY();
}

} // namespace WebKitSymbian
#endif
