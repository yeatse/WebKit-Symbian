// The phone's own popup menu for a link, an image, a field or the page.
#pragma once

#include "client/EngineChannel.h"

#include <coecntrl.h>
#include <eikmobs.h>

class CAknStylusPopUpMenu;

class MContextMenuObserver {
public:
    enum { EViewImage, ESaveImage, ECopyLink, EAddBookmark, ESelectText, EFieldCommand }; // and an EditCommand
    virtual void ContextMenuCommandL(TInt aCommand) = 0;
};

class CContextMenu final : public CBase, private MEikMenuObserver {
public:
    ENGINE_CHANNEL_DELETE
    explicit CContextMenu(MContextMenuObserver& aObserver)
        : iObserver(aObserver)
    {
    }
    ~CContextMenu() { Hide(); }

    // On the screen.
    void ShowL(const TPoint& aPosition, TInt aMenu, TInt aCommands, const CEngineTexts& aTexts);
    void Hide();

private:
    // MEikMenuObserver
    void ProcessCommandL(TInt aCommand) override;
    void SetEmphasis(CCoeControl*, TBool) override { }

    MContextMenuObserver& iObserver;
    // Stays after it closed, as it reports that from its own code.
    CAknStylusPopUpMenu* iMenu { nullptr };
};
