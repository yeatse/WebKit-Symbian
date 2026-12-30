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

// The embedding interface of the Symbian port. It uses neither WebCore nor
// Symbian types, so a native AVKON application can include it next to the
// OS headers. Everything runs on the thread that called initializeProcess();
// coordinates are view pixels, text is UTF-16.

#pragma once

#include <stdint.h>
#include "DownloadFile.h"
#include "WebKitSymbianTouch.h"

namespace WebKitSymbian {

struct Rect {
    int x { 0 };
    int y { 0 };
    int width { 0 };
    int height { 0 };
};

struct Text {
    const uint16_t* characters { nullptr };
    int length { 0 };
};

// A synchronous text result. setText() copies the characters before returning;
// neither side transfers allocations across the native/engine heap boundary.
class TextResult {
public:
    virtual void setText(Text) = 0;

protected:
    ~TextResult() = default;
};

// What kind of field has the focus, for choosing the input mode.
enum class InputType { None, Text, Password, Number, Telephone, Email, URL, Search, MultiLine };

enum class PointerEvent { Down, Move, Up };
enum class EditCommand { Cut, Copy, Paste, SelectAll };

enum Modifier : unsigned {
    ShiftKey = 1 << 0,
    ControlKey = 1 << 1,
    AltKey = 1 << 2,
};

class MediaPlayer;
class MediaPlayerClient;
class WebView;

// The engine's end of a download that the embedding stores. It outlives the
// view, and is gone after finish() or cancel().
class DownloadTransfer {
public:
    virtual void setPaused(bool) = 0;
    // No call to the sink follows.
    virtual void cancel() = 0;

protected:
    ~DownloadTransfer() = default;
};

// The embedding's end. No call follows finish().
class DownloadSink {
public:
    virtual void start(DownloadTransfer&) = 0;
    virtual void append(const uint8_t*, unsigned length) = 0;
    // A native error, or zero once all data has been passed on.
    virtual void finish(int error) = 0;

protected:
    ~DownloadSink() = default;
};

class WebViewClient {
public:
    // The area needs painting; call WebView::paint() for it soon.
    virtual void didInvalidate(const Rect&) = 0;
    // The engine scrolled the area's pixels by (dx, dy). Return true when the
    // client moved its own copy of them; only the exposed parts are then
    // invalidated. False invalidates the whole area.
    virtual bool didScroll(const Rect& /* area */, int /* dx */, int /* dy */) { return false; }
    virtual void didChangeTitle(Text) { }
    virtual void didChangeURL(Text) { }
    // Progress is from 0 to 1.
    virtual void didChangeProgress(bool /* isLoading */, double /* progress */) { }
    // The focus moved into or out of an editable field.
    virtual void didChangeEditingState() { }
    // The text or the selection of the focused field changed, other than
    // through the composition calls below.
    virtual void didChangeSelection() { }
    // Navigation/focus cancellation invalidates the native contact sequence.
    virtual void didCancelTouchSequence() { }
    virtual void runJavaScriptAlert(Text /* message */) { }
    virtual bool runJavaScriptConfirm(Text /* message */) { return false; }
    // Return true only after setting a result. An accepted empty string differs
    // from cancellation. The result may only be used during this call.
    virtual bool runJavaScriptPrompt(Text /* message */, Text /* defaultValue */, TextResult&) { return false; }
    // Only HTTP 401 Basic/Digest challenges reach this callback. origin is the
    // serialized scheme/host/port, without credentials, path or server text.
    // attempt is 1..3. Results are synchronous; false cancels the request.
    // Credentials are used for this request only and are not saved to disk.
    virtual bool runAuthenticationChallenge(uint64_t /* identifier */, Text /* origin */, unsigned /* attempt */, TextResult& /* username */, TextResult& /* password */) { return false; }
    // Dismiss a pending native query when its load/frame is invalidated.
    // identifier == 0 cancels any query in this view.
    virtual void cancelAuthenticationChallenge(uint64_t /* identifier */) { }
    // Pick one existing local file, returning its absolute UTF-16 path. false
    // means cancellation/error; this initial bridge does not support multiple
    // files or directory selection. The result may only be used during this call.
    virtual bool chooseFile(TextResult&) { return false; }
    // Download callbacks are synchronous on the embedding thread. Result text
    // is copied during the callback. totalBytes == -1 means unknown length.
    // A second transfer in this view receives a separate Busy terminal event.
    // The embedding can store the download itself: it returns a sink, or null
    // for the calls below. The response's header fields are "Name:value" lines
    // and describe the data as the sink gets it; the file name in them has
    // Latin-1 characters only. A transfer that is not
    // resumable cannot be continued by a request of the embedding's own.
    virtual DownloadSink* takeDownload(Text /* url */, Text /* headers */, Text /* filename */, bool /* resumable */) { return nullptr; }
    virtual void didStartDownload(uint64_t /* identifier */) { }
    // Return 0 for acceptance, 1 for cancellation, or a negative native error.
    virtual int chooseDownloadDestination(uint64_t /* identifier */, Text /* source */, Text /* suggestedFilename */, TextResult&) { return 1; }
    // Called after that modal UI only if the manager still has this client.
    // Restore native shell controls; a negative error rejects an accepted path.
    virtual int didCloseDownloadDestinationUI() { return 0; }
    virtual DownloadFile* createDownloadFile() { return nullptr; }
    virtual void didChangeDownloadProgress(uint64_t /* identifier */, uint64_t /* receivedBytes */, int64_t /* totalBytes */) { }
    virtual void didFinishDownload(uint64_t /* identifier */, Text /* path */, DownloadFailure, int /* errorCode */, int /* cleanupError */, Text /* description */) { }
    // A player for an <audio> or <video> of this view, which the engine deletes
    // before the view is gone.
    virtual MediaPlayer* createMediaPlayer(MediaPlayerClient&, bool /* video */) { return nullptr; }
    // Whether createWindow() is implemented. Otherwise links to a new window
    // open in the same view.
    virtual bool opensWindows() { return false; }
    // A page opens a window: show a new, empty view and return it, or null to
    // refuse. The engine loads the page and keeps the opener relation.
    virtual WebView* createWindow(bool /* userGesture */) { return nullptr; }
    // The view's window comes to the front.
    virtual void showWindow() { }
    // The page closed itself. Delete the view later, not during this call.
    virtual void closeWindow() { }
    // A <select> was tapped: show the items and return the chosen index, or
    // -1 if the choice was cancelled.
    virtual int runSelectPopup(const Text* /* items */, int /* count */, int /* selectedIndex */) { return -1; }
    // A finger rested on a link of the web, an image, or an image in a link, at
    // a point of the view. The client can offer WebView::openPressedLink(),
    // copyPressedLink() and savePressedImage(). What is not there is empty.
    virtual void didPressLinkOrImage(int /* x */, int /* y */, Text /* url */, Text /* imageFileName */) { }
    // A finger rested on nothing of the kind, nor on text. The client can offer
    // WebView::selectTextWithNextTouch().
    virtual void didPressPage(int /* x */, int /* y */) { }
    // A finger selected text or put the caret in a field: a menu of the
    // commands in the mask can open at a point of the view.
    virtual void didPressEditableText(int /* x */, int /* y */, unsigned /* 1 << EditCommand */) { }
    // The system's name of a command, for the bar over selected text. Without
    // one it has an English name.
    virtual bool editCommandLabel(EditCommand, TextResult&) { return false; }
    // With composited video, called before a composited frame is presented
    // when its transparent video holes appear or are all gone: the window
    // must then let what is under it show through its surface's alpha.
    virtual void setVideoUnderlayVisible(bool) { }
    // An element of the page fills the view, or no longer does: give the view the
    // whole screen meanwhile, held sideways for a wide video.
    virtual void didChangeFullscreen(bool /* fullscreen */, bool /* landscape */) { }

protected:
    ~WebViewClient() = default;
};

// Native MMF media callbacks run on the application's event loop. A backend
// must cancel its callbacks before it is destroyed. Errors are native TInt
// values (zero means success); dimensions are zero for an audio-only file.
class MediaPlayerClient {
public:
    virtual ~MediaPlayerClient() = default;
    virtual void mediaPlayerOpened(int error, double duration, int width, int height, bool hasAudio) = 0;
    virtual void mediaPlayerEnded(int error) = 0;
};

class MediaPlayer {
public:
    virtual ~MediaPlayer() = default;
    // WebCore owns network policy and downloading. Native players receive
    // local files; the writer must make appended bytes visible to the reader.
    virtual int createFile(const char* utf8Path) = 0;
    virtual int appendToFile(const char*, unsigned length) = 0;
    virtual int flushFile() = 0;
    virtual void closeFile() = 0;
    virtual void open(const char* utf8Path) = 0;
    virtual int play() = 0;
    virtual int pause() = 0;
    virtual int position(double& seconds) const = 0;
    virtual int setPosition(double seconds) = 0;
    virtual int setVolume(double volume) = 0;
    // Window-relative coordinates; an empty clip hides the native surface.
    virtual int setVideoRect(const Rect&, const Rect&) { return 0; }
};

class WebView {
public:
    // Once per process, before the first WebView. dataDirectory holds the
    // cookie database and the caches.
    static void initializeProcess(const char* dataDirectory);
    // The most the HTTP cache may take, where the disk has the space.
    static void setDiskCacheSize(unsigned bytes);

    // The engine's timers and tasks run when the application calls
    // runPendingWork(). wakeUp is called, from any thread, whenever there is
    // new work; it must only signal the application's event loop.
    static void setWakeUpCallback(void (*wakeUp)(void* context), void* context);
    static void runPendingWork();
    // Microseconds until the next timer is due, or -1 if none is scheduled.
    static int64_t microsecondsUntilNextTimer();

    // Whether the clients implement createMediaPlayer().
    static void setMediaEnabled(bool);
    // Log per-stage timings of composited frames about once a second.
    static void setFrameStatsEnabled(bool);
    // Composite every page with EGL once a native window is set (default),
    // so scrolling moves cached GPU tiles instead of repainting. Off, the
    // embedding presents ordinary pages and EGL is used only for pages with
    // composited layers. Takes effect at the next setNativeWindow().
    static void setTiledCompositingEnabled(bool);
    // The embedding shows native video in a window of its own under the
    // view's window (the media player factory's video window). A composited
    // page then keeps EGL while a video plays, leaving transparent holes
    // over it, instead of going to software painting.
    static void setCompositedVideoEnabled(bool);
    // Compose layers with Skia into a retained frame and present that
    // (default); off, layers are drawn straight into the window. Set before
    // the first setNativeWindow().
    static void setSkiaCompositionEnabled(bool);
    // Paint page tiles on the GPU (default); off, they are painted on the
    // CPU and uploaded.
    static void setGPURasterizationEnabled(bool);
    // Off gives the compositor a GL context of its own beside Skia's.
    static void setSharedGLContextEnabled(bool);
    // Scroll and present the page on a thread of its own, which takes touches
    // from the source; without one, or off, the main thread does it. Set
    // before the first setNativeWindow().
    static void setTouchSource(TouchSource*);
    static void setPresentationThreadEnabled(bool);
    // Tells pages that the user prefers reduced motion, for views created later.
    static void setPrefersReducedMotion(bool);
    // The User-Agent for every site, in ASCII; empty for the default ones. A
    // view that asks for a desktop one still sends that.
    static void setUserAgent(const char*);
    // Draw backdrop-filter (off by default: it costs about 10 ms a frame on a
    // Nokia 808; without it the element shows the page under it unfiltered).
    static void setBackdropFiltersEnabled(bool);
    // A command came of which TouchSample::Type::Leave told.
    static void leaveArrived();
    // Loads wait while the starter, called on the main thread, brings up a
    // connection; it answers with one of the three below. Without a starter
    // the system starts its default connection.
    static void setNetworkConnectionStarter(void (*)(void*), void* context);
    // By the name RConnection::Name() gives.
    static void networkConnectionDidStart(const unsigned short* name, int length);
    static void networkConnectionDidFail();
    // The next load starts another one.
    static void networkConnectionDidClose();
    // Hold page timers while the user touches or scrolls (default), so
    // their scripts do not run between the frames of a scroll.
    static void setTimersDeferredDuringInput(bool);
    // Run JIT compiler threads at the UI thread's priority instead of below
    // it (on by default). Set before the first page loads.
    static void setCompilerThreadsShareUIPriority(bool);
    // Web Audio output, 0..1 of the device volume (default 1).
    static void setWebAudioVolume(double);

    static WebView* create(WebViewClient&, int width, int height);
    virtual ~WebView() = default;

    virtual void setSize(int width, int height) = 0;
    // Native RWindow lifetime extends until setNativeWindow(nullptr).
    virtual bool setNativeWindow(void*) { return false; }
    virtual bool usesAcceleratedCompositing() const { return false; }
    virtual void renderCompositedFrame() { }
    // MMF Utility2 owns the RWindow background while native video is open.
    // Embedders must suspend their own background surface during this time.
    virtual bool requiresNativeVideoWindow() const { return false; }
    // Paints area into a 32-bit buffer of premultiplied ARGB words
    // (0xAARRGGBB) that covers the whole view.
    virtual void paint(uint8_t* pixels, int stride, const Rect& area) = 0;
    // The whole view as it was last shown, at less cost than paint().
    virtual void paintSnapshot(uint8_t* pixels, int stride) = 0;
    // Brings style and layout up to date; paint() does this itself, so
    // calling it first only separates the cost.
    virtual void updateLayout() { }

    // url is UTF-8; text without a scheme is treated as http://.
    virtual void load(const char* url) = 0;
    virtual void reload() = 0;
    virtual void stop() = 0;
    virtual bool hasActiveDownload() const { return false; }
    virtual void cancelDownload(uint64_t /* identifier */) { }
    // Permanent shutdown: detach callbacks and cancel before the native client
    // or view is destroyed, while its event loop is still available.
    virtual void detachDownloads() { }
    virtual void goBack() = 0;
    virtual void goForward() = 0;
    virtual bool canGoBack() const = 0;
    virtual bool canGoForward() const = 0;
    // For an embedding with a history list of its own: how many entries the
    // page has added, and going to the nearest entry with a URL.
    virtual unsigned historyAdditions() const { return 0; }
    virtual bool goToHistoryURL(const char* /* url */) { return false; }

    // A hidden page stops animating, and its videos leave the screen.
    virtual void setVisible(bool) = 0;
    virtual void leaveFullscreen() { }
    virtual void setFocused(bool) = 0;
    // Audible media and AudioContext start only from a user gesture by
    // default (HTML "allowed to play"). Test harnesses may lift this.
    virtual void setMediaPlaybackRequiresUserGesture(bool) { }
    // Taps become clicks; drags scroll.
    virtual void handlePointer(PointerEvent, int x, int y) = 0;
    // Returns the accepted capacity; zero retains the mouse-only fallback.
    virtual unsigned setTouchCapabilities(unsigned) { return 0; }
    // Each frame includes stationary contacts as well as changed contacts.
    // gesture is that of the first finger's TouchSample, or 0.
    // Returns true only when an unprevented single-finger tap clicked.
    virtual bool handleTouch(const TouchPoint*, unsigned, unsigned /* modifiers */, unsigned /* gesture */ = 0) { return false; }
    // The view's name in the samples of the touch source.
    virtual void setTouchView(int) { }
    // Native input may open only after a direct tap on the field still focused.
    virtual bool lastTapWasOnFocusedEditableElement() const { return false; }
    virtual void cancelTouches() { }
    virtual void scrollBy(int dx, int dy) = 0;
    // Whether neither the page nor a box around the last touch can scroll up.
    virtual bool isAtTop() const { return true; }
    // windowsKeyCode is a Windows virtual key code (VK_*), text the characters
    // the key produces. Returns whether the page handled the key.
    virtual bool handleKey(bool isDown, int windowsKeyCode, Text, unsigned modifiers) = 0;

    // Trusted native menu actions; command handlers still enforce editable,
    // password and selection rules and dispatch normal DOM clipboard events.
    virtual bool canExecuteEditCommand(EditCommand) const { return false; }
    virtual bool executeEditCommand(EditCommand) { return false; }

    // Those of the last didPressLinkOrImage().
    virtual void openPressedLink() { }
    virtual void copyPressedLink() { }
    // In the format of the file name's extension.
    virtual bool savePressedImage(Text /* path */) { return false; }

    // The next finger on the page selects text instead of moving the page.
    virtual void selectTextWithNextTouch() { }

    // Editing in the focused field, for the input method. Offsets are UTF-16
    // positions in the field's text, which includes the composition.
    virtual InputType focusedInputType() const = 0;
    virtual int editableTextLength() const = 0;
    virtual int maximumEditableTextLength() const = 0;
    // Copies up to length characters from start and returns how many it copied.
    virtual int copyEditableText(int start, int length, uint16_t* buffer) const = 0;
    virtual void selection(int& anchor, int& focus) const = 0;
    virtual void setSelection(int anchor, int focus) = 0;
    // Replaces the selection, or the current composition, with marked text;
    // cursor is a position within that text.
    virtual void setComposition(Text, int cursor) = 0;
    // Replaces the composition with text and ends it.
    virtual void confirmComposition(Text) = 0;
    // Removes the composition.
    virtual void cancelComposition() = 0;
    // Page-text search, implemented by the AVKON find command. Highlights
    // every match and moves the selection to the next match in the requested
    // direction. Returns the number of matches, capped for a slow phone.
    virtual unsigned findText(Text, bool /*forward*/ = true) { return 0; }
    // Removes the find highlights, e.g. before a different query.
    virtual void clearFindText() { }
    // Zooms the page around the centre of the view by one step. Returns
    // true when the page scale actually changed.
    virtual bool zoomPage(bool /*zoomIn*/) { return false; }
    // Controls whether newly loaded pages fetch and display images.
    virtual void setImagesEnabled(bool) { }
    // Removes every stored cookie. The next request starts signed out.
    virtual void clearCookies() { }
    virtual void clearCache() { }
    // Removes every origin's local storage and databases, and the passwords
    // given to servers.
    virtual void clearSiteStorage() { }
    // Leaves only the current page to go back or forward to, and no visited links.
    virtual void clearHistory() { }
    // For all views. The cookies there are stay stored.
    virtual void setCookiesEnabled(bool) { }
    // When true, requests carry a desktop browser User-Agent instead of the
    // default Symbian mobile one. The embedding reloads the current page.
    virtual void setDesktopUserAgent(bool /*desktop*/) { }
    // The caret in view coordinates.
    virtual Rect caretRect() const = 0;
};

} // namespace WebKitSymbian
