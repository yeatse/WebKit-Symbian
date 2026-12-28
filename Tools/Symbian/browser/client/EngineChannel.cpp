#include "EngineChannel.h"

using namespace EngineProtocol;

CEngineTexts::~CEngineTexts()
{
    for (TInt i = 0; i < iTexts.Count(); ++i)
        User::Free(iTexts[i]);
    iTexts.Close();
}

TInt CEngineTexts::Add(const TUint16* aText, TInt aLength, TBool aLast)
{
    if (!iOpen) {
        HBufC* text = HBufC::New(aLast ? aLength : 1024);
        if (!text)
            return KErrNoMemory;
        if (iTexts.Append(text) != KErrNone) {
            User::Free(text);
            return KErrNoMemory;
        }
    }
    HBufC*& last = iTexts[iTexts.Count() - 1];
    iOpen = !aLast;
    if (last->Length() + aLength > last->Des().MaxLength()) {
        HBufC* larger = last->ReAlloc((last->Length() + aLength) * 2);
        if (!larger)
            return KErrNoMemory;
        last = larger;
    }
    last->Des().Append(aText, aLength);
    return KErrNone;
}

class CEngineChannel::CReceiver : public CActive {
public:
    ENGINE_CHANNEL_DELETE
    CReceiver(CEngineChannel& aChannel)
        : CActive(EPriorityStandard)
        , iChannel(aChannel)
    {
        CActiveScheduler::Add(this);
    }
    ~CReceiver() { Cancel(); }
    void Start()
    {
        iChannel.iIncoming.NotifyDataAvailable(iStatus);
        SetActive();
    }

private:
    void RunL()
    {
        if (iStatus.Int() != KErrNone)
            return;
        iChannel.Receive();
        Start();
    }
    void DoCancel() { iChannel.iIncoming.CancelDataAvailable(); }
    CEngineChannel& iChannel;
};

class CEngineChannel::CSender : public CActive {
public:
    ENGINE_CHANNEL_DELETE
    CSender(CEngineChannel& aChannel)
        : CActive(EPriorityHigh)
        , iChannel(aChannel)
    {
        CActiveScheduler::Add(this);
    }
    ~CSender() { Cancel(); }
    void Start()
    {
        if (IsActive())
            return;
        iChannel.iOutgoing.NotifySpaceAvailable(iStatus);
        SetActive();
    }

private:
    void RunL() { iChannel.Flush(); }
    void DoCancel() { iChannel.iOutgoing.CancelSpaceAvailable(); }
    CEngineChannel& iChannel;
};

class CEngineChannel::CDispatcher : public CActive {
public:
    ENGINE_CHANNEL_DELETE
    CDispatcher(CEngineChannel& aChannel)
        : CActive(EPriorityStandard)
        , iChannel(aChannel)
    {
        CActiveScheduler::Add(this);
    }
    ~CDispatcher() { Cancel(); }
    void Start()
    {
        if (IsActive())
            return;
        TRequestStatus* status = &iStatus;
        SetActive();
        User::RequestComplete(status, KErrNone);
    }

private:
    // One message a turn: handling it can run a nested loop, or delete this.
    void RunL() { iChannel.Dispatch(); }
    void DoCancel() { }
    CEngineChannel& iChannel;
};

CEngineChannel::CEngineChannel(MEngineChannelObserver& aObserver)
    : iObserver(aObserver)
{
}

void CEngineChannel::ConstructL()
{
    iReceiver = new (ELeave) CReceiver(*this);
    iSender = new (ELeave) CSender(*this);
    iDispatcher = new (ELeave) CDispatcher(*this);
}

CEngineChannel::~CEngineChannel()
{
    Stop();
    delete iReceiver;
    delete iSender;
    delete iDispatcher;
    delete iTexts;
    while (iFirst) {
        TItem* item = iFirst;
        iFirst = item->iNext;
        delete item->iTexts;
        User::Free(item);
    }
    while (iFirstPending) {
        TItem* item = iFirstPending;
        iFirstPending = item->iNext;
        User::Free(item);
    }
    iOutgoing.Close();
    iIncoming.Close();
}

void CEngineChannel::StartReceiving()
{
    iReceiver->Start();
}

void CEngineChannel::Stop()
{
    iStopped = ETrue;
    if (iReceiver)
        iReceiver->Cancel();
    if (iSender)
        iSender->Cancel();
    if (iDispatcher)
        iDispatcher->Cancel();
}

void CEngineChannel::Resume()
{
    if (!iStopped && iFirst)
        iDispatcher->Start();
}

void CEngineChannel::Send(TInt aType, TInt aView, TInt a0, TInt a1, TInt a2, TInt a3,
    TInt a4, TInt a5, TInt a6, TInt a7)
{
    TMessage message;
    Mem::FillZ(&message, sizeof(message));
    message.iType = aType;
    message.iView = aView;
    message.iArgs[0] = a0;
    message.iArgs[1] = a1;
    message.iArgs[2] = a2;
    message.iArgs[3] = a3;
    message.iArgs[4] = a4;
    message.iArgs[5] = a5;
    message.iArgs[6] = a6;
    message.iArgs[7] = a7;
    Post(message);
    iObserver.MessageSent(message);
}

void CEngineChannel::SendText(TInt aView, const TDesC& aText)
{
    TMessage message;
    Mem::FillZ(&message, sizeof(message));
    message.iType = EText;
    message.iView = aView;
    const TInt capacity = sizeof(message.iText) / sizeof(message.iText[0]);
    TInt sent = 0;
    do {
        TInt count = Min(capacity, aText.Length() - sent);
        Mem::Copy(message.iText, aText.Ptr() + sent, count * 2);
        message.iLength = count;
        sent += count;
        message.iArgs[0] = sent == aText.Length();
        Post(message);
    } while (sent < aText.Length());
}

void CEngineChannel::Post(const TMessage& aMessage)
{
    if (iStopped)
        return;
    if (!iFirstPending && iOutgoing.Send(&aMessage, sizeof(aMessage)) == KErrNone)
        return;
    TItem* item = static_cast<TItem*>(User::Alloc(sizeof(TItem)));
    if (!item)
        return;
    item->iNext = NULL;
    item->iTexts = NULL;
    item->iMessage = aMessage;
    if (iFirstPending)
        iLastPending->iNext = item;
    else
        iFirstPending = item;
    iLastPending = item;
    iSender->Start();
}

void CEngineChannel::Flush()
{
    while (iFirstPending) {
        if (iOutgoing.Send(&iFirstPending->iMessage, sizeof(TMessage)) != KErrNone) {
            iSender->Start();
            return;
        }
        TItem* item = iFirstPending;
        iFirstPending = item->iNext;
        User::Free(item);
    }
}

void CEngineChannel::Receive()
{
    TItem** end = &iFirst;
    while (*end)
        end = &(*end)->iNext;
    TMessage message;
    while (iIncoming.Receive(&message, sizeof(message)) == KErrNone) {
        if (message.iType == EText) {
            if (!iTexts)
                iTexts = new CEngineTexts;
            if (iTexts)
                iTexts->Add(message.iText, message.iLength, message.iArgs[0]);
            continue;
        }
        TItem* item = static_cast<TItem*>(User::Alloc(sizeof(TItem)));
        if (!item)
            break;
        item->iNext = NULL;
        item->iTexts = iTexts;
        item->iMessage = message;
        iTexts = NULL;
        *end = item;
        end = &item->iNext;
    }
    if (iFirst)
        iDispatcher->Start();
}

TBool CEngineChannel::Dispatch()
{
    TItem** link = &iFirst;
    while (*link && !iObserver.CanHandleMessage((*link)->iMessage))
        link = &(*link)->iNext;
    TItem* item = *link;
    if (!item)
        return EFalse;
    *link = item->iNext;
    if (iFirst)
        iDispatcher->Start();
    CEngineTexts* texts = item->iTexts;
    if (!texts)
        texts = new CEngineTexts;
    TMessage message = item->iMessage;
    User::Free(item);
    if (texts)
        TRAP_IGNORE(iObserver.HandleMessageL(message, *texts));
    delete texts;
    return ETrue;
}
