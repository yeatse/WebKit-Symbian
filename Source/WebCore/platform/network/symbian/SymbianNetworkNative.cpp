/*
 * Copyright (C) 2026 The symbian-webkit authors.
 * SPDX-License-Identifier: BSD-2-Clause
 */

// Compile this native boundary separately, with Symbian native leaves enabled.
#include "SymbianNetworkNative.h"

#include <algorithm>
#include <atomic>
#include <initializer_list>

#include <e32base.h>
#include <es_sock.h>
#include <http.h>
#include <featdiscovery.h>
#include <http/mhttpfilter.h>
#include <httperr.h>
#include <in_sock.h>
#include <ssl_internal.h>
#include <sslerr.h>
#include <stringpool.h>
#include <uri8.h>

// The SDK declares neither this class nor its exports; the phone's DLL has both.
class CSecureSocket;
constexpr TInt KDialogModeUnattended = 1; // TDialogMode of securesocketinterface.h

namespace WebCore::SymbianNetwork {
namespace {

constexpr TInt KBodyBufferSize = 16 * 1024;
constexpr TInt KStreamBufferSize = 8 * 1024;
// A TLS 1.3 connection holds 4 of the 32 key slots that mbedtls.dll has for the process.
// WebSocket connections need some of them too.
constexpr TInt KMaxTransportHandlers = 6;
constexpr TInt KReceiveBufferSize = 32 * 1024;
constexpr TInt KSecureDialogModesFeature = 0x153;
constexpr TInt KTimeoutCheckInterval = 5 * 1000 * 1000;
// Ahead of the filter that completes the headers, which runs at +20.
constexpr TInt KHeaderFilterPosition = MHTTPFilter::EProtocolHandler + 5;

// CBase's new takes User's heap; free it there, not with the C++ runtime.
#define NATIVE_DELETE \
    static void operator delete(TAny* pointer) noexcept { User::Free(pointer); } \
    static void operator delete(TAny* pointer, TLeave) noexcept { User::Free(pointer); }

// The exports of securesocket.dll by their ordinals in the frozen ABI.
struct SecureSocketLibrary {
    using NewL = CSecureSocket* (*)(RSocket&, const TDesC&);
    using Plain = void (*)(CSecureSocket*);
    using Handshake = void (*)(CSecureSocket*, TRequestStatus&);
    using Send = void (*)(CSecureSocket*, const TDesC8&, TRequestStatus&);
    using Receive = void (*)(CSecureSocket*, TDes8&, TRequestStatus&, TSockXfrLength&);
    using SetOption = TInt (*)(CSecureSocket*, TUint, TUint, const TDesC8&);

    TInt load()
    {
        if (loaded)
            return KErrNone;
        TInt error = library.Load(_L("securesocket.dll"));
        if (error)
            return error;
        cancelReceive = reinterpret_cast<Plain>(library.Lookup(1));
        cancelSend = reinterpret_cast<Plain>(library.Lookup(2));
        receive = reinterpret_cast<Receive>(library.Lookup(7));
        cancelHandshake = reinterpret_cast<Plain>(library.Lookup(12));
        handshake = reinterpret_cast<Handshake>(library.Lookup(17));
        newL = reinterpret_cast<NewL>(library.Lookup(21));
        send = reinterpret_cast<Send>(library.Lookup(23));
        close = reinterpret_cast<Plain>(library.Lookup(25));
        setOption = reinterpret_cast<SetOption>(library.Lookup(28));
        if (!cancelReceive || !cancelSend || !receive || !cancelHandshake || !handshake || !newL || !send || !close || !setOption) {
            library.Close();
            return KErrNotSupported;
        }
        loaded = true;
        return KErrNone;
    }

    RLibrary library;
    bool loaded { false };
    Plain cancelReceive { nullptr };
    Plain cancelSend { nullptr };
    Receive receive { nullptr };
    Plain cancelHandshake { nullptr };
    Handshake handshake { nullptr };
    NewL newL { nullptr };
    Send send { nullptr };
    Plain close { nullptr };
    SetOption setOption { nullptr };
};

class Scheduler final : public CActiveScheduler {
public:
    NATIVE_DELETE

private:
    // A stray leave must not take the engine down with it.
    void Error(TInt) const override { }
};

class Worker;

RThread s_thread;
std::atomic<bool> s_workPending { false };
std::atomic<Worker*> s_armedWorker { nullptr };

class Worker final : public CActive {
public:
    NATIVE_DELETE
    Worker(void (*work)(void*), void* context)
        : CActive(EPriorityStandard)
        , m_work(work)
        , m_context(context)
    {
        CActiveScheduler::Add(this);
    }
    ~Worker() override { Cancel(); }

    void arm()
    {
        iStatus = KRequestPending;
        SetActive();
        s_armedWorker.store(this);
        if (s_workPending.load())
            trigger();
    }

    static void trigger()
    {
        if (Worker* worker = s_armedWorker.exchange(nullptr)) {
            TRequestStatus* status = &worker->iStatus;
            s_thread.RequestComplete(status, KErrNone);
        }
    }

private:
    void RunL() override;
    void DoCancel() override
    {
        if (s_armedWorker.exchange(nullptr)) {
            TRequestStatus* status = &iStatus;
            User::RequestComplete(status, KErrCancel);
        }
    }

    void (*m_work)(void*);
    void* m_context;
};

} // namespace

class Transaction final : public CBase, public MHTTPTransactionCallback, public MHTTPDataSupplier {
public:
    NATIVE_DELETE
    Transaction(TransactionClient& client, const Request& request)
        : m_client(&client)
        , m_bodySize(request.hasBody ? request.bodySize : 0)
        , m_timeout(request.timeoutSeconds > 0 ? static_cast<TUint32>(request.timeoutSeconds) * 1000 : 0)
        , m_lastActivity(User::NTickCount())
        , m_resendsLeft(request.hasBody ? 1 : 2)
    {
    }
    ~Transaction() override
    {
        m_client = nullptr;
        if (m_isOpen)
            m_transaction.Close();
        User::Free(m_bodyBuffer);
        m_link.Deque();
    }

    void startL(const Request&);
    void resume();
    void didReceiveHeadersL(RHTTPTransaction);
    void checkTimeout(TUint32 now);
    void checkDeferredError();
    bool mayResend();
    void didLoseConnection() { finish(KErrDisconnected); }
    bool isFinished() const { return !m_client; }
    TInt identifier() const { return m_transaction.Id(); }

    TDblQueLink m_link;

private:
    // MHTTPTransactionCallback
    void MHFRunL(RHTTPTransaction, const THTTPEvent&) override;
    TInt MHFRunError(TInt error, RHTTPTransaction, const THTTPEvent&) override
    {
        finish(error);
        return KErrNone;
    }

    // MHTTPDataSupplier
    TBool GetNextDataPart(TPtrC8&) override;
    void ReleaseData() override;
    TInt OverallDataSize() override { return static_cast<TInt>(m_bodySize); }
    TInt Reset() override;

    void deliverData();
    void finish(TInt error);
    void setPropertyL(TInt name, TInt value);

    RHTTPTransaction m_transaction;
    TransactionClient* m_client;
    int64_t m_bodySize;
    int64_t m_bodyRead { 0 };
    TUint8* m_bodyBuffer { nullptr };
    TInt m_bodyPartLength { -1 };
    TUint32 m_timeout;
    TUint32 m_lastActivity;
    TInt m_deferredError { KErrNone };
    bool m_isOpen { false };
    int m_resendsLeft;
    bool m_didReceiveHeaders { false };
    bool m_isHeld { false };
    bool m_isComplete { false };
};

class StreamOperation final : public CActive {
public:
    NATIVE_DELETE
    using Handler = void (Stream::*)(TInt);

    StreamOperation(Stream& stream, Handler run, void (Stream::*cancel)())
        : CActive(EPriorityStandard)
        , m_stream(stream)
        , m_run(run)
        , m_cancel(cancel)
    {
        CActiveScheduler::Add(this);
    }
    ~StreamOperation() override { Cancel(); }

    TRequestStatus& status() { return iStatus; }
    void start() { SetActive(); }

private:
    void RunL() override { (m_stream.*m_run)(iStatus.Int()); }
    void DoCancel() override { (m_stream.*m_cancel)(); }

    Stream& m_stream;
    Handler m_run;
    void (Stream::*m_cancel)();
};

class Stream final : public CBase {
public:
    NATIVE_DELETE
    explicit Stream(StreamClient& client)
        : m_client(&client)
        , m_receiveBuffer(nullptr, 0)
        , m_sendData(nullptr, 0)
    {
    }
    ~Stream() override;

    void openL(const TDesC8& host, TUint16 port, bool secure);
    void send(const TUint8*, TInt);
    bool isFinished() const { return !m_client; }

    TDblQueLink m_link;

private:
    enum class State { Resolving, Connecting, Handshaking, Open };

    void didConnectStep(TInt);
    void cancelConnectStep();
    void didReceive(TInt);
    void cancelReceive();
    void didSend(TInt);
    void cancelSend();

    void connect();
    void handshakeL();
    void didOpen();
    void receive();
    void finish(TInt error);

    StreamClient* m_client;
    State m_state { State::Resolving };
    HBufC8* m_host { nullptr };
    TUint16 m_port { 0 };
    bool m_isSecure { false };
    bool m_resolverIsOpen { false };
    bool m_socketIsOpen { false };
    RHostResolver m_resolver;
    TNameEntry m_name;
    TInetAddr m_address;
    TInt m_connectError { KErrNone };
    RSocket m_socket;
    CSecureSocket* m_secureSocket { nullptr };
    StreamOperation* m_connecting { nullptr };
    StreamOperation* m_receiving { nullptr };
    StreamOperation* m_sending { nullptr };
    TUint8* m_receiveStorage { nullptr };
    TPtr8 m_receiveBuffer;
    TSockXfrLength m_receiveLength;
    TPtrC8 m_sendData;
};

namespace {

// Everything the network thread owns.
class Network final : public CBase, public MHTTPFilter {
public:
    NATIVE_DELETE
    Network()
        : m_transactions(_FOFF(Transaction, m_link))
        , m_streams(_FOFF(Stream, m_link))
    {
    }

    void openSessionL();
    void openConnectionL();
    void closeIdleSession();
    void sweep();
    void startTimeoutsL();

    RHTTPSession session() const { return m_session; }
    RStringF string(TInt name) const { return m_session.StringPool().StringF(name, RHTTPSession::GetTable()); }

    TDblQue<Transaction> m_transactions;
    TDblQue<Stream> m_streams;
    RSocketServ m_socketServer;
    RConnection m_connection;
    SecureSocketLibrary m_secureSocket;
    TName m_connectionName;
    bool m_connectionNameChanged { false };
    bool m_connectionIsOpen { false };

private:
    // MHTTPFilterBase; reads the headers before the framework edits them.
    void MHFRunL(RHTTPTransaction, const THTTPEvent&) override;
    TInt MHFRunError(TInt, RHTTPTransaction, const THTTPEvent&) override { return KErrNone; }

    void configureSessionL();
    static TInt checkTimeouts(TAny*);

    RHTTPSession m_session;
    CPeriodic* m_timer { nullptr };
    bool m_serverIsOpen { false };
    bool m_sessionIsOpen { false };
};

Network* s_network { nullptr };

void Worker::RunL()
{
    s_workPending.store(false);
    arm();
    s_network->sweep();
    m_work(m_context);
    s_network->sweep();
}

void Network::openConnectionL()
{
    if (!m_serverIsOpen) {
        User::LeaveIfError(m_socketServer.Connect());
        m_serverIsOpen = true;
    }
    closeIdleSession();
    if (m_connectionIsOpen || !m_connectionName.Length())
        return;
    User::LeaveIfError(m_connection.Open(m_socketServer, m_connectionName));
    m_connectionIsOpen = true;
}

// A new connection takes effect once nothing uses the old one.
void Network::closeIdleSession()
{
    if (!m_connectionNameChanged || !m_transactions.IsEmpty() || !m_streams.IsEmpty())
        return;
    m_connectionNameChanged = false;
    if (m_sessionIsOpen) {
        m_session.Close();
        m_sessionIsOpen = false;
    }
    if (m_connectionIsOpen) {
        m_connection.Close();
        m_connectionIsOpen = false;
    }
}

void Network::openSessionL()
{
    openConnectionL();
    if (m_sessionIsOpen)
        return;
    m_session.OpenL(_L8("HTTP/TCP"));
    TRAPD(error, configureSessionL());
    if (error) {
        m_session.Close();
        User::Leave(error);
    }
    m_sessionIsOpen = true;
}

void Network::configureSessionL()
{
    RStringPool pool = m_session.StringPool();
    RHTTPFilterCollection filters = m_session.FilterCollection();

    // WebCore follows redirects and decodes contents itself.
    filters.RemoveFilter(string(HTTP::ERedirect));
    for (const char* name : { "Deflate", "UAProfFilter" }) {
        RStringF filter = pool.OpenFStringL(TPtrC8(reinterpret_cast<const TUint8*>(name)));
        filters.RemoveFilter(filter);
        filter.Close();
    }
    RStringF filterName = pool.OpenFStringL(_L8("WebCoreHeaders"));
    CleanupClosePushL(filterName);
    filters.AddFilterL(*this, THTTPEvent::EGotResponseHeaders, KHeaderFilterPosition, filterName);
    filters.AddFilterL(*this, KErrHttpNonPipeliningError, KHeaderFilterPosition, filterName);
    CleanupStack::PopAndDestroy(&filterName);

    RHTTPConnectionInfo info = m_session.ConnectionInfo();
    info.SetPropertyL(string(HTTP::EMaxNumTransportHandlers), THTTPHdrVal(KMaxTransportHandlers));
    info.SetPropertyL(string(HTTP::ERecvBufferSize), THTTPHdrVal(KReceiveBufferSize));
    info.SetPropertyL(string(HTTP::ESocketShutdownMode), THTTPHdrVal(string(HTTP::ESocketShutdownImmediate)));
    // A certificate that does not verify must fail the load, without a dialog. The
    // phone's transport misreads "no prompt" unless this feature is on, and then
    // takes the default for it.
    TInt dialog = CFeatureDiscovery::IsFeatureSupportedL(TUid::Uid(KSecureDialogModesFeature)) ? HTTP::EDialogNoPrompt : HTTP::EDialogPrompt;
    info.SetPropertyL(string(HTTP::ESecureDialog), THTTPHdrVal(string(dialog)));
    if (m_connectionIsOpen) {
        info.SetPropertyL(string(HTTP::EHttpSocketServ), THTTPHdrVal(m_socketServer.Handle()));
        info.SetPropertyL(string(HTTP::EHttpSocketConnection), THTTPHdrVal(reinterpret_cast<TInt>(&m_connection)));
    }
}

void Network::MHFRunL(RHTTPTransaction transaction, const THTTPEvent& event)
{
    TDblQueIter<Transaction> iterator(m_transactions);
    while (Transaction* candidate = iterator++) {
        if (!candidate->isFinished() && candidate->identifier() == transaction.Id()) {
            if (event.iStatus == THTTPEvent::EGotResponseHeaders)
                candidate->didReceiveHeadersL(transaction);
            else if (!candidate->mayResend()) {
                // The next filter would send the request again. This drops the event.
                transaction.Cancel();
                candidate->didLoseConnection();
            }
            return;
        }
    }
}

void Network::sweep()
{
    TDblQueIter<Transaction> transactions(m_transactions);
    while (Transaction* transaction = transactions++) {
        transaction->checkDeferredError();
        if (transaction->isFinished())
            delete transaction;
    }
    TDblQueIter<Stream> streams(m_streams);
    while (Stream* stream = streams++) {
        if (stream->isFinished())
            delete stream;
    }
}

void Network::startTimeoutsL()
{
    if (!m_timer)
        m_timer = CPeriodic::NewL(CActive::EPriorityStandard);
    if (!m_timer->IsActive())
        m_timer->Start(KTimeoutCheckInterval, KTimeoutCheckInterval, TCallBack(checkTimeouts, this));
}

TInt Network::checkTimeouts(TAny* pointer)
{
    auto& network = *static_cast<Network*>(pointer);
    TUint32 now = User::NTickCount();
    TDblQueIter<Transaction> iterator(network.m_transactions);
    while (Transaction* transaction = iterator++)
        transaction->checkTimeout(now);
    network.sweep();
    // An idle browser should let the phone sleep.
    if (network.m_transactions.IsEmpty())
        network.m_timer->Cancel();
    return KErrNone;
}

// The framework joins repeated fields with a line feed and then returns one
// of them only, as a shortened view of the whole string. The descriptor of
// that string precedes the characters it returned.
TPtrC8 wholeField(const TPtrC8& field)
{
    const TUint32 header = *(reinterpret_cast<const TUint32*>(field.Ptr()) - 1);
    const TInt length = header & KMaskDesLength8;
    if (header > static_cast<TUint32>(KMaskDesLength8) || length <= field.Length() || field.Ptr()[field.Length()] != '\n')
        return field;
    return TPtrC8(field.Ptr(), length);
}

} // namespace

void Transaction::setPropertyL(TInt name, TInt value)
{
    m_transaction.PropertySet().SetPropertyL(s_network->string(name), THTTPHdrVal(s_network->string(value)));
}

void Transaction::startL(const Request& request)
{
    if (request.hasBody && (request.bodySize < 0 || request.bodySize > KMaxTInt))
        User::Leave(KErrTooBig);
    TUriParser8 uri;
    User::LeaveIfError(uri.Parse(TPtrC8(reinterpret_cast<const TUint8*>(request.url), request.urlLength)));

    RStringPool pool = s_network->session().StringPool();
    RStringF method = pool.OpenFStringL(TPtrC8(reinterpret_cast<const TUint8*>(request.method), request.methodLength));
    CleanupClosePushL(method);
    m_transaction = s_network->session().OpenTransactionL(uri, *this, method);
    m_isOpen = true;
    CleanupStack::PopAndDestroy(&method);
    setPropertyL(HTTP::EHttpPipelining, HTTP::EDisablePipelining);

    RHTTPHeaders headers = m_transaction.Request().GetHeaderCollection();
    for (size_t i = 0; i < request.headerCount; ++i) {
        const Header& header = request.headers[i];
        RStringF name = pool.OpenFStringL(TPtrC8(reinterpret_cast<const TUint8*>(header.name), header.nameLength));
        CleanupClosePushL(name);
        headers.SetRawFieldL(name, TPtrC8(reinterpret_cast<const TUint8*>(header.value), header.valueLength), _L8(", "));
        CleanupStack::PopAndDestroy(&name);
    }
    if (request.hasBody) {
        if (m_bodySize)
            m_bodyBuffer = static_cast<TUint8*>(User::AllocL(KBodyBufferSize));
        m_transaction.Request().SetBody(*this);
    }
    m_transaction.SubmitL();
}

void Transaction::didReceiveHeadersL(RHTTPTransaction transaction)
{
    if (!m_client || m_didReceiveHeaders)
        return;
    m_lastActivity = User::NTickCount();
    RHTTPResponse response = transaction.Response();
    TVersion version = response.Version();
    const TDesC8& reason = response.StatusText().DesC();
    m_client->didReceiveStatus(response.StatusCode(), version.iMajor, version.iMinor, reinterpret_cast<const char*>(reason.Ptr()), reason.Length());

    RStringPool pool = s_network->session().StringPool();
    RHTTPHeaders headers = response.GetHeaderCollection();
    THTTPHdrFieldIter iterator = headers.Fields();
    for (iterator.First(); !iterator.AtEnd(); ++iterator) {
        RStringF name = pool.StringF(iterator());
        TPtrC8 value;
        if (headers.GetRawField(name, value))
            continue;
        TPtrC8 rest = value.Length() || value.Ptr() ? wholeField(value) : value;
        const TDesC8& nameText = name.DesC();
        for (;;) {
            TInt end = rest.Locate('\n');
            TPtrC8 line = end < 0 ? rest : rest.Left(end);
            m_client->didReceiveHeader(reinterpret_cast<const char*>(nameText.Ptr()), nameText.Length(), reinterpret_cast<const char*>(line.Ptr()), line.Length());
            if (end < 0)
                break;
            rest.Set(rest.Mid(end + 1));
        }
    }
}

void Transaction::MHFRunL(RHTTPTransaction, const THTTPEvent& event)
{
    if (!m_client || event.iUID != KHTTPUid)
        return;
    m_lastActivity = User::NTickCount();
    if (event.iStatus < 0) {
        finish(event.iStatus);
        return;
    }
    switch (event.iStatus) {
    case THTTPEvent::EGotResponseHeaders:
        if (m_didReceiveHeaders) {
            finish(KErrCorrupt);
            return;
        }
        m_didReceiveHeaders = true;
        m_client->didReceiveAllHeaders();
        return;
    case THTTPEvent::EGotResponseBodyData:
        deliverData();
        return;
    case THTTPEvent::EResponseComplete:
        m_isComplete = true;
        return;
    case THTTPEvent::ESucceeded:
    case THTTPEvent::EFailed:
        // The framework calls every status from 300 a failure.
        finish(m_isComplete ? KErrNone : KErrDisconnected);
        return;
    case THTTPEvent::EUnrecoverableError:
        finish(KErrGeneral);
        return;
    }
}

void Transaction::deliverData()
{
    MHTTPDataSupplier* body = m_transaction.Response().Body();
    if (!body)
        return;
    TPtrC8 part;
    body->GetNextDataPart(part);
    switch (part.Length() ? m_client->didReceiveData(part.Ptr(), part.Length()) : DataResult::Consumed) {
    case DataResult::Consumed:
        m_isHeld = false;
        body->ReleaseData();
        return;
    case DataResult::Hold:
        // The transfer stops until the part is released.
        m_isHeld = true;
        return;
    case DataResult::Abort:
        finish(KErrCancel);
        return;
    }
}

void Transaction::resume()
{
    if (!m_client || !m_isHeld)
        return;
    m_lastActivity = User::NTickCount();
    deliverData();
}

TBool Transaction::GetNextDataPart(TPtrC8& part)
{
    m_lastActivity = User::NTickCount();
    if (m_bodyPartLength < 0) {
        m_bodyPartLength = 0;
        int64_t remaining = m_bodySize - m_bodyRead;
        if (remaining > 0 && m_client) {
            int length = m_client->readBody(m_bodyBuffer, static_cast<size_t>(std::min<int64_t>(remaining, KBodyBufferSize)));
            if (length <= 0) {
                // This call cannot fail; the worker ends the transaction.
                m_deferredError = length ? length : KErrEof;
                wake();
            } else
                m_bodyPartLength = length;
        }
    }
    part.Set(m_bodyBuffer, m_bodyPartLength);
    return m_bodyRead + m_bodyPartLength >= m_bodySize;
}

void Transaction::ReleaseData()
{
    if (m_bodyPartLength < 0)
        return;
    m_bodyRead += m_bodyPartLength;
    m_bodyPartLength = -1;
    m_lastActivity = User::NTickCount();
    if (m_bodyRead >= m_bodySize || m_deferredError)
        return;
    TRAPD(error, m_transaction.NotifyNewRequestBodyPartL());
    if (error) {
        m_deferredError = error;
        wake();
    }
}

TInt Transaction::Reset()
{
    if (m_bodyRead || m_bodyPartLength >= 0) {
        if (!m_client || !m_client->rewindBody())
            return KErrNotSupported;
    }
    m_bodyRead = 0;
    m_bodyPartLength = -1;
    return KErrNone;
}

// The framework sends a request again when its connection closes, even in the
// middle of a response. Only an idle connection that the server had closed
// justifies that.
bool Transaction::mayResend()
{
    return !m_didReceiveHeaders && m_resendsLeft-- > 0;
}

void Transaction::checkDeferredError()
{
    if (m_deferredError)
        finish(m_deferredError);
}

void Transaction::checkTimeout(TUint32 now)
{
    if (m_timeout && !m_isHeld && now - m_lastActivity >= m_timeout)
        finish(KErrTimedOut);
}

void Transaction::finish(TInt error)
{
    TransactionClient* client = m_client;
    if (!client)
        return;
    // The framework may be on the stack; the worker deletes this object.
    m_client = nullptr;
    client->didFinish(error);
    wake();
}

Stream::~Stream()
{
    delete m_connecting;
    delete m_receiving;
    delete m_sending;
    if (m_secureSocket) {
        // The secure socket closes the socket below it.
        s_network->m_secureSocket.close(m_secureSocket);
        delete reinterpret_cast<CBase*>(m_secureSocket);
    } else if (m_socketIsOpen)
        m_socket.Close();
    if (m_resolverIsOpen)
        m_resolver.Close();
    delete m_host;
    User::Free(m_receiveStorage);
    m_link.Deque();
}

void Stream::openL(const TDesC8& host, TUint16 port, bool secure)
{
    m_host = host.AllocL();
    m_port = port;
    m_isSecure = secure;
    if (secure)
        User::LeaveIfError(s_network->m_secureSocket.load());
    m_receiveStorage = static_cast<TUint8*>(User::AllocL(KStreamBufferSize));
    m_connecting = new (ELeave) StreamOperation(*this, &Stream::didConnectStep, &Stream::cancelConnectStep);
    m_receiving = new (ELeave) StreamOperation(*this, &Stream::didReceive, &Stream::cancelReceive);
    m_sending = new (ELeave) StreamOperation(*this, &Stream::didSend, &Stream::cancelSend);

    TName name;
    if (host.Length() > name.MaxLength())
        User::Leave(KErrBadName);
    name.Copy(host);
    if (s_network->m_connectionIsOpen)
        User::LeaveIfError(m_resolver.Open(s_network->m_socketServer, KAfInet, KProtocolInetUdp, s_network->m_connection));
    else
        User::LeaveIfError(m_resolver.Open(s_network->m_socketServer, KAfInet, KProtocolInetUdp));
    m_resolverIsOpen = true;
    m_resolver.GetByName(name, m_name, m_connecting->status());
    m_connecting->start();
}

void Stream::didConnectStep(TInt error)
{
    switch (m_state) {
    case State::Resolving:
        if (error)
            finish(m_connectError ? m_connectError : error);
        else
            connect();
        return;
    case State::Connecting:
        if (error) {
            // Try the host's next address; without one, report this error.
            m_connectError = error;
            m_state = State::Resolving;
            m_resolver.Next(m_name, m_connecting->status());
            m_connecting->start();
            return;
        }
        m_resolver.Close();
        m_resolverIsOpen = false;
        m_socket.SetOpt(KSoTcpNoDelay, KSolInetTcp, 1);
        if (!m_isSecure) {
            didOpen();
            return;
        }
        TRAP(error, handshakeL());
        if (error)
            finish(error);
        return;
    case State::Handshaking:
        if (error)
            finish(error);
        else
            didOpen();
        return;
    case State::Open:
        return;
    }
}

void Stream::connect()
{
    if (m_socketIsOpen) {
        m_socket.Close();
        m_socketIsOpen = false;
    }
    TInt error = s_network->m_connectionIsOpen
        ? m_socket.Open(s_network->m_socketServer, KAfInet, KSockStream, KProtocolInetTcp, s_network->m_connection)
        : m_socket.Open(s_network->m_socketServer, KAfInet, KSockStream, KProtocolInetTcp);
    if (error) {
        finish(error);
        return;
    }
    m_socketIsOpen = true;
    m_state = State::Connecting;
    m_address = TInetAddr(m_name().iAddr);
    m_address.SetPort(m_port);
    m_socket.Connect(m_address, m_connecting->status());
    m_connecting->start();
}

void Stream::handshakeL()
{
    auto& library = s_network->m_secureSocket;
    m_secureSocket = library.newL(m_socket, _L("TLS1.0"));
    User::LeaveIfError(library.setOption(m_secureSocket, KSoUseSSLv2Handshake, KSolInetSSL, KNullDesC8));
    User::LeaveIfError(library.setOption(m_secureSocket, KSoSSLDomainName, KSolInetSSL, *m_host));
    User::LeaveIfError(library.setOption(m_secureSocket, KSoDialogMode, KSolInetSSL, TPckgBuf<TInt>(KDialogModeUnattended)));
    m_state = State::Handshaking;
    library.handshake(m_secureSocket, m_connecting->status());
    m_connecting->start();
}

void Stream::cancelConnectStep()
{
    switch (m_state) {
    case State::Resolving:
        m_resolver.Cancel();
        return;
    case State::Connecting:
        m_socket.CancelConnect();
        return;
    case State::Handshaking:
        s_network->m_secureSocket.cancelHandshake(m_secureSocket);
        return;
    case State::Open:
        return;
    }
}

void Stream::didOpen()
{
    m_state = State::Open;
    receive();
    m_client->didOpen();
}

void Stream::receive()
{
    m_receiveBuffer.Set(m_receiveStorage, 0, KStreamBufferSize);
    if (m_secureSocket)
        s_network->m_secureSocket.receive(m_secureSocket, m_receiveBuffer, m_receiving->status(), m_receiveLength);
    else
        m_socket.RecvOneOrMore(m_receiveBuffer, 0, m_receiving->status(), m_receiveLength);
    m_receiving->start();
}

void Stream::didReceive(TInt error)
{
    if (m_receiveBuffer.Length() && (!error || error == KErrEof))
        m_client->didReceiveData(m_receiveBuffer.Ptr(), m_receiveBuffer.Length());
    if (error)
        finish(error == KErrSSLAlertCloseNotify ? KErrEof : error);
    else
        receive();
}

void Stream::cancelReceive()
{
    if (m_secureSocket)
        s_network->m_secureSocket.cancelReceive(m_secureSocket);
    else
        m_socket.CancelRecv();
}

void Stream::send(const TUint8* data, TInt length)
{
    if (!m_client || m_state != State::Open || m_sending->IsActive())
        return;
    m_sendData.Set(data, length);
    if (m_secureSocket)
        s_network->m_secureSocket.send(m_secureSocket, m_sendData, m_sending->status());
    else
        m_socket.Write(m_sendData, m_sending->status());
    m_sending->start();
}

void Stream::didSend(TInt error)
{
    if (error)
        finish(error);
    else if (m_client)
        m_client->didSendData();
}

void Stream::cancelSend()
{
    if (m_secureSocket)
        s_network->m_secureSocket.cancelSend(m_secureSocket);
    else
        m_socket.CancelWrite();
}

void Stream::finish(TInt error)
{
    StreamClient* client = m_client;
    if (!client)
        return;
    m_client = nullptr;
    // Nothing may be reported, or read, until the worker deletes this object.
    m_connecting->Cancel();
    m_receiving->Cancel();
    m_sending->Cancel();
    client->didFinish(error);
    wake();
}

int run(void (*work)(void*), void* context)
{
    CTrapCleanup* cleanup = User::TrapHandler() ? nullptr : CTrapCleanup::New();
    TRAPD(error, {
        s_thread.Open(RThread().Id());
        if (!CActiveScheduler::Current())
            CActiveScheduler::Install(new (ELeave) Scheduler);
        s_network = new (ELeave) Network;
        Worker* worker = new (ELeave) Worker(work, context);
        worker->arm();
    });
    // The thread serves the process until its end.
    if (!error)
        CActiveScheduler::Start();
    delete cleanup;
    return error;
}

void wake()
{
    s_workPending.store(true);
    Worker::trigger();
}

void setConnectionName(const uint16_t* name, size_t length)
{
    TPtrC text(name, static_cast<TInt>(length));
    if (text.Length() > KMaxName || s_network->m_connectionName == text)
        return;
    s_network->m_connectionName = text;
    s_network->m_connectionNameChanged = true;
}

Transaction* startTransaction(const Request& request, TransactionClient& client, int& error)
{
    Transaction* transaction = nullptr;
    TRAP(error, {
        s_network->openSessionL();
        s_network->startTimeoutsL();
        transaction = new (ELeave) Transaction(client, request);
        s_network->m_transactions.AddLast(*transaction);
        transaction->startL(request);
    });
    if (error) {
        delete transaction;
        return nullptr;
    }
    return transaction;
}

void resumeTransaction(Transaction* transaction)
{
    transaction->resume();
}

void cancelTransaction(Transaction* transaction)
{
    delete transaction;
}

Stream* openStream(const char* host, size_t hostLength, uint16_t port, bool secure, StreamClient& client, int& error)
{
    Stream* stream = nullptr;
    TRAP(error, {
        s_network->openConnectionL();
        stream = new (ELeave) Stream(client);
        s_network->m_streams.AddLast(*stream);
        stream->openL(TPtrC8(reinterpret_cast<const TUint8*>(host), hostLength), port, secure);
    });
    if (error) {
        delete stream;
        return nullptr;
    }
    return stream;
}

void sendToStream(Stream* stream, const uint8_t* data, size_t length)
{
    stream->send(data, static_cast<TInt>(length));
}

void closeStream(Stream* stream)
{
    delete stream;
}

} // namespace WebCore::SymbianNetwork
