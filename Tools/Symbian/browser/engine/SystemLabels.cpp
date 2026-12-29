#include "SystemLabels.h"

#include <barsc.h>
#include <barsread.h>
#include <bautils.h>
#include <f32file.h>

using WebKitSymbian::EditCommand;

namespace {

_LIT(KAvkonResources, "z:\\resource\\avkon.rsc");
_LIT(KInputResources, "z:\\resource\\fep\\aknfep.rsc");

// avkon.rsg, whose numbers are the same in every release since S60 1st Edition
constexpr TInt KEditTextMenu = 0x8cc0009; // R_AVKON_EDIT_TEXT_MENU
constexpr TInt KMarkableListMenu = 0x8cc000d; // R_AVKON_MENUPANE_MARKABLE_LIST_IMPLEMENTATION
// eikon.hrh and avkon.hrh
constexpr TInt KCommandCut = 0x120; // EEikCmdEditCut
constexpr TInt KCommandCopy = 0x121; // EEikCmdEditCopy
constexpr TInt KCommandPaste = 0x122; // EEikCmdEditPaste
constexpr TInt KCommandMarkAll = 0xfa1; // EAknMarkAll
// "Select all" of the input method, which has it since Symbian Belle
constexpr TInt KSelectAllText = 0x6ce8086;

HBufC8* ReadResourceLC(RFs& aFs, const TDesC& aFile, TInt aResource)
{
    TFileName name(aFile);
    BaflUtils::NearestLanguageFile(aFs, name);
    RResourceFile file;
    file.OpenL(aFs, name);
    CleanupClosePushL(file);
    file.ConfirmSignatureL();
    if (!file.OwnsResourceId(aResource))
        User::Leave(KErrNotFound);
    HBufC8* data = file.AllocReadL(aResource);
    CleanupStack::PopAndDestroy(&file);
    CleanupStack::PushL(data);
    return data;
}

// The text of a command in a MENU_PANE (eikon.rh).
HBufC* MenuTextL(RFs& aFs, TInt aMenu, TInt aCommand)
{
    HBufC8* data = ReadResourceLC(aFs, KAvkonResources, aMenu);
    TResourceReader reader;
    reader.SetBuffer(data);
    for (TInt count = reader.ReadInt16(); count > 0; --count) {
        TInt command = reader.ReadInt32();
        reader.Advance(2 * sizeof(TInt32)); // cascade, flags
        TPtrC text = reader.ReadTPtrC();
        if (command == aCommand) {
            HBufC* label = text.AllocL();
            CleanupStack::PopAndDestroy(data);
            return label;
        }
        reader.ReadTPtrC(); // extratxt
        reader.ReadTPtrC(); // bmpfile
        reader.Advance(2 * sizeof(TInt16) + sizeof(TInt32)); // bmpid, bmpmask, extension
    }
    User::Leave(KErrNotFound);
    return nullptr;
}

HBufC* SelectAllTextL(RFs& aFs)
{
    HBufC8* data = ReadResourceLC(aFs, KInputResources, KSelectAllText);
    // An LTEXT: its length, a byte of padding and the characters
    TInt length = data->Length() ? (*data)[0] : 0;
    if (!length || data->Length() != 2 + 2 * length)
        User::Leave(KErrNotFound);
    TResourceReader reader;
    reader.SetBuffer(data);
    HBufC* label = reader.ReadTPtrC().AllocL();
    CleanupStack::PopAndDestroy(data);
    return label;
}

} // namespace

HBufC* EditCommandLabelL(EditCommand aCommand)
{
    RFs fs;
    User::LeaveIfError(fs.Connect());
    CleanupClosePushL(fs);
    HBufC* label = nullptr;
    switch (aCommand) {
    case EditCommand::Cut:
        label = MenuTextL(fs, KEditTextMenu, KCommandCut);
        break;
    case EditCommand::Copy:
        label = MenuTextL(fs, KEditTextMenu, KCommandCopy);
        break;
    case EditCommand::Paste:
        label = MenuTextL(fs, KEditTextMenu, KCommandPaste);
        break;
    case EditCommand::SelectAll:
        TRAPD(error, label = SelectAllTextL(fs));
        if (error)
            label = MenuTextL(fs, KMarkableListMenu, KCommandMarkAll);
        break;
    }
    CleanupStack::PopAndDestroy(&fs);
    return label;
}
