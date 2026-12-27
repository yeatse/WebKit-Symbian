// The channel between the BrowserEngine.dll facade, inside the phone's own
// browser process, and the engine process. Plain C++98: the facade is built
// with the Symbian SDK's GCC 4.4, the engine with the WebKit toolchain.
//
// Two message queues carry fixed-size messages, one each way, so that neither
// side waits for the other. Longer text goes ahead of its message in EText
// messages. The page is in windows of the engine process, behind a hole that
// the browser makes in its own.
#ifndef BROWSERNG_ENGINE_PROTOCOL_H
#define BROWSERNG_ENGINE_PROTOCOL_H

#include <e32std.h>

namespace EngineProtocol {

const TInt KVersion = 4;
const TInt KQueueSlots = 64;
const TInt KMessageTextLength = 108;
const TInt KMessageArguments = 8;
const TInt KStateTextLength = 4096;
const TInt KTransferLength = 32 * 1024; // of the buffer after the state

// Process parameter slots of the engine; slot 0 is the command line.
enum TParameterSlot {
    ECommandQueueSlot = 1,
    EEventQueueSlot,
    EStateChunkSlot,
    ESyncSemaphoreSlot,
    EClientProcessSlot,
    EVersionSlot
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
    EVisible, // visible, window group to be behind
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
    EClearCookies,
    EClearStorage,
    EDialogReply, // dialog, result; texts
    ECancelDownload,
    EDownloadTaken, // the buffer after the state is free
    EDownloadStop, // download
    ESync, // sequence
    EExit
};

enum TEvent {
    EReady = 0x100, // version
    EDisplayed, // the page of the last EUrl
    EPageTouched,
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

struct TMessage {
    TInt32 iType;
    TInt32 iView;
    TInt32 iArgs[KMessageArguments];
    TUint16 iLength;
    TUint16 iText[KMessageTextLength - 1];
};

// What the focused view shows, written by the engine and read by the
// facade's input method interface. iSequence is odd while it changes.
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
    TInt32 iEditCommands; // a bit per WebKitSymbian::EditCommand
    TUint16 iText[KStateTextLength];
};

} // namespace EngineProtocol

#endif
