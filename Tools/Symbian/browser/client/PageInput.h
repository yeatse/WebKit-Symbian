// Touches, keys and the input method for a control that shows a page: what
// the fields of the page look like to the FEP is a copy of the engine's state.
#ifndef PAGE_INPUT_H
#define PAGE_INPUT_H

#include "EngineClient.h"

#include <coecntrl.h>
#include <fepbase.h>

class CAknExtendedInputCapabilities;

class CPageInput : public CBase, public MCoeFepAwareTextEditor, public MCoeFepAwareTextEditor_Extension1
    {
public:
    ENGINE_CHANNEL_DELETE
    // aControl is the one that has the focus with the page.
    static CPageInput* NewL(CCoeControl& aControl, CEngineClient& aClient);
    ~CPageInput();

    void SetView(TInt aView) { iView = aView; }
    // The engine has a new view, without any field.
    void Reset();

    // At a point of the page.
    void HandlePointer(const TPointerEvent& aEvent, const TPoint& aPosition);
    TKeyResponse OfferKey(const TKeyEvent& aEvent, TEventCode aType);
    // False if the message is about something else.
    TBool HandleEngineEventL(const EngineProtocol::TMessage& aMessage);
    void HandleResourceChange(TInt aType);
    void HandleResize();

    TCoeInputCapabilities Capabilities() const;
    TTypeUid::Ptr MopSupplyObject(TTypeUid aId);
    TBool IsEditable() const { return iEditable; }
    TBool IsMultiLine() const;

private:
    CPageInput(CCoeControl& aControl, CEngineClient& aClient);
    void ConstructL();
    CEngineChannel& Channel() const { return iClient.Channel(); }
    const EngineProtocol::TState& State() const;
    TUint32 PointerTime() const;
    void UpdateEditorL();
    void ReportEditorEventL(TInt aEvent);
    void RevealCaret();
    void SendComposition(TInt aCommand, const TDesC& aText, TInt aCursor);
    void SetInlineText(HBufC* aText);

    // MCoeFepAwareTextEditor
    void StartFepInlineEditL(const TDesC& aText, TInt aCursor, TBool aCursorVisibility, const MFormCustomDraw* aCustomDraw,
        MFepInlineTextFormatRetriever& aFormat, MFepPointerEventHandlerDuringInlineEdit& aPointer);
    void UpdateFepInlineTextL(const TDesC& aText, TInt aCursor);
    void SetInlineEditingCursorVisibilityL(TBool aVisible);
    void CancelFepInlineEdit();
    TInt DocumentLengthForFep() const;
    TInt DocumentMaximumLengthForFep() const;
    void SetCursorSelectionForFepL(const TCursorSelection& aSelection);
    void GetCursorSelectionForFep(TCursorSelection& aSelection) const;
    void GetEditorContentForFep(TDes& aContent, TInt aPosition, TInt aLength) const;
    void GetFormatForFep(TCharFormat& aFormat, TInt aPosition) const;
    void GetScreenCoordinatesForFepL(TPoint& aBaseLine, TInt& aHeight, TInt& aAscent, TInt aPosition) const;
    void DoCommitFepInlineEditL();
    MCoeFepAwareTextEditor_Extension1* Extension1(TBool& aSetToTrue);
    // MCoeFepAwareTextEditor_Extension1
    void SetStateTransferingOwnershipL(CState* aState, TUid aTypeSafetyUid);
    CState* State(TUid aTypeSafetyUid);
    void StartFepInlineEditL(TBool& aSetToTrue, const TCursorSelection& aSelection, const TDesC& aText, TInt aCursor,
        TBool aCursorVisibility, const MFormCustomDraw* aCustomDraw, MFepInlineTextFormatRetriever& aFormat,
        MFepPointerEventHandlerDuringInlineEdit& aPointer);
    void SetCursorType(TBool& aSetToTrue, const TTextCursor& aCursor);
#ifdef __clang__
    // fepbase.dll, which has these defaults, has no import proxy in that SDK.
    void MCoeFepAwareTextEditor_Reserved_2() { }
    MCoeFepLayDocExtension* GetFepLayDocExtension(TBool&) { return NULL; }
    void MCoeFepAwareTextEditor_Extension1_Reserved_4() { }
#endif

    CCoeControl& iControl;
    CEngineClient& iClient;
    TInt iView;
    TInt iGestures[EngineProtocol::KMaximumPointers];

    // Emulates a synchronous editor on the engine's shared state.
    mutable EngineProtocol::TState* iEditor;
    mutable TBool iEditorStale;
    mutable TBool iUnsynchronized;
    CState* iEditorState;
    TUid iEditorStateUid;
    CAknExtendedInputCapabilities* iExtendedInput;
    TBool iEditable;
    TInt iInputType;
    HBufC* iInlineText;
    TBool iInlineEditing;
    TBool iSplitInput;
    };

#endif
