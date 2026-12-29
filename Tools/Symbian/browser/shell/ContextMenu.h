// The phone's own popup menu for a link or a field.
#pragma once

#include "client/EngineChannel.h"

#include <coecntrl.h>
#include <eikmobs.h>

class CAknStylusPopUpMenu;

class CContextMenu final : public CBase, private MEikMenuObserver {
public:
    ENGINE_CHANNEL_DELETE
    CContextMenu(CEngineChannel& aChannel, TInt aView)
        : iChannel(aChannel)
        , iView(aView)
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

    CEngineChannel& iChannel;
    TInt iView;
    TInt iCommand { 0 }; // of the engine
    // Stays after it closed, as it reports that from its own code.
    CAknStylusPopUpMenu* iMenu { nullptr };
};
