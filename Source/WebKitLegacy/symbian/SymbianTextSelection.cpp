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

#include "SymbianTextSelection.h"

#include "DownloadFilename.h"
#include "PresentationThread.h"
#include "WebViewImpl.h"
#include <WebCore/CachedImage.h>
#include <WebCore/Chrome.h>
#include <WebCore/ContainerNodeInlines.h>
#include <WebCore/DocumentPage.h>
#include <WebCore/DocumentView.h>
#include <WebCore/Editing.h>
#include <WebCore/Editor.h>
#include <WebCore/ElementInlines.h>
#include <WebCore/Event.h>
#include <WebCore/EventHandler.h>
#include <WebCore/EventNames.h>
#include <WebCore/FloatRoundedRect.h>
#include <WebCore/FocusController.h>
#include <WebCore/FontCascade.h>
#include <WebCore/FontCascadeDescription.h>
#include <WebCore/FontCascadeInlines.h>
#include <WebCore/FrameDestructionObserverInlines.h>
#include <WebCore/FrameLoadRequest.h>
#include <WebCore/FrameLoader.h>
#include <WebCore/FrameSelection.h>
#include <WebCore/GraphicsContext.h>
#include <WebCore/GraphicsLayer.h>
#include <WebCore/HTMLFormControlElement.h>
#include <WebCore/HTMLTextFormControlElement.h>
#include <WebCore/HitTestResult.h>
#include <WebCore/ImageUtilities.h>
#include <WebCore/LocalFrame.h>
#include <WebCore/LocalFrameInlines.h>
#include <WebCore/LocalFrameView.h>
#include <WebCore/NavigationAction.h>
#include <WebCore/NodeDocument.h>
#include <WebCore/Page.h>
#include <WebCore/PageOverlayController.h>
#include <WebCore/Path.h>
#include <WebCore/RenderBox.h>
#include <WebCore/RenderElementInlines.h>
#include <WebCore/RenderImage.h>
#include <WebCore/RenderObjectInlines.h>
#include <WebCore/RenderView.h>
#include <WebCore/SimpleRange.h>
#include <WebCore/StyleComputedStyle+GettersInlines.h>
#include <WebCore/TextIterator.h>
#include <WebCore/TextRun.h>
#include <WebCore/UserGestureIndicator.h>
#include <WebCore/VisibleUnits.h>
#include <WebCore/WindowFeatures.h>
#include <pal/text/TextEncoding.h>
#include <wtf/FileSystem.h>
#include <wtf/text/MakeString.h>

namespace WebKitSymbian {
using namespace WebCore;

static constexpr Seconds pressDelay = 500_ms;
static constexpr Seconds autoScrollInterval = 1_s / 30;
static constexpr int knobRadius = 8;
static constexpr int touchRadius = 28;
static constexpr int barHeight = 40;
static constexpr int barMargin = 6;
static constexpr int maximumItemPadding = 14;
static constexpr int minimumItemPadding = 6;
static constexpr int maximumTextSize = 16;
static constexpr int minimumTextSize = 6;
// The toolbar of the phone's browser lies over the bottom of the view.
static constexpr int coveredBottom = 50;
static constexpr auto handleColor = SRGBA<uint8_t> { 33, 118, 221 };
static constexpr auto barColor = SRGBA<uint8_t> { 48, 48, 50 };
static constexpr auto barPressedColor = SRGBA<uint8_t> { 96, 96, 100 };

static FontCascade barFont(int size)
{
    FontCascadeDescription description;
    description.setFamilies({ { "sans-serif"_s, FontFamilyKind::Generic } });
    description.setComputedSize(size);
    FontCascade font(WTF::move(description));
    font.update(nullptr);
    return font;
}

static String commandLabel(WebViewClient& client, EditCommand command)
{
    class Label final : public TextResult {
    public:
        void setText(Text text) final { string = String({ reinterpret_cast<const char16_t*>(text.characters), static_cast<size_t>(text.length) }); }
        String string;
    };

    // The system's language does not change while it runs.
    static NeverDestroyed<std::array<String, 4>> labels;
    static constexpr std::array defaults { "Cut"_s, "Copy"_s, "Paste"_s, "Select all"_s };
    unsigned index = static_cast<unsigned>(command);
    String& label = labels.get()[index];
    if (label.isNull()) {
        Label result;
        label = client.editCommandLabel(command, result) && !result.string.isEmpty() ? result.string : String { defaults[index] };
    }
    return label;
}

static IntPoint startKnob(const IntRect& caret)
{
    return { caret.x(), caret.y() - knobRadius };
}

static IntPoint endKnob(const IntRect& caret)
{
    return { caret.x(), caret.maxY() + knobRadius };
}

static int distance(const IntPoint& a, const IntPoint& b)
{
    return FloatSize(a - b).diagonalLength();
}

static bool isOn(const VisibleSelection& selection, const IntPoint& point, int tolerance)
{
    auto range = selection.isRange() ? selection.toNormalizedRange() : std::nullopt;
    return range && !plainText(*range).containsOnly<isUnicodeCompatibleASCIIWhitespace>()
        && std::ranges::any_of(RenderObject::absoluteTextRects(*range), [&](IntRect rect) {
            rect.inflate(tolerance);
            return rect.contains(point);
        });
}

// The word under a point of the frame's contents, or close to it; none in
// blank space. The position nearest to the point can be at either side of it.
static VisibleSelection wordAt(const VisiblePosition& position, const IntPoint& point)
{
    if (position.isNull())
        return { };
    VisibleSelection words[] = {
        { startOfWord(position, WordSide::RightWordIfOnBoundary), endOfWord(position, WordSide::RightWordIfOnBoundary) },
        { startOfWord(position, WordSide::LeftWordIfOnBoundary), endOfWord(position, WordSide::LeftWordIfOnBoundary) },
    };
    for (int tolerance : { 0, 12 }) {
        for (auto& word : words) {
            if (isOn(word, point, tolerance))
                return word;
        }
    }
    return { };
}

static VisibleSelection wordNear(LocalFrame& frame, const IntPoint& point)
{
    // Just outside of a line, the nearest position is an end of the line.
    for (int offset : { 0, -10, 10 }) {
        VisibleSelection word = wordAt(frame.visiblePositionForPoint(point + IntSize(0, offset)), point);
        if (word.isRange())
            return word;
    }
    return { };
}

// A long press means something else there.
static bool isInControl(const Node& node)
{
    for (RefPtr<const Node> ancestor = &node; ancestor; ancestor = ancestor->parentOrShadowHostNode()) {
        if (RefPtr element = dynamicDowncast<HTMLElement>(*ancestor); element && (element->isFormControlElement() || element->isMediaElement()))
            return true;
    }
    return false;
}

TextSelection::TextSelection(WebViewImpl& view)
    : m_view(view)
    , m_pressTimer([this] { pressTimerFired(); })
    , m_autoScrollTimer([this] { autoScrollTimerFired(); })
    , m_startHandle(PageOverlay::create(*this, PageOverlay::OverlayType::Document))
    , m_endHandle(PageOverlay::create(*this, PageOverlay::OverlayType::Document))
    , m_bar(PageOverlay::create(*this, PageOverlay::OverlayType::Document))
{
}

TextSelection::~TextSelection()
{
    hide();
}

// Touches.

bool TextSelection::beginTouch(const TouchPoint& touch, unsigned gesture)
{
    m_pressTimer.stop();
    m_drag = Drag::None;
    m_gesture = gesture;
    m_touchIdentifier = touch.identifier;
    m_pressPoint = m_touchPoint = { touch.x, touch.y };
    m_pressTime = MonotonicTime::now();
    m_moved = false;
    RefPtr view = m_view.page().localMainFrame()->view();
    if (!view)
        return false;
    if (beginSelecting())
        return true;
    IntPoint point = view->windowToContents(m_pressPoint);
    if (m_selecting) {
        Drag drag = Drag::None;
        int startDistance = m_startVisible ? distance(point, startKnob(m_startCaret)) : touchRadius + 1;
        int endDistance = m_endVisible ? distance(point, endKnob(m_endCaret)) : touchRadius + 1;
        if (m_barVisible && m_bar->frame().contains(point))
            drag = Drag::Bar;
        else if (std::min(startDistance, endDistance) <= touchRadius)
            drag = startDistance < endDistance ? Drag::Start : Drag::End;
        // The page can be moving with this finger already.
        if (drag != Drag::None && PresentationThread::singleton().resolveGesture(gesture, PresentationThread::Owner::Nobody) != PresentationThread::Owner::Thread) {
            m_drag = drag;
            if (drag == Drag::Bar) {
                m_pressedItem = itemAt(point);
                m_bar->setNeedsDisplay();
            } else {
                m_grabOffset = (drag == Drag::Start ? m_startCaret : m_endCaret).center() - point;
                m_view.scheduleRenderingUpdate();
            }
            return true;
        }
    }
    m_pressTimer.startOneShot(pressDelay);
    return false;
}

bool TextSelection::continueTouch(const TouchPoint* points, unsigned count)
{
    for (unsigned i = 0; i < count; ++i) {
        if (points[i].identifier != m_touchIdentifier)
            continue;
        IntPoint point(points[i].x, points[i].y);
        if (points[i].state == TouchState::Moved && point != m_touchPoint)
            dragTo(point);
        else if (points[i].state == TouchState::Released)
            return finishDrag();
        return false;
    }
    return false;
}

void TextSelection::endTouch()
{
    m_pressTimer.stop();
    m_autoScrollTimer.stop();
    if (std::exchange(m_drag, Drag::None) == Drag::None || !m_selecting)
        return;
    if (std::exchange(m_pressedItem, std::nullopt))
        m_bar->setNeedsDisplay();
    m_view.scheduleRenderingUpdate();
}

void TextSelection::pressTimerFired()
{
    if (!PresentationThread::singleton().gestureRests(m_gesture))
        return;
    RefPtr mainFrame = m_view.page().localMainFrame();
    RefPtr mainView = mainFrame->view();
    if (!mainView)
        return;
    auto hit = mainFrame->eventHandler().hitTestResultAtPoint(mainView->windowToContents(m_pressPoint), { HitTestRequest::Type::ReadOnly, HitTestRequest::Type::Active, HitTestRequest::Type::AllowChildFrameContent });
    RefPtr node = hit.innerNode();
    if (!node || !node->renderer())
        return;
    if (!node->hasEditableStyle() && pressLinkOrImage(hit.URLElement(), dynamicDowncast<Element>(*node)))
        return;
    if (node->renderer()->style().usedUserSelect() == UserSelect::None) {
        if (!isInControl(*node))
            pressPage();
        return;
    }
    RefPtr frame = node->document().frame();
    if (!frame || !frame->view())
        return;
    RefPtr host = node->shadowHost();
    RefPtr control = dynamicDowncast<HTMLElement>(host ? host.get() : node.get());
    if (control && control->isFormControlElement() && !control->isTextField() && !is<HTMLTextFormControlElement>(*control))
        return;

    IntPoint point = frame->view()->windowToContents(m_pressPoint);
    VisiblePosition position = frame->visiblePositionForPoint(point);
    VisibleSelection selection = wordNear(*frame, point);
    if (!selection.isRange()) {
        // An empty place of a field can still take a paste.
        if (!node->hasEditableStyle() || position.isNull() || !position.deepEquivalent().rootEditableElement()) {
            if (!node->hasEditableStyle() && !isInControl(*node))
                pressPage();
            return;
        }
        selection = VisibleSelection(position);
    } else if (RefPtr word = selection.start().anchorNode(); word && !word->hasEditableStyle() && pressLinkOrImage(word->enclosingLinkEventParentOrSelf(), nullptr))
        return;

    WeakPtr weakFrame { *frame };
    Ref document = node->document();
    Ref event = Event::create(eventNames().selectstartEvent, Event::CanBubble::Yes, Event::IsCancelable::Yes);
    unsigned generation = m_view.touchGeneration();
    node->dispatchEvent(event);
    if (event->defaultPrevented() || generation != m_view.touchGeneration() || !weakFrame || frame->document() != document.ptr()
        || selection.isNoneOrOrphaned() || !m_view.takeTouch(m_gesture))
        return;
    beginDrag(*frame, selection);
}

void TextSelection::beginDrag(LocalFrame& frame, const VisibleSelection& selection)
{
    m_drag = Drag::Word;
    m_frame = frame;
    m_document = frame.document();
    m_word = selection;
    m_view.page().focusController().setFocusedFrame(&frame);
    select(selection);
    show();
}

void TextSelection::selectWithNextTouch()
{
    m_nextTouchDocument = m_view.page().localMainFrame()->document();
    // For appendTouchRects().
    m_view.scheduleRenderingUpdate();
}

bool TextSelection::beginSelecting()
{
    RefPtr mainFrame = m_view.page().localMainFrame();
    RefPtr armed = std::exchange(m_nextTouchDocument, nullptr).get();
    if (!armed)
        return false;
    m_view.scheduleRenderingUpdate();
    if (armed != mainFrame->document())
        return false;
    auto hit = mainFrame->eventHandler().hitTestResultAtPoint(mainFrame->view()->windowToContents(m_pressPoint), { HitTestRequest::Type::ReadOnly, HitTestRequest::Type::Active, HitTestRequest::Type::AllowChildFrameContent });
    RefPtr node = hit.innerNode();
    RefPtr frame = node ? node->document().frame() : nullptr;
    if (!frame || !frame->view())
        return false;
    IntPoint point = frame->view()->windowToContents(m_pressPoint);
    VisibleSelection selection = wordNear(*frame, point);
    if (!selection.isRange())
        selection = VisibleSelection(frame->visiblePositionForPoint(point));
    if (selection.isNoneOrOrphaned() || PresentationThread::singleton().resolveGesture(m_gesture, PresentationThread::Owner::Nobody) == PresentationThread::Owner::Thread)
        return false;
    dismiss();
    beginDrag(*frame, selection);
    return true;
}

void TextSelection::pressPage()
{
    if (!m_view.takeTouch(m_gesture))
        return;
    dismiss();
    m_drag = Drag::Ended;
    m_view.client().didPressPage(m_pressPoint.x(), m_pressPoint.y());
}

static CachedImage* loadedImage(const Element* element)
{
    auto* renderer = element ? dynamicDowncast<RenderImage>(element->renderer()) : nullptr;
    auto* image = renderer ? renderer->cachedImage() : nullptr;
    return image && image->isLoaded() && !image->errorOccurred() && image->resourceBuffer() ? image : nullptr;
}

// What every program of the phone reads stays as it is.
static bool isPlainImageFile(const String& extension)
{
    return extension == "jpg"_s || extension == "png"_s || extension == "gif"_s || extension == "bmp"_s;
}

static String imageFileName(const CachedImage& cached)
{
    Ref image = *cached.image();
    String extension = image->filenameExtension();
    if (!isPlainImageFile(extension))
        extension = image->currentFrameKnownToBeOpaque() ? "jpg"_s : "png"_s;
    String name = cached.url().protocolIsData() ? "image"_s : PAL::decodeURLEscapeSequences(cached.url().lastPathComponent());
    if (auto dot = name.reverseFind('.'); dot != notFound && dot)
        name = name.left(dot);
    static constexpr unsigned maximumLength = 60;
    std::array<uint16_t, maximumLength> valid;
    auto characters = StringView { name }.upconvertedCharacters();
    unsigned length = makeDownloadFilename(characters.get(), name.length(), valid.data(), maximumLength);
    return makeString(StringView { spanReinterpretCast<const char16_t>(std::span { valid }.first(length)) }, '.', extension);
}

static Text toText(StringView::UpconvertedCharacters& characters, unsigned length)
{
    return { reinterpret_cast<const uint16_t*>(characters.get()), static_cast<int>(length) };
}

bool TextSelection::pressLinkOrImage(Element* linkElement, Element* imageElement)
{
    RefPtr link = linkElement;
    URL url = link ? link->absoluteLinkURL() : URL { };
    if (!url.protocolIsInHTTPFamily())
        url = { };
    auto* cached = loadedImage(imageElement);
    String image = cached ? imageFileName(*cached) : emptyString();
    if (url.isEmpty() && image.isEmpty())
        return false;
    WeakPtr frame { url.isEmpty() ? nullptr : link->document().frame() };
    WeakPtr<Element, WeakPtrImplWithEventTargetData> pressedImage { image.isEmpty() ? nullptr : imageElement };
    if (!m_view.takeTouch(m_gesture))
        return true;
    // What was selected before.
    dismiss();
    m_drag = Drag::Ended;
    m_linkFrame = frame;
    m_link = WTF::move(url);
    m_image = WTF::move(pressedImage);
    auto address = StringView { m_link.string() }.upconvertedCharacters();
    auto name = StringView { image }.upconvertedCharacters();
    m_view.client().didPressLinkOrImage(m_pressPoint.x(), m_pressPoint.y(), toText(address, m_link.string().length()), toText(name, image.length()));
    return true;
}

bool TextSelection::saveImage(const String& path)
{
    RefPtr element = m_image.get();
    auto* loaded = loadedImage(element.get());
    if (!loaded)
        return false;
    CachedResourceHandle<CachedImage> cached { *loaded };
    Ref image = *cached->image();
    if (isPlainImageFile(image->filenameExtension())) {
        Ref data = protect(cached->resourceBuffer())->makeContiguous();
        return FileSystem::overwriteEntireFile(path, data->span()) == data->size();
    }
    auto data = encodeData(image->currentNativeImage(), path.endsWith(".png"_s) ? "image/png"_s : "image/jpeg"_s);
    return !data.isEmpty() && FileSystem::overwriteEntireFile(path, data.span()) == data.size();
}

void TextSelection::openLink()
{
    // Later, as the client's nested loop can close this view.
    callOnMainThread([frame = RefPtr { m_linkFrame.get() }, url = m_link.isolatedCopy()] {
        RefPtr document = frame ? frame->document() : nullptr;
        RefPtr page = frame ? frame->page() : nullptr;
        if (!document || !page || url.isEmpty())
            return;
        UserGestureIndicator gesture(IsProcessingUserGesture::Yes, document.get());
        FrameLoadRequest request { *document, protect(document->securityOrigin()), ResourceRequest(URL { url }, frame->loader().outgoingReferrer()), { }, InitiatedByMainFrame::Unknown };
        request.setNewFrameOpenerPolicy(NewFrameOpenerPolicy::Suppress);
        WindowFeatures features;
        features.noopener = true;
        RefPtr newPage = page->chrome().createWindow(*frame, { }, features, { *document, request.resourceRequest(), request.initiatedByMainFrame(), request.isRequestFromClientOrUserInput() });
        if (RefPtr newFrame = newPage ? newPage->localMainFrame() : nullptr)
            newFrame->loader().loadFrameRequest(WTF::move(request), nullptr, { });
    });
}

void TextSelection::copyLink()
{
    if (RefPtr frame = m_linkFrame.get(); frame && frame->document() && !m_link.isEmpty())
        frame->editor().copyURL(m_link, { });
}

VisiblePosition TextSelection::positionAt(const IntPoint& point) const
{
    RefPtr frame = m_frame.get();
    if (!frame || !frame->view())
        return { };
    return frame->visiblePositionForPoint(frame->view()->windowToContents(point));
}

void TextSelection::dragTo(const IntPoint& point)
{
    m_touchPoint = point;
    if (m_drag == Drag::Ended || !m_selecting)
        return;
    if (m_drag == Drag::Bar) {
        RefPtr view = m_view.page().localMainFrame()->view();
        auto item = itemAt(view->windowToContents(point));
        if (std::exchange(m_pressedItem, item) != item)
            m_bar->setNeedsDisplay();
        return;
    }
    // A finger that only trembles leaves the word alone.
    m_moved |= distance(point, m_pressPoint) > 8;
    if (!m_moved)
        return;

    constexpr int edge = 24;
    bool atEdge = point.y() < edge || point.y() >= m_view.size().height() - coveredBottom - edge;
    if (!atEdge)
        m_autoScrollTimer.stop();
    else if (!m_autoScrollTimer.isActive())
        m_autoScrollTimer.startRepeating(autoScrollInterval);

    VisiblePosition position = positionAt(m_drag == Drag::Word ? point : point + m_grabOffset);
    if (position.isNull())
        return;
    VisiblePosition start = m_selection.visibleStart();
    VisiblePosition end = m_selection.visibleEnd();
    switch (m_drag) {
    case Drag::Word: {
        VisibleSelection word = wordAt(position, m_frame->view()->windowToContents(point));
        if (!word.isRange())
            word = VisibleSelection(position);
        start = std::is_lt(word.visibleStart() <=> m_word.visibleStart()) ? word.visibleStart() : m_word.visibleStart();
        end = std::is_gt(word.visibleEnd() <=> m_word.visibleEnd()) ? word.visibleEnd() : m_word.visibleEnd();
        break;
    }
    case Drag::Start:
        start = std::is_lt(position <=> end) ? position : end.previous();
        break;
    case Drag::End:
        end = std::is_gt(position <=> start) ? position : start.next();
        break;
    default:
        return;
    }
    if (start.isNull() || end.isNull())
        return;
    VisibleSelection selection(start, end);
    if (selection.isRange() && selection != m_selection)
        select(selection);
}

void TextSelection::autoScrollTimerFired()
{
    if (!m_selecting || (m_drag != Drag::Word && m_drag != Drag::Start && m_drag != Drag::End)) {
        m_autoScrollTimer.stop();
        return;
    }
    m_view.scrollAt(m_touchPoint, { 0, m_touchPoint.y() < m_view.size().height() / 2 ? 12 : -12 });
    dragTo(m_touchPoint);
}

bool TextSelection::finishDrag()
{
    m_autoScrollTimer.stop();
    auto drag = std::exchange(m_drag, Drag::Ended);
    auto item = std::exchange(m_pressedItem, std::nullopt);
    if (!m_selecting)
        return false;
    if (drag == Drag::Bar && item && *item < m_items.size()) {
        static_cast<WebView&>(m_view).executeEditCommand(m_items[*item].command);
        return false;
    }
    // No text was near the finger.
    if (!m_selection.isRange() && !m_selection.isContentEditable()) {
        hide();
        return false;
    }
    m_bar->setNeedsDisplay();
    m_view.scheduleRenderingUpdate();
    // The handles reach over a short word: a tap there is one on the page.
    if ((drag == Drag::Start || drag == Drag::End) && !m_moved && MonotonicTime::now() - m_pressTime < pressDelay)
        return true;
    if (drag != Drag::Ended)
        showMenu();
    return false;
}

void TextSelection::showMenu()
{
    if (!m_selecting || !m_selection.isContentEditable() || !m_frame || !m_frame->view())
        return;
    WebView& view = m_view;
    unsigned commands = 1 << static_cast<unsigned>(EditCommand::Paste);
    for (auto command : { EditCommand::Cut, EditCommand::Copy }) {
        if (view.canExecuteEditCommand(command))
            commands |= 1 << static_cast<unsigned>(command);
    }
    RefPtr root = m_selection.rootEditableElement();
    if (root && hasAnyPlainText(makeRangeSelectingNodeContents(*root)))
        commands |= 1 << static_cast<unsigned>(EditCommand::SelectAll);
    // Under the handles.
    bool visible = false;
    IntRect caret = caretRect(m_selection.visibleEnd(), visible);
    IntPoint point = visible ? m_view.page().localMainFrame()->view()->contentsToWindow(endKnob(caret) + IntSize(0, knobRadius)) : m_touchPoint;
    m_view.client().didPressEditableText(point.x(), point.y(), commands);
}

bool TextSelection::dismiss()
{
    if (!m_selecting)
        return false;
    RefPtr frame = m_frame.get();
    bool editable = m_selection.isContentEditable();
    hide();
    // In a field, the tap puts the caret.
    if (editable || !frame)
        return false;
    frame->selection().clear();
    return true;
}

// The selection.

void TextSelection::select(const VisibleSelection& selection)
{
    RefPtr frame = m_frame.get();
    if (!frame)
        return;
    frame->selection().setSelection(selection);
    m_selection = frame->selection().selection();
    m_view.scheduleRenderingUpdate();
}

void TextSelection::didExecute(EditCommand command)
{
    RefPtr frame = m_frame.get();
    if (!m_selecting || !frame)
        return;
    if (command == EditCommand::SelectAll) {
        m_selection = frame->selection().selection();
        m_items.clear();
        m_view.scheduleRenderingUpdate();
        showMenu();
        return;
    }
    bool editable = m_selection.isContentEditable();
    hide();
    if (!editable)
        frame->selection().clear();
}

// What shows it.

void TextSelection::show()
{
    m_selecting = true;
    m_items.clear();
    setOverlaysInstalled(true);
    m_view.scheduleRenderingUpdate();
}

void TextSelection::setOverlaysInstalled(bool installed)
{
    m_startVisible = m_endVisible = m_barVisible = false;
    if (std::exchange(m_installed, installed) == installed)
        return;
    auto& controller = m_view.page().pageOverlayController();
    for (auto* overlay : { m_startHandle.ptr(), m_endHandle.ptr(), m_bar.ptr() }) {
        if (installed)
            controller.installPageOverlay(*overlay, PageOverlay::FadeMode::DoNotFade);
        else
            controller.uninstallPageOverlay(*overlay, PageOverlay::FadeMode::DoNotFade);
    }
}

void TextSelection::setCompositing(bool compositing)
{
    setOverlaysInstalled(compositing && m_selecting);
}

void TextSelection::hide()
{
    m_autoScrollTimer.stop();
    if (m_drag != Drag::None)
        m_drag = Drag::Ended;
    m_pressedItem = std::nullopt;
    m_selecting = false;
    m_selection = m_word = { };
    m_frame = nullptr;
    m_document = nullptr;
    if (!m_installed)
        return;
    setOverlaysInstalled(false);
    m_view.scheduleRenderingUpdate();
}

IntRect TextSelection::caretRect(const VisiblePosition& position, bool& isVisible) const
{
    RefPtr frameView = m_frame->view();
    RefPtr mainView = m_view.page().localMainFrame()->view();
    IntRect caret = position.absoluteCaretBounds();
    isVisible = !caret.isEmpty();
    IntPoint middle = caret.center();
    if (frameView != mainView && !frameView->visibleContentRect().contains(middle))
        isVisible = false;
    RefPtr node = position.deepEquivalent().anchorNode();
    for (CheckedPtr<RenderElement> renderer = node && node->renderer() ? node->renderer()->parent() : nullptr; renderer && isVisible; renderer = renderer->parent()) {
        CheckedPtr box = dynamicDowncast<RenderBox>(*renderer);
        if (!box || is<RenderView>(*box) || !box->hasNonVisibleOverflow())
            continue;
        IntRect clip = box->absoluteBoundingBoxRect();
        clip.inflate(2);
        isVisible = clip.contains(middle);
    }
    return mainView->windowToContents(frameView->contentsToWindow(caret));
}

void TextSelection::updateItems(int visibleWidth)
{
    WebView& view = m_view;
    m_items.clear();
    auto add = [&](EditCommand command) {
        if (!view.canExecuteEditCommand(command))
            return;
        m_items.append({ command, commandLabel(m_view.client(), command), 0 });
    };
    if (!m_selection.isContentEditable()) {
        add(EditCommand::Copy);
        add(EditCommand::SelectAll);
    }
    m_barVisible = false;
    m_itemsVisibleWidth = visibleWidth;
    if (m_items.isEmpty())
        return;

    // Some languages have long names: the text gets smaller until all fit.
    int count = m_items.size();
    int available = visibleWidth - 2 * barMargin;
    int textWidth = 0;
    for (m_textSize = maximumTextSize; ; --m_textSize) {
        FontCascade font = barFont(m_textSize);
        textWidth = 0;
        for (auto& item : m_items) {
            item.width = std::ceil(font.width(TextRun(item.label)));
            textWidth += item.width;
        }
        if (m_textSize == minimumTextSize || textWidth + 2 * minimumItemPadding * count <= available)
            break;
    }
    m_itemPadding = std::clamp((available - textWidth) / (2 * count), minimumItemPadding, maximumItemPadding);
    for (auto& item : m_items)
        item.width += 2 * m_itemPadding;
}

IntRect TextSelection::barRect(const IntRect& visible) const
{
    int width = 0;
    for (auto& item : m_items)
        width += item.width;
    constexpr int knob = 2 * knobRadius;
    int center = std::abs(m_startCaret.y() - m_endCaret.y()) < m_startCaret.height() ? (m_startCaret.x() + m_endCaret.x()) / 2 : visible.center().x();
    int x = std::max(std::min(center - width / 2, visible.maxX() - width - barMargin), visible.x() + barMargin);
    int y = m_startCaret.y() - knob - barMargin - barHeight;
    if (y < visible.y() + barMargin || y + barHeight > visible.maxY() - coveredBottom - barMargin)
        y = m_endCaret.maxY() + knob + barMargin;
    if (y < visible.y() + barMargin || y + barHeight > visible.maxY() - coveredBottom - barMargin)
        y = visible.center().y() - barHeight / 2;
    return { x, y, width, barHeight };
}

void TextSelection::placeOverlay(PageOverlay& overlay, const IntRect& frame, bool redraw)
{
    if (frame.isEmpty()) {
        overlay.clear();
        return;
    }
    redraw |= overlay.frame().size() != frame.size();
    overlay.setFrame(frame);
    if (redraw || !overlay.layer().drawsContent())
        overlay.setNeedsDisplay();
}

void TextSelection::update()
{
    if (!m_selecting || !m_installed)
        return;
    RefPtr frame = m_frame.get();
    RefPtr mainView = m_view.page().localMainFrame()->view();
    if (!frame || !frame->view() || !frame->page() || !mainView || !m_document || frame->document() != m_document.get()
        || frame->selection().selection() != m_selection || m_selection.isNoneOrOrphaned()) {
        hide();
        return;
    }
    bool startVisible = false;
    bool endVisible = false;
    IntRect startCaret = caretRect(m_selection.visibleStart(), startVisible);
    IntRect endCaret = caretRect(m_selection.visibleEnd(), endVisible);
    if (!m_selection.isRange())
        startVisible = endVisible = false;
    bool moved = std::exchange(m_startCaret, startCaret) != startCaret;
    moved |= std::exchange(m_endCaret, endCaret) != endCaret;
    m_startVisible = startVisible;
    m_endVisible = endVisible;
    constexpr int knob = 2 * knobRadius;
    placeOverlay(m_startHandle, startVisible ? IntRect(startCaret.x() - knobRadius, startCaret.y() - knob, knob, knob + startCaret.height()) : IntRect());
    placeOverlay(m_endHandle, endVisible ? IntRect(endCaret.x() - knobRadius, endCaret.y(), knob, knob + endCaret.height()) : IntRect());

    // The bar waits for the finger.
    if (m_drag != Drag::None && m_drag != Drag::Bar && m_drag != Drag::Ended) {
        m_barVisible = false;
        m_items.clear();
        placeOverlay(m_bar, { });
        return;
    }
    IntRect visible = mainView->visibleContentRect();
    if (m_items.isEmpty() || m_itemsVisibleWidth != visible.width())
        updateItems(visible.width());
    if (m_items.isEmpty() || endCaret.maxY() <= visible.y() || startCaret.y() >= visible.maxY()) {
        m_barVisible = false;
        placeOverlay(m_bar, { });
        return;
    }
    if (!m_barVisible || moved || !visible.intersects(m_bar->frame())) {
        placeOverlay(m_bar, barRect(visible), !m_barVisible);
        m_barVisible = true;
    }
}

void TextSelection::appendTouchRects(Function<void(const IntRect&)>&& add) const
{
    RefPtr view = m_view.page().localMainFrame()->view();
    if (m_nextTouchDocument)
        add({ { }, m_view.size() });
    if (!m_selecting || !view)
        return;
    auto append = [&](const IntRect& rect) {
        add(view->contentsToWindow(rect));
    };
    auto around = [](const IntPoint& point) {
        return IntRect(point.x() - touchRadius, point.y() - touchRadius, 2 * touchRadius, 2 * touchRadius);
    };
    if (m_startVisible)
        append(around(startKnob(m_startCaret)));
    if (m_endVisible)
        append(around(endKnob(m_endCaret)));
    if (m_barVisible)
        append(m_bar->frame());
}

std::optional<unsigned> TextSelection::itemAt(const IntPoint& point) const
{
    IntRect frame = m_bar->frame();
    if (!frame.contains(point))
        return std::nullopt;
    int x = frame.x();
    for (unsigned i = 0; i < m_items.size(); ++i) {
        x += m_items[i].width;
        if (point.x() < x)
            return i;
    }
    return std::nullopt;
}

void TextSelection::drawRect(PageOverlay& overlay, GraphicsContext& context, const IntRect&)
{
    GraphicsContextStateSaver saver(context);
    IntSize size = overlay.frame().size();
    if (&overlay != m_bar.ptr()) {
        bool isStart = &overlay == m_startHandle.ptr();
        context.setFillColor(handleColor);
        context.fillRect(FloatRect(knobRadius - 1, isStart ? knobRadius : 0, 2, size.height() - knobRadius));
        Path path;
        path.addEllipseInRect(FloatRect(0, isStart ? 0 : size.height() - 2 * knobRadius, 2 * knobRadius, 2 * knobRadius));
        context.fillPath(path);
        return;
    }
    context.fillRoundedRect(FloatRoundedRect(FloatRect({ }, size), CornerRadii(6)), barColor);
    FontCascade font = barFont(m_textSize);
    auto& metrics = font.metricsOfPrimaryFont();
    float baseline = (size.height() + metrics.ascent() - metrics.descent()) / 2;
    int x = 0;
    for (unsigned i = 0; i < m_items.size(); ++i) {
        auto& item = m_items[i];
        if (m_pressedItem == i)
            context.fillRoundedRect(FloatRoundedRect(FloatRect(x, 0, item.width, size.height()), CornerRadii(6)), barPressedColor);
        if (i)
            context.fillRect(FloatRect(x, 10, 1, size.height() - 20), barPressedColor);
        context.setFillColor(Color::white);
        context.drawText(font, TextRun(item.label), FloatPoint(x + m_itemPadding, baseline));
        x += item.width;
    }
}

} // namespace WebKitSymbian
