// The volume keys set the volume of the engine's media, which a bar over the
// page shows for a moment.
#ifndef VOLUME_KEYS_H
#define VOLUME_KEYS_H

#include "EngineChannel.h"

#include <remconcoreapitargetobserver.h>

class CEngineClient;
class CRemConCoreApiTarget;
class CRemConInterfaceSelector;
class CVolumeBar;

class CVolumeKeys : public CBase, public MRemConCoreApiTargetObserver
    {
public:
    ENGINE_CHANNEL_DELETE
    // Without the remote control server the keys do nothing.
    static CVolumeKeys* NewL(CEngineClient& aClient);
    ~CVolumeKeys();

private:
    CVolumeKeys(CEngineClient& aClient) : iClient(aClient) { }
    void ConstructL();
    void OpenTargetL();

    // MRemConCoreApiTargetObserver
    void MrccatoCommand(TRemConCoreApiOperationId aOperation, TRemConCoreApiButtonAction aAction);

    // False at either end.
    TBool Step(TInt aDelta);
    static TInt Repeat(TAny* aSelf);

    CEngineClient& iClient;
    CRemConInterfaceSelector* iSelector;
    CRemConCoreApiTarget* iTarget; // iSelector's
    CVolumeBar* iBar;
    // While a key is held, the level keeps going the same way.
    CPeriodic* iRepeat;
    TInt iRepeatDelta;
    };

#endif
