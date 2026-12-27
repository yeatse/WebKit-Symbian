// The browser process's side of the engine: starts it, watches it and hands
// its events to the browser controls.
#ifndef BROWSERNG_ENGINE_CLIENT_H
#define BROWSERNG_ENGINE_CLIENT_H

#include "EngineChannel.h"
#include "EngineDownloads.h"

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

class CEngineClient : public CBase, public MEngineChannelObserver
    {
public:
    // Starts the engine for the first view.
    static CEngineClient* OpenL();
    void Close();

    TInt AddViewL(MEngineView& aView);
    void RemoveView(TInt aIdentifier);
    TBool HasView(TInt aIdentifier) const;

    CEngineChannel& Channel() { return *iChannel; }
    CEngineDownloads& Downloads() { return iDownloads; }
    const EngineProtocol::TState& State() const { return *iState; }
    // KMaximumPointers of them, or NULL.
    EngineProtocol::TDrag* Drags() const;
    void AddTouch(const EngineProtocol::TTouch& aTouch);
    // The group of the pages' windows, behind the browser's own.
    RWindowGroup& PageGroup() { return iPageGroup; }
    void PlacePageGroup();
    // Waits, not for long, until the engine has carried out what was sent.
    void Sync();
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
    void ConstructL();
    void StartL();
    void Shutdown();
    void EngineDied();

    // MEngineChannelObserver
    void HandleMessageL(const EngineProtocol::TMessage& aMessage, const CEngineTexts& aTexts);
    TBool CanHandleMessage(const EngineProtocol::TMessage& aMessage) const;

    CEngineDownloads iDownloads;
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
