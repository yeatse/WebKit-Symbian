// The channel between a browser, which is this project's own or the phone's
// with the BrowserEngine.dll of facade/, and the engine process. Plain C++98:
// the facade is built with the Symbian SDK's GCC 4.4.
//
// Two message queues carry fixed-size messages, one each way, so that neither
// side waits for the other. Longer text goes ahead of its message in EText
// messages. The engine renders the page to an EGL surface, which the browser
// shows in a window of its own, as the phone's own engine does.
#ifndef ENGINE_PROTOCOL_H
#define ENGINE_PROTOCOL_H

#include <e32std.h>

namespace EngineProtocol {

// Also the minor version of brwebkit.exe, by which a browser knows it.
const TInt KVersion = 13;
const TInt KQueueSlots = 64;
const TInt KMessageTextLength = 108;
const TInt KMessageArguments = 8;
const TInt KStateTextLength = 4096;
const TInt KTransferLength = 32 * 1024; // of the buffer after the state
const TInt KMaximumPointers = 8;
const TInt KTouchSlots = 64; // a power of two
const TInt KVolumeSteps = 10;

// Process parameter slots of the engine; slot 0 is the command line.
enum TParameterSlot {
    ECommandQueueSlot = 1,
    EEventQueueSlot,
    EStateChunkSlot,
    ESyncSemaphoreSlot,
    EClientProcessSlot,
    EClientKindSlot, // a TClient
    ETouchSemaphoreSlot
};

// Each kind has its settings, site data and way to download.
enum TClient {
    EPhoneBrowser,
    EOwnBrowser
};

enum TCommand {
    EText = 1, // args: whether the text ends here
    ECreateView, // rectangle on the screen
    EDestroyView,
    ESetRect, // rectangle on the screen
    ELoadUrl, // whether from the browser's history; text: URL
    ELoadHtml, // text: URL, HTML
    EPostUrl, // text: URL, content type, body as one unit a byte
    EReload,
    EStop,
    EGoBack,
    EGoForward,
    EFocus, // focused
    EVisible, // visible
    EPointer, // TPointerEvent::TType, pointer, position (PackPoint), pressure, event modifiers, gesture
    ESnapshot, // handle of an EColor16MAP bitmap to paint into
    EKey, // Windows key code, character, modifiers
    EScrollBy, // dx, dy
    ESetSelection, // anchor, focus
    ESetComposition, // cursor; text
    EConfirmComposition, // text
    ECancelComposition,
    EEditCommand, // WebKitSymbian::EditCommand
    EFindText, // forward; text
    EClearFind,
    EZoom, // in
    ESetImages, // enabled
    ESetDesktopSite, // enabled
    ESetVolume, // of all media, 0..KVolumeSteps
    EAllowAutoplay, // of media, without a touch
    EClearCookies,
    EClearStorage,
    EClearCache,
    EDialogReply, // dialog, result; texts
    ECancelDownload,
    EDownloadTaken, // the buffer after the state is free
    EDownloadStop, // download
    EClearHistory,
    ESetCookies, // enabled
    ESetCacheSize, // bytes
    ELinkCommand, // for the link of the last EContextMenu: TLinkCommand
    ESelectText, // with the next touch
    ESaveImage, // that of the last EContextMenu; text: path
    ELeaveFullscreen,
    ESync, // sequence
    EExit
};

enum TEvent {
    EReady = 0x100, // version
    EDisplayed, // the page of the last EUrl
    ESurface, // text: the TSurface of the page
    EBitmap, // where there is no surface: handle of an EColor16MAP bitmap, painted rectangle
    EVideoVisible, // whether the page's surface has holes for a video
    EVideoSurface, // text: the TSurface of the video, or nothing
    ETitle, // text
    EUrl, // whether a new history entry; text
    EProgress, // loading, 0..100
    EEditingChanged,
    ESelectionChanged,
    ETappedField,
    EDialog, // dialog, TDialog, two arguments; texts
    EDialogCancelled,
    EDownload, // for the phone's download manager: download, resumable; text: URL, header fields, file name, connection
    EDownloadData, // download, length in the buffer after the state
    EDownloadEnd, // download, error
    EDownloadStarted, // identifier
    EDownloadProgress, // identifier, received KB, total KB or -1
    EDownloadFinished, // identifier, failure, native error; path, description
    EShowWindow,
    ECloseWindow,
    // TContextMenu, position; for a link or an image its URL and the file name of
    // the image, or nothing; for a field 1 << EditCommand of each command. Our
    // own browser gets the names of the commands last.
    EContextMenu,
    EFullscreen, // whether the page wants the whole screen, and that held sideways
    EFindResult // matches
};

enum TDialog {
    EAlert, // message
    EConfirm, // message
    EPrompt, // message, default
    ESelect, // selected index; one text per item
    EAuthentication, // attempt; origin
    EChooseFile,
    EDownloadDestination, // source, suggested name
    ENewWindow // user gesture; the result is the new view
};

enum TContextMenu { ELinkMenu, EFieldMenu, EPageMenu };

enum TLinkCommand {
    EOpenLinkInNewWindow,
    ECopyLink
};

struct TMessage {
    TInt32 iType;
    TInt32 iView;
    TInt32 iArgs[KMessageArguments];
    TUint16 iLength;
    TUint16 iText[KMessageTextLength - 1];
};

// What the focused view shows, written by the engine and read by the
// browser's input method interface. iSequence is odd while it changes.
struct TState {
    volatile TInt32 iSequence;
    volatile TInt32 iSynced; // last ESync carried out
    TInt32 iView;
    TInt32 iInputType;
    TInt32 iCaretX;
    TInt32 iCaretY;
    TInt32 iCaretWidth;
    TInt32 iCaretHeight;
    TInt32 iAnchor;
    TInt32 iFocus;
    TInt32 iTextLength;
    TInt32 iMaximumLength;
    TInt32 iTextStart; // of iText in the field
    TInt32 iTextCount;
    TInt32 iCanGoBack; // a bit per view, by view number modulo 32
    TInt32 iCanGoForward;
    TInt32 iScrolled; // whether the page or a box around the last touch can scroll up, likewise
    TInt32 iEditCommands; // a bit per WebKitSymbian::EditCommand
    TInt32 iVolume;
    TUint16 iText[KStateTextLength];
};

// The latest drag of a pointer: at most one EPointer message a pointer is on
// its way, and the engine takes the position from here.
struct TDrag {
    volatile TInt32 iPending;
    volatile TInt32 iPosition;
    volatile TInt32 iGesture; // changes as the pointer goes down
};

// Every pointer event again, ahead of its EPointer message, for the thread of
// the engine that scrolls. The semaphore counts them; iWritten is of the
// browser, and a reader that falls behind loses the oldest.
struct TTouch {
    TInt32 iType; // TPointerEvent::TType or KLeaveTouch
    TInt32 iView;
    TInt32 iPointer;
    TInt32 iGesture;
    TInt32 iPosition;
    TUint32 iTime; // Milliseconds
};
// Stands for a command that LeavesPage(): that thread stops a script that
// keeps the engine from carrying it out.
const TInt KLeaveTouch = -1;
inline TBool LeavesPage(TInt aCommand)
{
    switch (aCommand) {
    case EDestroyView:
    case ELoadUrl:
    case ELoadHtml:
    case EPostUrl:
    case EReload:
    case EStop:
    case EGoBack:
    case EGoForward:
    case EExit:
        return ETrue;
    }
    return EFalse;
}
struct TTouches {
    volatile TUint32 iWritten;
    TTouch iTouches[KTouchSlots];
};

inline TInt32 PackPoint(TInt aX, TInt aY) { return (aX << 16) | (aY & 0xFFFF); }
inline TInt PackedX(TInt32 aPoint) { return aPoint >> 16; }
inline TInt PackedY(TInt32 aPoint) { return TInt16(aPoint); }

// The chunk both sides share: the state, the transfer buffer, a TDrag for
// each pointer, the touches.
const TInt KDragsOffset = sizeof(TState) + KTransferLength;
const TInt KTouchesOffset = KDragsOffset + KMaximumPointers * sizeof(TDrag);
const TInt KSharedLength = KTouchesOffset + sizeof(TTouches);

// The words of a TSurfaceConfiguration.
struct TSurface {
    TInt32 iSize;
    TUint32 iId[4];
    TInt32 iOrientation;
    TInt32 iExtent[4]; // in the window
    TInt32 iViewport[4]; // of the surface
    TInt32 iFlip;
};

} // namespace EngineProtocol

#endif
