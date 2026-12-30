#include "PageInput.h"

#include <aknedsts.h>
#include <aknedstsobs.h>
#include <coeaui.h>
#include <coemain.h>
#include <eikappui.h>
#include <eikon.hrh>
#include <txtfrmat.h>

// aknextendedinputcapabilities.h (eikctl.dll) is missing from the public SDKs.
class CAknExtendedInputCapabilities : public CBase {
public:
    ENGINE_CHANNEL_DELETE
    enum { ETypeId = 0x10282348 };
    enum TEvent { EActivatePenInputRequest = 0 };
    enum TEditorType { EUndefined, EEdwinBased };
    IMPORT_C static CAknExtendedInputCapabilities* NewL();
    IMPORT_C void SetEditorType(TInt aEditorType);
    IMPORT_C void ReportEventL(TInt aEvent, TAny* aParams);
};

using namespace EngineProtocol;

// WebKitSymbian::InputType, Modifier and Windows key codes.
enum TInputType { EInputNone, EInputText, EInputPassword, EInputNumber, EInputTelephone, EInputEmail, EInputUrl, EInputSearch, EInputMultiLine };
enum { KShiftKey = 1, KControlKey = 2, KAltKey = 4 };
enum {
    KVkBack = 0x08, KVkTab = 0x09, KVkReturn = 0x0D, KVkEscape = 0x1B, KVkPrior = 0x21, KVkNext = 0x22, KVkEnd = 0x23, KVkHome = 0x24,
    KVkLeft = 0x25, KVkUp = 0x26, KVkRight = 0x27, KVkDown = 0x28, KVkDelete = 0x2E
};

const TInt KEditorFlags = EAknEditorFlagEnablePartialScreen | EAknEditorFlagSelectionVisible;
// aknconsts.h of later SDKs: the split view input opened or closed.
const TInt KSplitInputEnabled = 0x2001E2C0;
const TInt KSplitInputDisabled = 0x2001E2C1;

static TUint Modifiers(TUint aNative)
    {
    TUint modifiers = 0;
    if (aNative & (EModifierShift | EModifierLeftShift | EModifierRightShift))
        modifiers |= KShiftKey;
    if (aNative & (EModifierCtrl | EModifierLeftCtrl | EModifierRightCtrl))
        modifiers |= KControlKey;
    if (aNative & (EModifierAlt | EModifierLeftAlt | EModifierRightAlt))
        modifiers |= KAltKey;
    return modifiers;
    }

static TInt WindowsKeyCode(TUint aCode)
    {
    switch (aCode)
        {
    case EKeyBackspace: return KVkBack;
    case EKeyTab: return KVkTab;
    case EKeyEnter:
    case EKeyDevice3: return KVkReturn;
    case EKeyEscape: return KVkEscape;
    case EKeyPageUp: return KVkPrior;
    case EKeyPageDown: return KVkNext;
    case EKeyHome: return KVkHome;
    case EKeyEnd: return KVkEnd;
    case EKeyLeftArrow: return KVkLeft;
    case EKeyUpArrow: return KVkUp;
    case EKeyRightArrow: return KVkRight;
    case EKeyDownArrow: return KVkDown;
    case EKeyDelete: return KVkDelete;
        }
    if (aCode >= 'a' && aCode <= 'z')
        return aCode - 'a' + 'A';
    if ((aCode >= 'A' && aCode <= 'Z') || (aCode >= '0' && aCode <= '9') || aCode == ' ')
        return aCode;
    return 0;
    }

CPageInput* CPageInput::NewL(CCoeControl& aControl, CEngineClient& aClient)
    {
    CPageInput* self = new (ELeave) CPageInput(aControl, aClient);
    CleanupStack::PushL(self);
    self->ConstructL();
    CleanupStack::Pop(self);
    return self;
    }

CPageInput::CPageInput(CCoeControl& aControl, CEngineClient& aClient)
    : iControl(aControl), iClient(aClient), iEditorStale(ETrue)
    {
    }

void CPageInput::ConstructL()
    {
    iEditor = static_cast<TState*>(User::AllocZL(sizeof(TState)));
    CAknEdwinState* state = new (ELeave) CAknEdwinState;
    iEditorState = state;
    state->SetObjectProvider(&iControl);
    state->SetFlags(KEditorFlags);
    iExtendedInput = CAknExtendedInputCapabilities::NewL();
    iExtendedInput->SetEditorType(CAknExtendedInputCapabilities::EEdwinBased);
    }

CPageInput::~CPageInput()
    {
    delete iEditorState;
    delete iExtendedInput;
    User::Free(iEditor);
    User::Free(iInlineText);
    }

void CPageInput::Reset()
    {
    iEditable = EFalse;
    iInputType = EInputNone;
    iInlineEditing = EFalse;
    SetInlineText(NULL);
    iEditorStale = ETrue;
    CCoeEnv::Static()->InputCapabilitiesChanged();
    }

TBool CPageInput::IsMultiLine() const
    {
    return iInputType == EInputMultiLine;
    }

void CPageInput::SetInlineText(HBufC* aText)
    {
    User::Free(iInlineText);
    iInlineText = aText;
    }

TBool CPageInput::HandleEngineEventL(const TMessage& aMessage)
    {
    switch (aMessage.iType)
        {
    case EEditingChanged:
        UpdateEditorL();
        return ETrue;
    case ESelectionChanged:
        iEditorStale = ETrue;
        if (iSplitInput && iEditable)
            RevealCaret();
        if (iEditable)
            ReportEditorEventL(MAknEdStateObserver::EAknSyncEdwinState);
        return ETrue;
    case ETappedField:
        UpdateEditorL();
        if (iEditable)
            iExtendedInput->ReportEventL(CAknExtendedInputCapabilities::EActivatePenInputRequest, NULL);
        return ETrue;
        }
    return EFalse;
    }

void CPageInput::HandleResize()
    {
    if (iEditable)
        RevealCaret();
    }

void CPageInput::HandleResourceChange(TInt aType)
    {
    if (aType == KSplitInputEnabled)
        {
        iSplitInput = ETrue;
        RevealCaret();
        }
    else if (aType == KSplitInputDisabled)
        iSplitInput = EFalse;
    }

// In milliseconds. The window server's time: a busy phone delivers several
// events at once, and the speed of the finger comes from their times.
TUint32 CPageInput::PointerTime() const
    {
    TTime time;
    time.UniversalTime();
    const TWsEvent& event = CCoeEnv::Static()->LastEvent();
    if (event.Type() == EEventPointer)
        time = event.Time();
    return I64LOW(time.Int64() / 1000);
    }

void CPageInput::HandlePointer(const TPointerEvent& aEvent, const TPoint& aPosition)
    {
    const TAdvancedPointerEvent* advanced = aEvent.AdvancedPointerEvent();
    const TInt pointer = advanced ? advanced->PointerNumber() : 0;
    if (pointer < 0 || pointer >= KMaximumPointers)
        return;
    const TInt32 position = PackPoint(aPosition.iX, aPosition.iY);
    TTouch touch;
    touch.iType = aEvent.iType;
    touch.iView = iView;
    touch.iPointer = pointer;
    touch.iGesture = iGestures[pointer] + (aEvent.iType == TPointerEvent::EButton1Down);
    touch.iPosition = position;
    touch.iTime = PointerTime();
    iClient.AddTouch(touch);
    TDrag* drag = iClient.Drags();
    drag = drag ? drag + pointer : NULL;
    switch (aEvent.iType)
        {
    case TPointerEvent::EButton1Down:
        ++iGestures[pointer];
        if (drag)
            {
            drag->iPosition = position;
            drag->iGesture = iGestures[pointer];
            drag->iPending = EFalse;
            }
        break;
    case TPointerEvent::EDrag:
        if (drag)
            {
            drag->iPosition = position;
            if (drag->iPending)
                return;
            drag->iPending = ETrue;
            }
        break;
    case TPointerEvent::EButton1Up:
    case TPointerEvent::EOutOfRange:
        break;
    default:
        return;
        }
    Channel().Send(EPointer, iView, aEvent.iType, pointer, position, advanced ? advanced->Pressure() : -1,
        aEvent.iModifiers, iGestures[pointer]);
    }

TKeyResponse CPageInput::OfferKey(const TKeyEvent& aKeyEvent, TEventCode aType)
    {
    if (aType != EEventKey)
        return EKeyWasNotConsumed;
    TUint code = aKeyEvent.iCode;
    TUint modifiers = Modifiers(aKeyEvent.iModifiers);
    // Ctrl+letter arrives as a C0 code; the scan code tells it from Tab, Enter.
    if ((modifiers & KControlKey) && !(modifiers & KAltKey) && code >= 1 && code <= 26
        && aKeyEvent.iScanCode >= 'A' && aKeyEvent.iScanCode <= 'Z')
        code += 'a' - 1;
    TInt key = WindowsKeyCode(code);
    TInt character = 0;
    if (code == EKeyEnter || code == EKeyDevice3)
        character = '\r';
    else if (code >= ' ' && code < ENonCharacterKeyBase && code != EKeyDelete)
        character = code;
    if (!key && !character)
        return EKeyWasNotConsumed;
    Channel().Send(EKey, iView, key, character, modifiers);
    iEditorStale = iUnsynchronized = ETrue;
    return EKeyWasConsumed;
    }

// The page's fields

const TState& CPageInput::State() const
    {
    if (iUnsynchronized)
        {
        iClient.Sync();
        iUnsynchronized = EFalse;
        }
    if (iEditorStale)
        {
        iClient.ReadState(*iEditor);
        iEditorStale = EFalse;
        }
    return *iEditor;
    }

TCoeInputCapabilities CPageInput::Capabilities() const
    {
    if (!iEditable)
        return TCoeInputCapabilities(TCoeInputCapabilities::ENone);
    TUint capabilities = TCoeInputCapabilities::ENavigation;
    if (iInputType == EInputPassword)
        capabilities |= TCoeInputCapabilities::ESecretText;
    else if (iInputType == EInputNumber)
        capabilities |= TCoeInputCapabilities::EWesternNumericReal;
    else
        capabilities |= TCoeInputCapabilities::EAllText;
    CPageInput* self = const_cast<CPageInput*>(this);
    TCoeInputCapabilities result(capabilities, self, NULL);
    result.SetObjectProvider(&iControl);
    return result;
    }

TTypeUid::Ptr CPageInput::MopSupplyObject(TTypeUid aId)
    {
    if (aId.iUid == CAknExtendedInputCapabilities::ETypeId)
        return aId.MakePtr(iExtendedInput);
    return TTypeUid::Null();
    }

void CPageInput::UpdateEditorL()
    {
    iEditorStale = ETrue;
    const TState& state = State();
    TInt type = state.iView == iView ? state.iInputType : EInputNone;
    if (type == iInputType && iEditable == (type != EInputNone))
        return;
    iInputType = type;
    iEditable = type != EInputNone;
    if (iInlineEditing && !iEditable)
        {
        iInlineEditing = EFalse;
        SetInlineText(NULL);
        }
    CAknEdwinState* editor = static_cast<CAknEdwinState*>(iEditorState);
    if (iEditable && editor && iEditorStateUid == KNullUid)
        {
        TInt flags = KEditorFlags;
        TInt mode = EAknEditorTextInputMode;
        TInt permitted = EAknEditorAllInputModes;
        TInt letterCase = EAknEditorTextCase;
        switch (type)
            {
        case EInputPassword:
            flags |= EAknEditorFlagNoT9 | EAknEditorFlagLatinInputModesOnly;
            mode = EAknEditorSecretAlphaInputMode;
            permitted = EAknEditorSecretAlphaInputMode | EAknEditorNumericInputMode;
            letterCase = EAknEditorLowerCase;
            break;
        case EInputNumber:
        case EInputTelephone:
            mode = permitted = EAknEditorNumericInputMode;
            break;
        case EInputEmail:
        case EInputUrl:
            flags |= EAknEditorFlagNoT9 | EAknEditorFlagLatinInputModesOnly;
            letterCase = EAknEditorLowerCase;
            break;
            }
        editor->SetFlags(flags);
        editor->SetDefaultInputMode(mode);
        editor->SetCurrentInputMode(mode);
        editor->SetPermittedInputModes(permitted);
        editor->SetDefaultCase(letterCase);
        editor->SetCurrentCase(letterCase);
        editor->SetPermittedCases(EAknEditorAllCaseModes);
        editor->SetNumericKeymap(EAknEditorStandardNumberModeKeymap);
        editor->ReportAknEdStateEventL(MAknEdStateObserver::EAknEdwinStateFlagsUpdate);
        editor->ReportAknEdStateEventL(MAknEdStateObserver::EAknEdwinStateInputModeUpdate);
        editor->ReportAknEdStateEventL(MAknEdStateObserver::EAknEdwinStateCaseModeUpdate);
        }
    CCoeEnv::Static()->InputCapabilitiesChanged();
    }

void CPageInput::ReportEditorEventL(TInt aEvent)
    {
    if (iEditorState && iEditorStateUid == KNullUid)
        static_cast<CAknEdwinState*>(iEditorState)->ReportAknEdStateEventL(MAknEdStateObserver::EAknEdwinStateEvent(aEvent));
    }

// Keeps the caret in view as the split view input opens over the page. Many
// pages move a field to their top themselves, so it scrolls only if it has to.
void CPageInput::RevealCaret()
    {
    if (!iEditable)
        return;
    iUnsynchronized = iEditorStale = ETrue;
    const TState& state = State();
    const TInt margin = 16;
    TInt height = iControl.Size().iHeight;
    if (iSplitInput)
        {
        // The part of the screen above the input
        const TRect client = static_cast<CEikAppUi*>(CCoeEnv::Static()->AppUi())->ClientRect();
        const TInt visible = client.iBr.iY - iControl.PositionRelativeToScreen().iY;
        if (visible > 0)
            height = Min(height, visible);
        }
    const TInt bottom = state.iCaretY + state.iCaretHeight;
    if (state.iCaretY < 0)
        Channel().Send(EScrollBy, iView, 0, state.iCaretY - margin);
    else if (bottom > height)
        Channel().Send(EScrollBy, iView, 0, bottom + margin - height);
    }

void CPageInput::SendComposition(TInt aCommand, const TDesC& aText, TInt aCursor)
    {
    Channel().SendText(iView, aText);
    Channel().Send(aCommand, iView, aCursor);
    iEditorStale = iUnsynchronized = ETrue;
    }

void CPageInput::StartFepInlineEditL(const TDesC& aText, TInt aCursor, TBool, const MFormCustomDraw*,
    MFepInlineTextFormatRetriever&, MFepPointerEventHandlerDuringInlineEdit&)
    {
    iInlineEditing = ETrue;
    UpdateFepInlineTextL(aText, aCursor);
    }

void CPageInput::StartFepInlineEditL(TBool& aSetToTrue, const TCursorSelection& aSelection, const TDesC& aText, TInt aCursor,
    TBool, const MFormCustomDraw*, MFepInlineTextFormatRetriever&, MFepPointerEventHandlerDuringInlineEdit&)
    {
    aSetToTrue = ETrue;
    SetCursorSelectionForFepL(aSelection);
    iInlineEditing = ETrue;
    UpdateFepInlineTextL(aText, aCursor);
    }

void CPageInput::UpdateFepInlineTextL(const TDesC& aText, TInt aCursor)
    {
    SetInlineText(aText.AllocL());
    SendComposition(ESetComposition, *iInlineText, aCursor);
    }

void CPageInput::SetInlineEditingCursorVisibilityL(TBool)
    {
    }

void CPageInput::CancelFepInlineEdit()
    {
    if (!iInlineEditing)
        return;
    iInlineEditing = EFalse;
    SetInlineText(NULL);
    Channel().Send(ECancelComposition, iView);
    iEditorStale = iUnsynchronized = ETrue;
    }

void CPageInput::DoCommitFepInlineEditL()
    {
    if (!iInlineEditing)
        return;
    iInlineEditing = EFalse;
    SendComposition(EConfirmComposition, iInlineText ? *iInlineText : KNullDesC(), 0);
    SetInlineText(NULL);
    }

TInt CPageInput::DocumentLengthForFep() const
    {
    return State().iTextLength;
    }

TInt CPageInput::DocumentMaximumLengthForFep() const
    {
    return State().iMaximumLength;
    }

void CPageInput::SetCursorSelectionForFepL(const TCursorSelection& aSelection)
    {
    Channel().Send(ESetSelection, iView, aSelection.iAnchorPos, aSelection.iCursorPos);
    iEditorStale = iUnsynchronized = ETrue;
    }

void CPageInput::GetCursorSelectionForFep(TCursorSelection& aSelection) const
    {
    const TState& state = State();
    aSelection.SetSelection(state.iFocus, state.iAnchor);
    }

void CPageInput::GetEditorContentForFep(TDes& aContent, TInt aPosition, TInt aLength) const
    {
    const TState& state = State();
    aContent.Zero();
    TInt start = aPosition - state.iTextStart;
    if (start < 0 || start >= state.iTextCount)
        return;
    TInt length = Min(Min(aLength, aContent.MaxLength()), state.iTextCount - start);
    if (length > 0)
        aContent.Copy(state.iText + start, length);
    }

void CPageInput::GetFormatForFep(TCharFormat& aFormat, TInt) const
    {
    aFormat = TCharFormat();
    }

void CPageInput::GetScreenCoordinatesForFepL(TPoint& aBaseLine, TInt& aHeight, TInt& aAscent, TInt) const
    {
    const TState& state = State();
    aHeight = state.iCaretHeight;
    aAscent = aHeight * 4 / 5;
    aBaseLine = iControl.PositionRelativeToScreen() + TPoint(state.iCaretX, state.iCaretY + aAscent);
    }

MCoeFepAwareTextEditor_Extension1* CPageInput::Extension1(TBool& aSetToTrue)
    {
    aSetToTrue = ETrue;
    return this;
    }

void CPageInput::SetStateTransferingOwnershipL(CState* aState, TUid aTypeSafetyUid)
    {
    if (aState != iEditorState)
        delete iEditorState;
    iEditorState = aState;
    iEditorStateUid = aTypeSafetyUid;
    }

MCoeFepAwareTextEditor_Extension1::CState* CPageInput::State(TUid aTypeSafetyUid)
    {
    return aTypeSafetyUid == iEditorStateUid ? iEditorState : NULL;
    }

void CPageInput::SetCursorType(TBool& aSetToTrue, const TTextCursor&)
    {
    aSetToTrue = ETrue;
    }
