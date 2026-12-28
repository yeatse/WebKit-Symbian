// One end of the channel of EngineProtocol.h: queues what the other end is
// too busy to take, and puts split texts together. Shared by both sides.
#ifndef ENGINE_CHANNEL_H
#define ENGINE_CHANNEL_H

#include "EngineProtocol.h"
#include <e32base.h>
#include <w32std.h>

#ifdef __clang__
// e32msgqueue.h, which the WebKit toolchain's SDK leaves out.
class RMsgQueueBase : public RHandleBase {
public:
    IMPORT_C TInt CreateLocal(TInt aSlots, TInt aMsgLength, TOwnerType aOwner = EOwnerProcess);
    IMPORT_C TInt CreateGlobal(const TDesC& aName, TInt aSlots, TInt aMsgLength, TOwnerType aOwner = EOwnerProcess);
    IMPORT_C TInt Open(TInt aArgumentIndex, TOwnerType aOwner = EOwnerProcess);
    IMPORT_C TInt Send(const TAny* aPtr, TInt aLength);
    IMPORT_C TInt Receive(TAny* aPtr, TInt aLength);
    IMPORT_C void NotifySpaceAvailable(TRequestStatus& aStatus);
    IMPORT_C void CancelSpaceAvailable();
    IMPORT_C void NotifyDataAvailable(TRequestStatus& aStatus);
    IMPORT_C void CancelDataAvailable();
};
#define ENGINE_CHANNEL_DELETE \
    static void operator delete(TAny* aPointer) noexcept { User::Free(aPointer); } \
    static void operator delete(TAny* aPointer, TLeave) noexcept { User::Free(aPointer); }
#else
#include <e32msgqueue.h>
#define ENGINE_CHANNEL_DELETE
#endif

class CEngineTexts : public CBase {
public:
    ENGINE_CHANNEL_DELETE
    ~CEngineTexts();
    TInt Count() const { return iTexts.Count(); }
    TPtrC At(TInt aIndex) const { return aIndex < iTexts.Count() ? TPtrC(*iTexts[aIndex]) : TPtrC(); }
    // Adds to the last text, or starts one after a text that has ended.
    TInt Add(const TUint16* aText, TInt aLength, TBool aLast);

private:
    RPointerArray<HBufC> iTexts;
    TBool iOpen;
};

class MEngineChannelObserver {
public:
    // Takes one message off the channel's list. aTexts stay the channel's.
    virtual void HandleMessageL(const EngineProtocol::TMessage& aMessage, const CEngineTexts& aTexts) = 0;
    // Whether the message can be handled now, during a nested scheduler loop.
    virtual TBool CanHandleMessage(const EngineProtocol::TMessage& aMessage) const = 0;
    virtual void MessageSent(const EngineProtocol::TMessage&) { }
};

class CEngineChannel : public CBase {
public:
    ENGINE_CHANNEL_DELETE
    CEngineChannel(MEngineChannelObserver& aObserver);
    void ConstructL();
    ~CEngineChannel();

    RMsgQueueBase& Outgoing() { return iOutgoing; }
    RMsgQueueBase& Incoming() { return iIncoming; }
    void StartReceiving();
    void Stop();

    void Send(TInt aType, TInt aView, TInt a0 = 0, TInt a1 = 0, TInt a2 = 0, TInt a3 = 0,
        TInt a4 = 0, TInt a5 = 0, TInt a6 = 0, TInt a7 = 0);
    void SendText(TInt aView, const TDesC& aText);
    // Reading again those left behind while they could not be handled.
    void Resume();

private:
    class CReceiver;
    class CSender;
    class CDispatcher;
    struct TItem {
        TItem* iNext;
        CEngineTexts* iTexts;
        EngineProtocol::TMessage iMessage;
    };

    void Post(const EngineProtocol::TMessage& aMessage);
    void Receive();
    void Flush();
    TBool Dispatch();

    MEngineChannelObserver& iObserver;
    RMsgQueueBase iOutgoing;
    RMsgQueueBase iIncoming;
    CReceiver* iReceiver;
    CSender* iSender;
    CDispatcher* iDispatcher;
    CEngineTexts* iTexts;
    TItem* iFirst;
    TItem* iFirstPending;
    TItem* iLastPending;
    TBool iStopped;
};

#endif
