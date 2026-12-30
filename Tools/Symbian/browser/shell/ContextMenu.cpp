#include "ContextMenu.h"

// aknstyluspopupmenu.h (eikcoctl.dll) is missing from the public SDK.
class CAknStylusPopUpMenu : public CBase, public MCoeControlObserver {
public:
    ENGINE_CHANNEL_DELETE
    IMPORT_C static CAknStylusPopUpMenu* NewL(MEikMenuObserver* aObserver, const TPoint& aPoint);
    ~CAknStylusPopUpMenu();
    IMPORT_C void AddMenuItemL(const TDesC& aItem, const TInt aCommandId);
    IMPORT_C void ShowMenu();
    IMPORT_C void HandleControlEventL(CCoeControl* aControl, TCoeEvent aEventType) override;
};

using namespace EngineProtocol;

void CContextMenu::ShowL(const TPoint& aPosition, TInt aMenu, TInt aCommands, const CEngineTexts& aTexts)
{
    Hide();
    iMenu = CAknStylusPopUpMenu::NewL(this, aPosition);
    if (aMenu == ELinkMenu) {
        TInt text = 2;
        if (aTexts.At(1).Length()) {
            iMenu->AddMenuItemL(aTexts.At(text++), MContextMenuObserver::EViewImage);
            iMenu->AddMenuItemL(aTexts.At(text++), MContextMenuObserver::ESaveImage);
        }
        if (aTexts.At(0).Length())
            iMenu->AddMenuItemL(aTexts.At(text), MContextMenuObserver::ECopyLink);
    } else if (aMenu == EPageMenu) {
        iMenu->AddMenuItemL(aTexts.At(0), MContextMenuObserver::EAddBookmark);
        iMenu->AddMenuItemL(aTexts.At(1), MContextMenuObserver::ESelectText);
    } else {
        for (TInt command = 0, text = 0; aCommands >> command; ++command) {
            if (aCommands & 1 << command)
                iMenu->AddMenuItemL(aTexts.At(text++), MContextMenuObserver::EFieldCommand + command);
        }
    }
    iMenu->ShowMenu();
}

void CContextMenu::Hide()
{
    delete iMenu;
    iMenu = nullptr;
}

// KErrCancel if it was closed.
void CContextMenu::ProcessCommandL(TInt aCommand)
{
    if (aCommand >= 0)
        iObserver.ContextMenuCommandL(aCommand);
}
