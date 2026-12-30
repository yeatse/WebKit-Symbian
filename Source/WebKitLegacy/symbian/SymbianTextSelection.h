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

#include "WebKitSymbian.h"
#include "WebKitSymbianTouch.h"
#include <WebCore/IntPoint.h>
#include <WebCore/IntRect.h>
#include <WebCore/PageOverlay.h>
#include <WebCore/Timer.h>
#include <WebCore/VisibleSelection.h>
#include <optional>
#include <wtf/MonotonicTime.h>
#include <wtf/URL.h>
#include <wtf/Vector.h>
#include <wtf/text/WTFString.h>

namespace WebCore {
class Document;
class Element;
class LocalFrame;
}

namespace WebKitSymbian {
class WebViewImpl;

// Selecting text with a finger: a long press takes a word, handles move the
// ends and a bar offers what to do with it. They are layers of the page, so
// they scroll with it. The client has the menus of links and of fields.
class TextSelection final : public WebCore::PageOverlayClient {
    WTF_DEPRECATED_MAKE_FAST_ALLOCATED(TextSelection);
    WTF_MAKE_NONCOPYABLE(TextSelection);
public:
    explicit TextSelection(WebViewImpl&);
    ~TextSelection();

    // The first finger of a touch. Whether it is on a handle or the bar; else
    // it may become a long press.
    bool beginTouch(const TouchPoint&, unsigned gesture);
    void cancelPress() { m_pressTimer.stop(); }
    // From the long press or the touch of a handle on, the page does not see it.
    bool ownsTouch() const { return m_drag != Drag::None; }
    // Whether it was only a tap at a handle, which is for the page.
    bool continueTouch(const TouchPoint*, unsigned count);
    void endTouch();

    // A tap on the page while the selection shows. Whether that was all it does.
    bool dismiss();
    void hide();
    // The page was laid out.
    void update();

    // While overlays are installed, WebCore neither ends compositing nor attaches
    // the root layer again.
    void setCompositing(bool);

    void didExecute(EditCommand);

    // The next finger selects text at once instead of moving the page.
    void selectWithNextTouch();

    // That was pressed last.
    void openLink();
    void copyLink();
    bool saveImage(const String& path);

    void appendTouchRects(Function<void(const WebCore::IntRect&)>&&) const;

private:
    enum class Drag : uint8_t { None, Word, Start, End, Bar, Ended };
    struct Item {
        EditCommand command;
        String label;
        int width;
    };

    // PageOverlayClient
    void willMoveToPage(WebCore::PageOverlay&, WebCore::Page*) final { }
    void didMoveToPage(WebCore::PageOverlay&, WebCore::Page*) final { }
    void drawRect(WebCore::PageOverlay&, WebCore::GraphicsContext&, const WebCore::IntRect&) final;
    bool mouseEvent(WebCore::PageOverlay&, const WebCore::PlatformMouseEvent&) final { return false; }

    void pressTimerFired();
    // Whether the press is on a link of the web or an image.
    bool pressLinkOrImage(WebCore::Element* link, WebCore::Element* image);
    void pressPage();
    bool beginSelecting();
    void beginDrag(WebCore::LocalFrame&, const WebCore::VisibleSelection&);
    void autoScrollTimerFired();
    void dragTo(const WebCore::IntPoint&);
    bool finishDrag();
    void select(const WebCore::VisibleSelection&);
    void show();
    void setOverlaysInstalled(bool);
    void updateItems(int visibleWidth);
    void showMenu();
    void placeOverlay(WebCore::PageOverlay&, const WebCore::IntRect&, bool redraw = false);
    WebCore::VisiblePosition positionAt(const WebCore::IntPoint&) const;
    // In the main frame's contents; empty where the page hides it.
    WebCore::IntRect caretRect(const WebCore::VisiblePosition&, bool& isVisible) const;
    WebCore::IntRect barRect(const WebCore::IntRect& visible) const;
    std::optional<unsigned> itemAt(const WebCore::IntPoint& contentsPoint) const;

    WebViewImpl& m_view;
    WebCore::Timer m_pressTimer;
    WebCore::Timer m_autoScrollTimer;
    WebCore::IntPoint m_pressPoint;
    MonotonicTime m_pressTime;
    bool m_moved { false };
    unsigned m_gesture { 0 };

    WeakPtr<WebCore::LocalFrame> m_frame;
    WeakPtr<WebCore::Document, WebCore::WeakPtrImplWithEventTargetData> m_document;
    WebCore::VisibleSelection m_selection;
    WebCore::VisibleSelection m_word; // that a long press began with
    bool m_selecting { false };
    // That selectWithNextTouch() is for.
    WeakPtr<WebCore::Document, WebCore::WeakPtrImplWithEventTargetData> m_nextTouchDocument;
    WeakPtr<WebCore::LocalFrame> m_linkFrame;
    URL m_link;
    WeakPtr<WebCore::Element, WebCore::WeakPtrImplWithEventTargetData> m_image;

    Drag m_drag { Drag::None };
    unsigned m_touchIdentifier { 0 };
    WebCore::IntPoint m_touchPoint;
    WebCore::IntSize m_grabOffset; // from the finger to the caret it moves
    std::optional<unsigned> m_pressedItem;

    const Ref<WebCore::PageOverlay> m_startHandle;
    const Ref<WebCore::PageOverlay> m_endHandle;
    const Ref<WebCore::PageOverlay> m_bar;
    bool m_installed { false };
    bool m_startVisible { false };
    bool m_endVisible { false };
    bool m_barVisible { false };
    WebCore::IntRect m_startCaret;
    WebCore::IntRect m_endCaret;
    Vector<Item> m_items;
    int m_itemsVisibleWidth { 0 };
    int m_textSize { 0 };
    int m_itemPadding { 0 };
};

} // namespace WebKitSymbian
