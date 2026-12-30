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

#include "SymbianChromeClient.h"

#include "WebViewImpl.h"
#include <WebCore/LocalFrameView.h>
#include <WebCore/NotImplemented.h>
#include <WebCore/ColorChooser.h>
#include <WebCore/DataListSuggestionPicker.h>
#include <WebCore/DateTimeChooser.h>
#include <WebCore/FocusOptions.h>
#include <WebCore/Document.h>
#include <WebCore/DocumentPage.h>
#include <WebCore/FileChooser.h>
#include <WebCore/LocalFrameInlines.h>
#include <WebCore/Page.h>
#include <WebCore/PopupMenu.h>
#include <WebCore/PopupMenuClient.h>
#include <WebCore/SearchPopupMenu.h>
#include <WebCore/WindowFeatures.h>

namespace WebKitSymbian {

using namespace WebCore;

namespace {

class StringTextResult final : public TextResult {
public:
    void setText(Text text) final
    {
        if (text.length < 0 || (text.length && !text.characters))
            return;
        value = text.length ? String(std::span(reinterpret_cast<const UChar*>(text.characters), static_cast<size_t>(text.length))) : emptyString();
        wasSet = true;
    }

    String value;
    bool wasSet { false };
};

// A <select> list shown by the application, which blocks until the user
// picks an item.
class SymbianPopupMenu final : public PopupMenu {
public:
    SymbianPopupMenu(PopupMenuClient& client, WebViewImpl& view)
        : m_client(&client)
        , m_view(view)
    {
    }

private:
    void show(const IntRect&, LocalFrameView&, int selectedIndex) final
    {
        if (!m_client)
            return;
        Ref<SymbianPopupMenu> protectedThis(*this);
        int count = m_client->listSize();
        Vector<String> strings;
        Vector<int> indices;
        for (int i = 0; i < count; ++i) {
            if (m_client->itemIsSeparator(i) || m_client->itemIsLabel(i) || !m_client->itemIsEnabled(i))
                continue;
            strings.append(m_client->itemText(i));
            indices.append(i);
        }
        Vector<UTF16Text> texts;
        Vector<Text> items;
        int selected = -1;
        for (size_t i = 0; i < strings.size(); ++i) {
            texts.append(UTF16Text(strings[i]));
            if (indices[i] == selectedIndex)
                selected = i;
        }
        for (auto& text : texts)
            items.append(text.text());
        int chosen = m_view.client().runSelectPopup(items.span().data(), items.size(), selected);
        if (!m_client)
            return;
        if (chosen >= 0 && static_cast<size_t>(chosen) < indices.size())
            m_client->valueChanged(indices[chosen]);
        if (m_client)
            m_client->popupDidHide();
    }

    void hide() final { }
    void updateFromElement() final { }
    void disconnectClient() final { m_client = nullptr; }

    PopupMenuClient* m_client;
    WebViewImpl& m_view;
};

class SymbianSearchPopupMenu final : public SearchPopupMenu {
public:
    SymbianSearchPopupMenu(PopupMenuClient& client, WebViewImpl& view)
        : m_popup(adoptRef(*new SymbianPopupMenu(client, view)))
    {
    }

private:
    PopupMenu* popupMenu() final { return m_popup.ptr(); }
    void saveRecentSearches(const AtomString&, const Vector<RecentSearch>&) final { }
    void loadRecentSearches(const AtomString&, Vector<RecentSearch>&) final { }
    bool enabled() final { return false; }

    Ref<SymbianPopupMenu> m_popup;
};

} // namespace

SymbianChromeClient::SymbianChromeClient(WebViewImpl& view)
    : m_view(view)
{
}

void SymbianChromeClient::chromeDestroyed()
{

}

unsigned SymbianChromeClient::maximumTouchPoints() const
{
    return m_view.maximumTouchPoints();
}

FloatRect SymbianChromeClient::windowRect() const
{
    return FloatRect(FloatPoint(), m_view.size());
}

FloatRect SymbianChromeClient::pageRect() const
{
    return windowRect();
}

void SymbianChromeClient::focusedElementChanged(Element*, LocalFrame*, FocusOptions, BroadcastFocusedElement)
{
    m_view.focusedElementChanged();
}

void SymbianChromeClient::addMessageToConsole(JSC::MessageSource, JSC::MessageLevel, const String& message, unsigned lineNumber, unsigned, const String& sourceID)
{
    // The log is on the phone's C: drive; a page must not fill it.
    static constexpr unsigned maximumLength = 1000;
    static unsigned remaining = 256 * 1024;
    if (!remaining)
        return;
    auto line = makeString(sourceID.left(maximumLength), ':', lineNumber, ": "_s, message.left(maximumLength)).utf8();
    if (line.length() > remaining) {
        remaining = 0;
        WTFLogAlways("console: the rest is left out");
        return;
    }
    remaining -= line.length();
    WTFLogAlways("console: %s", line.data());
}

bool SymbianChromeClient::runBeforeUnloadConfirmPanel(String&& message, LocalFrame&)
{
    return m_view.client().runJavaScriptConfirm(UTF16Text(message).text());
}

RefPtr<Page> SymbianChromeClient::createWindow(LocalFrame& frame, const String&, const WindowFeatures& features, const NavigationAction&)
{
    return m_view.createWindow(frame, features.wantsNoOpener());
}

void SymbianChromeClient::focus()
{
    m_view.client().showWindow();
}

void SymbianChromeClient::closeWindow()
{
    m_view.client().closeWindow();
}

void SymbianChromeClient::runJavaScriptAlert(LocalFrame&, const String& message)
{
    m_view.client().runJavaScriptAlert(UTF16Text(message).text());
}

bool SymbianChromeClient::runJavaScriptConfirm(LocalFrame&, const String& message)
{
    return m_view.client().runJavaScriptConfirm(UTF16Text(message).text());
}

bool SymbianChromeClient::runJavaScriptPrompt(LocalFrame& frame, const String& message, const String& defaultValue, String& result)
{
    Ref protectedFrame(frame);
    RefPtr originalDocument = frame.document();
    StringTextResult text;
    bool accepted = m_view.client().runJavaScriptPrompt(UTF16Text(message).text(), UTF16Text(defaultValue).text(), text);
    // A native modal loop can dispatch navigation or detach the frame. Avoid
    // accessing m_view (or this) after the embedding callback has returned.
    if (!accepted || !text.wasSet || !protectedFrame->page() || protectedFrame->document() != originalDocument)
        return false;
    result = WTF::move(text.value);
    return true;
}

void SymbianChromeClient::runOpenPanel(LocalFrame& frame, FileChooser& chooser)
{
    Ref protectedChooser(chooser);
    if (chooser.settings().allowsDirectories) {
        WTFLogAlways("Symbian file chooser: directory selection is not supported");
        protectedChooser->cancelFileChoosing();
        return;
    }
    Ref protectedFrame(frame);
    RefPtr originalDocument = frame.document();
    StringTextResult path;
    bool chosen = m_view.client().chooseFile(path);
    if (!chosen || !path.wasSet || path.value.isEmpty() || !protectedFrame->page() || protectedFrame->document() != originalDocument) {
        protectedChooser->cancelFileChoosing();
        return;
    }
    // FileInputType invalidates its chooser when it is replaced/destroyed;
    // chooseFile() then becomes a no-op, even if the frame itself survived.
    protectedChooser->chooseFile(path.value);
}

RefPtr<PopupMenu> SymbianChromeClient::createPopupMenu(PopupMenuClient& client) const
{
    return adoptRef(*new SymbianPopupMenu(client, m_view));
}

RefPtr<SearchPopupMenu> SymbianChromeClient::createSearchPopupMenu(PopupMenuClient& client) const
{
    return adoptRef(*new SymbianSearchPopupMenu(client, m_view));
}

void SymbianChromeClient::invalidateContentsAndRootView(const IntRect& rect)
{
    m_view.invalidate(rect);
}

void SymbianChromeClient::invalidateContentsForSlowScroll(const IntRect& rect)
{
    m_view.noteScrollPath(WebViewImpl::ScrollPath::Slow);
    m_view.invalidate(rect);
}

void SymbianChromeClient::scroll(const IntSize& delta, const IntRect& scrollViewRect, const IntRect& clipRect)
{
    m_view.scroll(delta, scrollViewRect, clipRect);
}

void SymbianChromeClient::showShareSheet(ShareDataWithParsedURL&&, CompletionHandler<void(bool)>&& completionHandler)
{
    completionHandler(false);
}

void SymbianChromeClient::dispatchViewportPropertiesDidChange(const ViewportArguments& arguments) const
{
    m_view.viewportChanged(arguments);
}

void SymbianChromeClient::triggerRenderingUpdate()
{
    m_view.scheduleRenderingUpdate();
}

bool SymbianChromeClient::allowsAcceleratedCompositing() const { return m_view.allowsAcceleratedCompositing(); }
void SymbianChromeClient::attachRootGraphicsLayer(LocalFrame&, GraphicsLayer* layer) { m_view.attachRootGraphicsLayer(layer); }
void SymbianChromeClient::attachViewOverlayGraphicsLayer(GraphicsLayer* layer) { m_view.attachViewOverlayGraphicsLayer(layer); }

void SymbianChromeClient::enterFullScreenForElement(Element& element, HTMLMediaElementEnums::VideoFullscreenMode mode, CompletionHandler<void(ExceptionOr<void>)>&& willEnterFullscreen, CompletionHandler<bool(bool)>&& didEnterFullscreen)
{
    m_view.enterFullscreen(element, mode, WTF::move(willEnterFullscreen), WTF::move(didEnterFullscreen));
}

void SymbianChromeClient::exitFullScreenForElement(Element* element, CompletionHandler<void()>&& completionHandler)
{
    m_view.exitFullscreen(element, WTF::move(completionHandler));
}

RefPtr<ColorChooser> SymbianChromeClient::createColorChooser(ColorChooserClient&, const Color&) { return nullptr; }
RefPtr<DataListSuggestionPicker> SymbianChromeClient::createDataListSuggestionPicker(DataListSuggestionsClient&) { return nullptr; }
RefPtr<DateTimeChooser> SymbianChromeClient::createDateTimeChooser(DateTimeChooserClient&) { return nullptr; }

} // namespace WebKitSymbian
