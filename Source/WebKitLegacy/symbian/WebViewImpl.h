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
#include "SymbianDownloadManager.h"
#include "SymbianTouchGesture.h"
#include <WebCore/Document.h>
#include <WebCore/FloatSize.h>
#include <WebCore/HTMLMediaElementEnums.h>
#include <WebCore/IntPoint.h>
#include <WebCore/IntRect.h>
#include <WebCore/IntSize.h>
#include <WebCore/PageIdentifier.h>
#include <WebCore/Timer.h>
#include <WebCore/ViewportArguments.h>
#include <memory>
#include <wtf/Vector.h>
#include <wtf/text/WTFString.h>

namespace WebCore {
class Element;
class GraphicsLayer;
class LocalFrame;
class KeyboardEvent;
class Page;
class ResourceError;
}

namespace WebKitSymbian {
class SymbianCompositor;
class TextSelection;

// UTF-16 storage for a Text handed to the application.
class UTF16Text {
public:
    explicit UTF16Text(const String&);
    Text text() const;

private:
    Vector<UChar> m_characters;
};

class WebViewImpl final : public WebView {
public:
    WebViewImpl(WebViewClient&, int width, int height);
    ~WebViewImpl();

    WebViewClient& client() const { return m_client; }
    SymbianDownloadManager& downloads() const { return m_downloads; }
    WebCore::Page& page() const { return *m_page; }
    void zoomTo(float scale, const WebCore::IntPoint& scrollPosition);
    std::pair<float, float> scaleLimits() const { return { m_minimumScale, m_maximumScale }; }
    // How far the user can scroll the page.
    std::pair<WebCore::IntPoint, WebCore::IntPoint> scrollRange() const;
    WebCore::PageIdentifier pageIdentifier() const;
    // An empty page in a new window of the client, related to its opener, or
    // null.
    RefPtr<WebCore::Page> createWindow(WebCore::LocalFrame& opener, bool noOpener);
    WebCore::IntSize size() const { return m_size; }
    bool desktopUserAgent() const { return m_desktopUserAgent; }

    // From the WebCore clients.
    void invalidate(const WebCore::IntRect&);
    void scroll(const WebCore::IntSize& delta, const WebCore::IntRect& rectToScroll, const WebCore::IntRect& clipRect);
    // How scrolls reach the client: blitted, repainted after the fast path
    // (declined) or through WebCore's slow path. Logged for frame-stats.
    enum class ScrollPath { Blit, Declined, Slow };
    void noteScrollPath(ScrollPath);
    void focusedElementChanged();
    void selectionChanged();
    bool handleEditingKeyboardEvent(WebCore::KeyboardEvent&);
    void titleChanged(const String&);
    void urlChanged();
    // The scripts of a page that had to be interrupted wait until the page is
    // replaced or the load fails.
    void releaseScripts();
    void progressChanged(bool isLoading);
    void loadErrorPage(const WebCore::ResourceError&);
    void viewportChanged(const WebCore::ViewportArguments&);
    void enterFullscreen(WebCore::Element&, WebCore::HTMLMediaElementEnums::VideoFullscreenMode, CompletionHandler<void(WebCore::ExceptionOr<void>)>&& willEnter, CompletionHandler<bool(bool)>&& didEnter);
    void exitFullscreen(WebCore::Element*, CompletionHandler<void()>&&);
    void attachRootGraphicsLayer(WebCore::GraphicsLayer*);
    void attachViewOverlayGraphicsLayer(WebCore::GraphicsLayer*);
    void scheduleRenderingUpdate();
    void requestCompositedDisplay();
    void setVideoUnderlayVisible(bool);
    bool usesAcceleratedCompositing() const final;
    bool allowsAcceleratedCompositing() const;
    bool requiresNativeVideoWindow() const final;
    unsigned maximumTouchPoints() const { return m_touchCapacity; }
    void cancelTouches() final;
    int touchView() const { return m_touchView; }
    TextSelection& textSelection() const { return *m_textSelection; }
    unsigned touchGeneration() const { return m_touchGeneration; }
    // The touch is no longer the page's, unless it scrolls already.
    bool takeTouch(unsigned gesture);
    void scrollAt(const WebCore::IntPoint&, const WebCore::IntSize& delta);
    // Whether the frame shows another document since the last call.
    bool takeNewDocument();

private:
    void holdScriptsIfInterrupted();
    void heldScriptsTimerFired();

    // WebView
    bool hasActiveDownload() const final { return m_downloads->hasActiveDownload(); }
    void cancelDownload(uint64_t identifier) final { m_downloads->cancel(identifier); }
    void detachDownloads() final { m_downloads->detach(); }
    bool setNativeWindow(void*) final;
    void renderCompositedFrame() final;
    void setSize(int width, int height) final;
    void paint(uint8_t* pixels, int stride, const Rect&) final;
    void paintSnapshot(uint8_t* pixels, int stride) final;
    void updateLayout() final;
    void load(const char* url) final;
    void reload() final;
    void stop() final;
    unsigned findText(Text, bool) final;
    void clearFindText() final;
    bool zoomPage(bool) final;
    void setImagesEnabled(bool) final;
    void clearCookies() final;
    void clearCache() final;
    void clearSiteStorage() final;
    void clearHistory() final;
    void setCookiesEnabled(bool) final;
    void setDesktopUserAgent(bool) final;
    void goBack() final;
    void goForward() final;
    bool canGoBack() const final;
    bool canGoForward() const final;
    unsigned historyAdditions() const final;
    bool goToHistoryURL(const char*) final;
    void setVisible(bool) final;
    void leaveFullscreen() final;
    void setFocused(bool) final;
    void setMediaPlaybackRequiresUserGesture(bool) final;
    void handlePointer(PointerEvent, int x, int y) final;
    unsigned setTouchCapabilities(unsigned) final;
    bool handleTouch(const TouchPoint*, unsigned count, unsigned modifiers, unsigned gesture) final;
    void setTouchView(int view) final { m_touchView = view; }
    bool lastTapWasOnFocusedEditableElement() const final { return m_lastTapWasOnFocusedEditableElement; }
    void cancelDOMTouches();
    void scrollBy(int dx, int dy) final;
    bool isAtTop() const final;
    bool handleKey(bool isDown, int windowsKeyCode, Text, unsigned modifiers) final;
    bool canExecuteEditCommand(EditCommand) const final;
    bool executeEditCommand(EditCommand) final;
    void openPressedLink() final;
    void copyPressedLink() final;
    void selectTextWithNextTouch() final;
    bool savePressedImage(Text path) final;
    InputType focusedInputType() const final;
    int editableTextLength() const final;
    int maximumEditableTextLength() const final;
    int copyEditableText(int start, int length, uint16_t* buffer) const final;
    void selection(int& anchor, int& focus) const final;
    void setSelection(int anchor, int focus) final;
    void setComposition(Text, int cursor) final;
    void confirmComposition(Text) final;
    void cancelComposition() final;
    Rect caretRect() const final;

    WebCore::LocalFrame& focusedFrame() const;
    WebCore::Element* editableRoot() const;
    WebCore::ViewportAttributes viewportAttributes() const;
    void updateLayoutSize();
    void updateScale();
    void rememberReadingPosition();
    void restoreReadingPosition();
    RefPtr<WebCore::Element> editableElementAt(const WebCore::IntPoint&) const;
    bool tap(const WebCore::IntPoint&, unsigned touchIdentifier = 0, bool fromTouch = false);
    void zoomAt(const WebCore::IntPoint&);
    RefPtr<WebCore::Element> click(const WebCore::IntPoint&, unsigned touchIdentifier = 0, bool fromTouch = false);
    void disableCompositing();
    bool wantsCompositing() const;

    WebViewClient& m_client;
    Ref<SymbianDownloadManager> m_downloads;
    RefPtr<WebCore::Page> m_page;
    WebCore::IntSize m_size;
#if USE(GRAPHICS_LAYER_TEXTURE_MAPPER)
    std::unique_ptr<SymbianCompositor> m_compositor;
    void* m_nativeWindow { nullptr };
    RefPtr<WebCore::GraphicsLayer> m_rootLayer;
    RefPtr<WebCore::GraphicsLayer> m_overlayLayer;
    WebCore::Timer m_compositorIdleTimer;
    bool m_compositorIdle { false };
    bool m_videoUnderlayVisible { false };
#endif

    // Pages lay out at the width their viewport asks for, 980 pixels for
    // those without one, and start scaled to fit the view.
    WebCore::ViewportArguments m_viewportArguments;
    WebCore::Timer m_scaleTimer;
    WebCore::Timer m_heldScriptsTimer;
    // What the reader looks at while the page gets another width.
    WeakPtr<WebCore::Element, WebCore::WeakPtrImplWithEventTargetData> m_readingElement;
    float m_readingFraction { 0 };
    WeakPtr<WebCore::Element, WebCore::WeakPtrImplWithEventTargetData> m_fullscreenElement;
    bool m_leftFullscreen { false }; // until the view has its size again
    WebCore::Timer m_renderingUpdateTimer;
    float m_initialScale { 1 };
    float m_minimumScale { 1 };
    float m_maximumScale { 1 };

    unsigned m_touchCapacity { 0 };
    unsigned m_touchGeneration { 0 };
    bool m_desktopUserAgent { false };
    bool m_touchDOMCancelled { false };
    bool m_touchAllowsDoubleTap { true };
    bool m_touchAllowsZoom { true };
    Vector<TouchPoint> m_touchPoints;
    TouchGesture m_touchGesture;
    std::unique_ptr<TextSelection> m_textSelection;
    int m_touchView { 0 };
    bool m_touchScrolledElsewhere { false }; // by the presentation thread
    bool m_touchWasScroll { false };
    WebCore::IntPoint m_touchStart;
    WeakPtr<WebCore::Node, WebCore::WeakPtrImplWithEventTargetData> m_touchedNode;
    WeakPtr<WebCore::Document, WebCore::WeakPtrImplWithEventTargetData> m_scrolledDocument;

    // Of a box that scrolls on the main thread.
    void startFling(const WebCore::IntPoint&, const WebCore::FloatSize& velocity);
    void continueFling();
    // The box or frame that a pan scrolls, or neither for the page.
    struct PanTarget {
        CheckedPtr<WebCore::RenderBox> box;
        RefPtr<WebCore::LocalFrameView> frameView;
    };
    PanTarget panTargetAt(const WebCore::IntPoint&, const WebCore::IntSize& pan) const;
    bool canPanAt(const WebCore::IntPoint&, const WebCore::IntSize& pan) const;
    std::optional<uint32_t> threadScrollerAt(const WebCore::IntPoint&, const WebCore::IntSize& pan) const;
    WebCore::Timer m_flingTimer;
    WebCore::IntPoint m_flingPoint;
    WebCore::FloatSize m_flingVelocity;
    WebCore::IntSize m_flingDone;
    MonotonicTime m_flingStart;

    // Legacy mouse-only fallback when no native digitizer is available.
    bool m_pointerDown { false };
    bool m_pointerScrolling { false };
    unsigned m_scrollPaths[3] { };
    WebCore::IntPoint m_pointerStart;
    WebCore::IntPoint m_pointerLast;
    bool m_lastTapWasOnFocusedEditableElement { false };
    // A second tap close to the first zooms.
    MonotonicTime m_lastTapTime;
    WebCore::IntPoint m_lastTap;
};

} // namespace WebKitSymbian
