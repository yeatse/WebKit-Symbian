// A browser's side of the engine: starts it, watches it and hands its events
// to the controls that show pages.
#ifndef ENGINE_CLIENT_H
#define ENGINE_CLIENT_H

#include "EngineChannel.h"

#include <w32std.h>

class MEngineView
    {
public:
    virtual void HandleEngineEventL(const EngineProtocol::TMessage& aMessage, const CEngineTexts& aTexts) = 0;
    // The engine process died; a new one has started, without any view.
    virtual void EngineRestarted() = 0;
    // It keeps dying: nothing will answer any more.
    virtual void EngineFailed() = 0;
    };

// Takes the engine's events that are not of one view.
class MEngineEventFilter
    {
public:
    // False if the event is of the view. aBuffer is the one after the state.
    virtual TBool HandleEngineEventL(CEngineChannel& aChannel, const EngineProtocol::TMessage& aMessage,
        const CEngineTexts& aTexts, const TUint8* aBuffer) = 0;
    virtual void EngineDied() = 0;
    };

class CVolumeKeys;

class CEngineClient : public CBase, public MEngineChannelObserver
    {
public:
    ENGINE_CHANNEL_DELETE
    // Starts the engine for the first user.
    static CEngineClient* OpenL();
    void Close();

    TInt AddViewL(MEngineView& aView);
    void RemoveView(TInt aIdentifier);
    TBool HasView(TInt aIdentifier) const;

    CEngineChannel& Channel() { return *iChannel; }
    void SetFilter(MEngineEventFilter* aFilter) { iFilter = aFilter; }
    const EngineProtocol::TState& State() const { return *iState; }
    // KMaximumPointers of them, or NULL.
    EngineProtocol::TDrag* Drags() const;
    void AddTouch(const EngineProtocol::TTouch& aTouch);
    // A group for the pages' windows, behind the program's own.
    RWindowGroup& PageGroupL();
    // In front of them while the page has the whole screen.
    void PlacePageGroup(TBool aInFront = EFalse);
    TInt Volume() const { return iState ? iState->iVolume : 0; }
    // Waits until the engine has carried out what was sent, in microseconds,
    // and returns whether it has.
    TBool Sync(TInt aTimeout = 400000);
    // Copies the state, retrying while the engine writes it.
    void ReadState(EngineProtocol::TState& aState) const;

private:
    class CWatcher;
    struct TView
        {
        TInt iIdentifier;
        MEngineView* iView;
        };

    CEngineClient();
    ~CEngineClient();
    void StartL();
    void Shutdown();
    void EngineDied();

    // MEngineChannelObserver
    void HandleMessageL(const EngineProtocol::TMessage& aMessage, const CEngineTexts& aTexts);
    TBool CanHandleMessage(const EngineProtocol::TMessage& aMessage) const;
    void MessageSent(const EngineProtocol::TMessage& aMessage);

    MEngineEventFilter* iFilter;
    CVolumeKeys* iVolumeKeys;
    CEngineChannel* iChannel;
    RChunk iStateChunk;
    EngineProtocol::TState* iState;
    RSemaphore iSync;
    RSemaphore iTouch;
    RProcess iProcess;
    CWatcher* iWatcher;
    RArray<TView> iViews;
    RWindowGroup iPageGroup;
    TInt iLastView;
    TInt iSyncSequence;
    TInt iUsers;
    TInt iRestarts;
    TUint iLastStart;
    TBool iReady;
    };

#endif
