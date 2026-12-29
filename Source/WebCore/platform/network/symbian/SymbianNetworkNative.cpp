/*
 * Copyright (C) 2026 The symbian-webkit authors.
 * SPDX-License-Identifier: BSD-2-Clause
 */

// Compile this native boundary separately, with Symbian native leaves enabled.
#include "SymbianNetworkNative.h"

#include "SymbianSocketChannel.h"

#include <algorithm>
#include <atomic>
#include <cstdlib>
#include <cstring>
#include <new>
#include <pthread.h>
#include <tls_client.h>

#include <e32base.h>
#include <es_sock.h>
#include <f32file.h>
#include <in_sock.h>

#include <commdb.h>
#include <cdbcols.h>

// In the order that Open C's headers need.
#include <sys/types.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <net/if.h>
#include <netdb.h>

namespace WTF::SymbianSystem {
bool randomBytes(unsigned char*, size_t);
}

namespace WebCore::SymbianNetwork {
namespace {

constexpr TInt KTimeoutCheckInterval = 5 * 1000 * 1000;

// CBase's new takes User's heap; free it there, not with the C++ runtime.
#define NATIVE_DELETE \
    static void operator delete(TAny* pointer) noexcept { User::Free(pointer); } \
    static void operator delete(TAny* pointer, TLeave) noexcept { User::Free(pointer); }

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
    void RunL() override
    {
        s_workPending.store(false);
        arm();
        m_work(m_context);
    }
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

// A request of an owner that handles its end and knows how to cancel it.
template<typename Owner> class Operation final : public CActive {
public:
    using Handler = void (Owner::*)(TInt);
    using Canceller = void (Owner::*)();

    Operation(Owner& owner, Handler run, Canceller cancel)
        : CActive(EPriorityStandard)
        , m_owner(owner)
        , m_run(run)
        , m_cancel(cancel)
    {
        CActiveScheduler::Add(this);
    }
    ~Operation() override { Cancel(); }

    TRequestStatus& status() { return iStatus; }
    void start() { SetActive(); }
    void complete(TInt result)
    {
        if (IsActive())
            return;
        TRequestStatus* status = &iStatus;
        iStatus = KRequestPending;
        SetActive();
        User::RequestComplete(status, result);
    }

private:
    void RunL() override { (m_owner.*m_run)(iStatus.Int()); }
    void DoCancel() override { (m_owner.*m_cancel)(); }

    Owner& m_owner;
    Handler m_run;
    Canceller m_cancel;
};

// Open C's resolver blocks, so a thread waits for it.
class LibraryLookup {
public:
    static LibraryLookup* start(const std::string& host, TRequestStatus& status)
    {
        auto* lookup = new (std::nothrow) LibraryLookup(host, status);
        if (!lookup)
            return nullptr;
        status = KRequestPending;
        pthread_t thread;
        pthread_attr_t attributes;
        pthread_attr_init(&attributes);
        pthread_attr_setstacksize(&attributes, 64 * 1024);
        bool failed = pthread_create(&thread, &attributes, run, lookup);
        pthread_attr_destroy(&attributes);
        if (failed) {
            delete lookup;
            return nullptr;
        }
        pthread_detach(thread);
        return lookup;
    }

    // Completes the request if the thread has not.
    void cancel() { complete(KErrCancel); }
    // The owner is done, whether the thread is or not.
    void release()
    {
        if (m_references.fetch_sub(1) == 1)
            delete this;
    }

    std::vector<uint32_t> addresses;

private:
    LibraryLookup(const std::string& host, TRequestStatus& status)
        : m_host(host)
        , m_status(&status)
    {
        m_thread.Open(RThread().Id());
    }
    ~LibraryLookup() { m_thread.Close(); }

    static void* run(void* pointer)
    {
        auto* lookup = static_cast<LibraryLookup*>(pointer);
        addrinfo hints { };
        hints.ai_family = AF_INET;
        hints.ai_socktype = SOCK_STREAM;
        addrinfo* list = nullptr;
        TInt result = KErrNotFound;
        if (!getaddrinfo(lookup->m_host.c_str(), nullptr, &hints, &list)) {
            std::vector<uint32_t> addresses;
            for (auto* entry = list; entry; entry = entry->ai_next)
                addresses.push_back(ntohl(reinterpret_cast<sockaddr_in*>(entry->ai_addr)->sin_addr.s_addr));
            freeaddrinfo(list);
            if (!addresses.empty()) {
                lookup->m_found = std::move(addresses);
                result = KErrNone;
            }
        }
        lookup->complete(result);
        lookup->release();
        return nullptr;
    }

    void complete(TInt result)
    {
        if (m_isComplete.exchange(true))
            return;
        if (result == KErrNone)
            addresses = std::move(m_found);
        TRequestStatus* status = m_status;
        m_thread.RequestComplete(status, result);
    }

    std::string m_host;
    std::vector<uint32_t> m_found;
    TRequestStatus* m_status;
    RThread m_thread;
    std::atomic<bool> m_isComplete { false };
    std::atomic<int> m_references { 2 };
};

// Whether the system's resolver has failed where Open C's did not.
bool s_prefersLibraryLookup { false };

class NativeSocket final : public Socket {
public:
    NativeSocket(const std::string& host, uint16_t port, SocketClient&);
    ~NativeSocket() override;

    void receive(uint8_t*, size_t) override;
    void send(const uint8_t*, size_t) override;
    void schedule() override { m_waking.complete(KErrNone); }

private:
    enum class State { Starting, Resolving, ResolvingByLibrary, Connecting, Pausing, Connected };

    void didConnectStep(TInt);
    void cancelConnectStep();
    void didReceive(TInt);
    void cancelReceive()
    {
        if (!m_didEnd)
            m_socket.CancelRecv();
    }
    void didSend(TInt);
    void cancelSend() { m_socket.CancelWrite(); }
    void didWake(TInt) { m_client.socketDidWake(); }
    void cancelNothing() { }

    void resolve();
    void resolveByLibrary();
    void connect(const TInetAddr&);
    void fail(TInt error);
    void failOrTryAgain(TInt error);

    SocketClient& m_client;
    std::string m_host;
    uint16_t m_port;
    State m_state { State::Starting };
    bool m_resolverIsOpen { false };
    bool m_socketIsOpen { false };
    bool m_didEnd { false };
    TInt m_connectError { KErrNone };
    RHostResolver m_resolver;
    RTimer m_timer;
    TNameEntry m_name;
    LibraryLookup* m_lookup { nullptr };
    size_t m_nextAddress { 0 };
    TInetAddr m_address;
    RSocket m_socket;
    TPtr8 m_receiveBuffer { nullptr, 0 };
    TSockXfrLength m_receiveLength;
    TPtrC8 m_sendData;
    // Last: their ends cancel what the members above serve.
    Operation<NativeSocket> m_connecting { *this, &NativeSocket::didConnectStep, &NativeSocket::cancelConnectStep };
    Operation<NativeSocket> m_receiving { *this, &NativeSocket::didReceive, &NativeSocket::cancelReceive };
    Operation<NativeSocket> m_sending { *this, &NativeSocket::didSend, &NativeSocket::cancelSend };
    Operation<NativeSocket> m_waking { *this, &NativeSocket::didWake, &NativeSocket::cancelNothing };
};

} // namespace

class Stream final : private ChannelClient {
public:
    explicit Stream(StreamClient& client)
        : m_client(&client)
    {
    }

    bool open(const SocketChannel::Options&, int& error);
    void send(const uint8_t* data, size_t size)
    {
        if (!m_client)
            return;
        m_isSending = true;
        m_channel->send(data, size);
    }
    void close();
    void networkDidClose() { channelDidClose(ErrorDisconnected); }
    bool isFinished() const { return !m_client; }

private:
    void channelDidOpen(bool) override
    {
        m_client->didOpen();
    }
    void channelDidReceive(const uint8_t* data, size_t size) override
    {
        if (m_client)
            m_client->didReceiveData(data, size);
    }
    void channelDidSend() override
    {
        if (m_client && std::exchange(m_isSending, false))
            m_client->didSendData();
    }
    void channelDidClose(int error) override;

    StreamClient* m_client;
    std::unique_ptr<Channel> m_channel;
    bool m_isSending { false };
};

namespace {

// Everything the network thread owns.
class Network final : public ChannelFactory {
public:
    // Before any use of the network.
    TInt openConnection();
    void setConnectionName(const TDesC&);
    void startTimer();
    Channel* openChannel(const SocketChannel::Options&, ChannelClient&, int& error);

    // ChannelFactory
    Channel* openChannel(const std::string& host, uint16_t port, bool isSecure, bool allowsHTTP2, ChannelClient&, int& error) override;
    bool usesProxy(const std::string& host) override;
    void scheduleCollection() override { m_collecting.complete(KErrNone); }
    uint32_t milliseconds() override { return User::NTickCount(); }

    HTTPPool m_pool { *this };
    std::list<std::unique_ptr<Stream>> m_streams;
    RSocketServ m_socketServer;
    RConnection m_connection;
    bool m_connectionIsOpen { false };
    uint32_t m_connectionTime { 0 };

private:
    void collect(TInt = KErrNone);
    void cancelNothing() { }
    void readProxyL();
    void useAccessPointInLibrary();
    static TInt checkTimeouts(TAny*);

    TName m_connectionName;
    bool m_serverIsOpen { false };
    std::string m_proxyHost;
    std::string m_proxyExceptions;
    uint16_t m_proxyPort { 0 };
    CPeriodic* m_timer { nullptr };
    Operation<Network> m_collecting { *this, &Network::collect, &Network::cancelNothing };
};

Network* s_network { nullptr };

NativeSocket::NativeSocket(const std::string& host, uint16_t port, SocketClient& client)
    : m_client(client)
    , m_host(host)
    , m_port(port)
{
    m_connecting.complete(KErrNone);
}

NativeSocket::~NativeSocket()
{
    m_connecting.Cancel();
    m_receiving.Cancel();
    m_sending.Cancel();
    m_waking.Cancel();
    if (m_lookup)
        m_lookup->release();
    m_timer.Close();
    if (m_resolverIsOpen)
        m_resolver.Close();
    if (m_socketIsOpen)
        m_socket.Close();
}

void NativeSocket::resolve()
{
    TBuf<KMaxName> name;
    if (m_host.size() > static_cast<size_t>(name.MaxLength())) {
        fail(KErrBadName);
        return;
    }
    name.Copy(TPtrC8(reinterpret_cast<const TUint8*>(m_host.data()), m_host.size()));
    TInetAddr address;
    if (!address.Input(name)) {
        connect(address);
        return;
    }
    if (s_prefersLibraryLookup) {
        resolveByLibrary();
        return;
    }
    TInt error = s_network->m_connectionIsOpen
        ? m_resolver.Open(s_network->m_socketServer, KAfInet, KProtocolInetUdp, s_network->m_connection)
        : m_resolver.Open(s_network->m_socketServer, KAfInet, KProtocolInetUdp);
    if (error) {
        resolveByLibrary();
        return;
    }
    m_resolverIsOpen = true;
    m_state = State::Resolving;
    m_resolver.GetByName(name, m_name, m_connecting.status());
    m_connecting.start();
}

void NativeSocket::resolveByLibrary()
{
    m_state = State::ResolvingByLibrary;
    m_lookup = LibraryLookup::start(m_host, m_connecting.status());
    if (m_lookup)
        m_connecting.start();
    else
        fail(KErrNoMemory);
}

void NativeSocket::didConnectStep(TInt error)
{
    switch (m_state) {
    case State::Starting:
        resolve();
        return;
    case State::Resolving:
        if (!error) {
            connect(TInetAddr(m_name().iAddr));
            return;
        }
        if (m_connectError)
            failOrTryAgain(m_connectError);
        else
            resolveByLibrary();
        return;
    case State::ResolvingByLibrary:
        if (error) {
            failOrTryAgain(ErrorHostNotFound);
            return;
        }
        s_prefersLibraryLookup = true;
        connect(TInetAddr(m_lookup->addresses[m_nextAddress++], m_port));
        return;
    case State::Connecting:
        if (!error) {
            m_state = State::Connected;
            m_socket.SetOpt(KSoTcpNoDelay, KSolInetTcp, 1);
            m_client.socketDidConnect();
            return;
        }
        // Try the host's next address; without one, report this error.
        m_connectError = error;
        if (m_lookup && m_nextAddress < m_lookup->addresses.size())
            connect(TInetAddr(m_lookup->addresses[m_nextAddress++], m_port));
        else if (m_resolverIsOpen) {
            m_state = State::Resolving;
            m_resolver.Next(m_name, m_connecting.status());
            m_connecting.start();
        } else
            failOrTryAgain(error);
        return;
    case State::Pausing:
        m_connectError = KErrNone;
        resolve();
        return;
    case State::Connected:
        return;
    }
}

void NativeSocket::connect(const TInetAddr& address)
{
    if (m_socketIsOpen) {
        m_socket.Close();
        m_socketIsOpen = false;
    }
    TInt error = s_network->m_connectionIsOpen
        ? m_socket.Open(s_network->m_socketServer, KAfInet, KSockStream, KProtocolInetTcp, s_network->m_connection)
        : m_socket.Open(s_network->m_socketServer, KAfInet, KSockStream, KProtocolInetTcp);
    if (error) {
        fail(error);
        return;
    }
    m_socketIsOpen = true;
    m_state = State::Connecting;
    m_address = address;
    m_address.SetPort(m_port);
    m_socket.Connect(m_address, m_connecting.status());
    m_connecting.start();
}

void NativeSocket::fail(TInt error)
{
    m_state = State::Connected;
    m_client.socketDidFail(error);
}

// A connection is reported before the network behind it answers for sure.
void NativeSocket::failOrTryAgain(TInt error)
{
    constexpr uint32_t settlingTime = 10 * 1000;
    if (!s_network->m_connectionIsOpen || s_network->milliseconds() - s_network->m_connectionTime > settlingTime
        || (!m_timer.Handle() && m_timer.CreateLocal())) {
        fail(error);
        return;
    }
    if (m_lookup)
        std::exchange(m_lookup, nullptr)->release();
    m_nextAddress = 0;
    if (std::exchange(m_resolverIsOpen, false))
        m_resolver.Close();
    m_state = State::Pausing;
    m_timer.After(m_connecting.status(), TTimeIntervalMicroSeconds32(1000 * 1000));
    m_connecting.start();
}

void NativeSocket::cancelConnectStep()
{
    switch (m_state) {
    case State::Resolving:
        m_resolver.Cancel();
        return;
    case State::ResolvingByLibrary:
        m_lookup->cancel();
        return;
    case State::Connecting:
        m_socket.CancelConnect();
        return;
    case State::Pausing:
        m_timer.Cancel();
        return;
    case State::Starting:
    case State::Connected:
        return;
    }
}

void NativeSocket::receive(uint8_t* data, size_t size)
{
    m_receiveBuffer.Set(data, 0, size);
    if (m_didEnd) {
        m_receiving.complete(KErrEof);
        return;
    }
    m_socket.RecvOneOrMore(m_receiveBuffer, 0, m_receiving.status(), m_receiveLength);
    m_receiving.start();
}

void NativeSocket::didReceive(TInt error)
{
    if (error == KErrEof)
        m_didEnd = true;
    if (error && error != KErrEof)
        m_client.socketDidFail(error);
    else
        m_client.socketDidReceive(m_receiveBuffer.Length());
}

void NativeSocket::send(const uint8_t* data, size_t size)
{
    m_sendData.Set(data, size);
    m_socket.Write(m_sendData, m_sending.status());
    m_sending.start();
}

void NativeSocket::didSend(TInt error)
{
    if (error)
        m_client.socketDidFail(error);
    else
        m_client.socketDidSend();
}

// Certificates of private authorities, where other software for TLS keeps them too. A
// file with all public ones, which are built in, is too large for this.
class ExtraRoots {
public:
    static const uint8_t* find(const uint8_t* subject, size_t size, unsigned* position, size_t* rootSize)
    {
        static ExtraRoots* roots = new ExtraRoots;
        while (*position < roots->m_roots.size()) {
            auto& root = roots->m_roots[(*position)++];
            if (std::search(root.begin(), root.end(), subject, subject + size) != root.end()) {
                *rootSize = root.size();
                return root.data();
            }
        }
        return nullptr;
    }

private:
    static constexpr TInt maximumFileSize = 32 * 1024;

    ExtraRoots()
    {
        TRAP_IGNORE(readL());
    }

    void readL()
    {
        _LIT(KDirectory, "C:\\resource\\mbedtls\\cacerts\\");
        RFs session;
        CleanupClosePushL(session);
        User::LeaveIfError(session.Connect());
        CDir* list = nullptr;
        User::LeaveIfError(session.GetDir(KDirectory, KEntryAttNormal, ESortByName, list));
        CleanupStack::PushL(list);
        for (TInt i = 0; i < list->Count(); ++i) {
            const TEntry& entry = (*list)[i];
            if (entry.iSize > maximumFileSize)
                continue;
            TFileName name(KDirectory);
            name.Append(entry.iName);
            std::string text(entry.iSize, 0);
            TPtr8 buffer(reinterpret_cast<TUint8*>(text.data()), text.size());
            if (!session.ReadFileSection(name, 0, buffer, entry.iSize))
                add(text);
        }
        CleanupStack::PopAndDestroy(2, &session);
    }

    void add(const std::string& text)
    {
        static const char begin[] = "-----BEGIN CERTIFICATE-----";
        if (!text.empty() && text[0] == 0x30)
            m_roots.emplace_back(text.begin(), text.end());
        for (size_t at = 0; (at = text.find(begin, at)) != std::string::npos;) {
            at += sizeof(begin) - 1;
            std::vector<uint8_t> root;
            uint32_t bits = 0;
            unsigned count = 0;
            for (; at < text.size() && text[at] != '-' && text[at] != '='; ++at) {
                static const char digits[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
                auto* digit = static_cast<const char*>(memchr(digits, text[at], 64));
                if (!digit)
                    continue;
                bits = bits << 6 | (digit - digits);
                if ((count += 6) >= 8)
                    root.push_back(bits >> (count -= 8));
            }
            m_roots.push_back(std::move(root));
        }
    }

    std::vector<std::vector<uint8_t>> m_roots;
};

TInt Network::openConnection()
{
    if (!m_serverIsOpen) {
        if (TInt error = m_socketServer.Connect())
            return error;
        m_serverIsOpen = true;
    }
    if (m_connectionIsOpen || !m_connectionName.Length())
        return KErrNone;
    if (TInt error = m_connection.Open(m_socketServer, m_connectionName))
        return error;
    m_connectionIsOpen = true;
    m_connectionTime = milliseconds();
    m_proxyPort = 0;
    TRAP_IGNORE(readProxyL());
    useAccessPointInLibrary();
    return KErrNone;
}

void Network::setConnectionName(const TDesC& name)
{
    if (name.Length() > KMaxName || m_connectionName == name)
        return;
    m_connectionName = name;
    if (!m_connectionIsOpen)
        return;
    m_pool.networkDidClose();
    for (auto& stream : m_streams)
        stream->networkDidClose();
    m_connection.Close();
    m_connectionIsOpen = false;
}

void Network::readProxyL()
{
    TUint32 service = 0;
    TBuf<KCommsDbSvrMaxColumnNameLength> type;
    User::LeaveIfError(m_connection.GetIntSetting(_L("IAP\\IAPService"), service));
    User::LeaveIfError(m_connection.GetDesSetting(_L("IAP\\IAPServiceType"), type));
    CCommsDatabase* database = CCommsDatabase::NewL();
    CleanupStack::PushL(database);
    CCommsDbTableView* view = database->OpenViewOnProxyRecordLC(service, type);
    User::LeaveIfError(view->GotoFirstRecord());
    TBool isUsed = EFalse;
    view->ReadBoolL(TPtrC(PROXY_USE_PROXY_SERVER), isUsed);
    if (isUsed) {
        TUint32 port = 0;
        HBufC* host = view->ReadLongTextLC(TPtrC(PROXY_SERVER_NAME));
        view->ReadUintL(TPtrC(PROXY_PORT_NUMBER), port);
        HBufC* exceptions = view->ReadLongTextLC(TPtrC(PROXY_EXCEPTIONS));
        auto latin1 = [](const TDesC& text) {
            std::string result;
            for (TInt i = 0; i < text.Length(); ++i)
                result += static_cast<char>(text[i] >= 'A' && text[i] <= 'Z' ? text[i] + 32 : text[i]);
            return result;
        };
        m_proxyHost = latin1(*host);
        m_proxyExceptions = latin1(*exceptions);
        if (!m_proxyHost.empty() && port < 65536)
            m_proxyPort = port;
        CleanupStack::PopAndDestroy(2, host);
    }
    CleanupStack::PopAndDestroy(2, database);
}

// Its resolver would start a connection of its own otherwise.
void Network::useAccessPointInLibrary()
{
    TBuf<KMaxName> name;
    if (m_connection.GetDesSetting(_L("IAP\\Name"), name))
        return;
    ifreq request { };
    size_t length = 0;
    for (TInt i = 0; i < name.Length() && length + 4 < sizeof(request.ifr_name); ++i) {
        TUint c = name[i];
        if (c < 0x80)
            request.ifr_name[length++] = c;
        else if (c < 0x800) {
            request.ifr_name[length++] = 0xC0 | (c >> 6);
            request.ifr_name[length++] = 0x80 | (c & 0x3F);
        } else {
            request.ifr_name[length++] = 0xE0 | (c >> 12);
            request.ifr_name[length++] = 0x80 | ((c >> 6) & 0x3F);
            request.ifr_name[length++] = 0x80 | (c & 0x3F);
        }
    }
    setdefaultif(&request);
}

// The exceptions are hosts, or ends of them after a star, between semicolons.
bool Network::usesProxy(const std::string& host)
{
    if (!m_proxyPort || host == "localhost" || host.starts_with("127."))
        return false;
    std::string_view list = m_proxyExceptions;
    while (!list.empty()) {
        auto entry = list.substr(0, list.find(';'));
        list.remove_prefix(std::min(list.size(), entry.size() + 1));
        if (entry.starts_with("http://"))
            entry.remove_prefix(7);
        if (entry.starts_with('*') ? entry.size() > 1 && host.ends_with(entry.substr(1)) : host == entry)
            return false;
    }
    return true;
}

Channel* Network::openChannel(const SocketChannel::Options& options, ChannelClient& client, int& error)
{
    error = openConnection();
    if (error)
        return nullptr;
    bool isProxied = usesProxy(options.host);
    auto channel = std::make_unique<SocketChannel>(options, client);
    auto socket = std::make_unique<NativeSocket>(isProxied ? m_proxyHost : options.host, isProxied ? m_proxyPort : options.port, channel->socketClient());
    if (!channel->start(std::move(socket))) {
        error = ErrorNoMemory;
        return nullptr;
    }
    startTimer();
    return channel.release();
}

Channel* Network::openChannel(const std::string& host, uint16_t port, bool isSecure, bool allowsHTTP2, ChannelClient& client, int& error)
{
    return openChannel({ host, port, isSecure, allowsHTTP2, isSecure && usesProxy(host) }, client, error);
}

void Network::collect(TInt)
{
    m_pool.collect();
    m_streams.remove_if([](auto& stream) { return stream->isFinished(); });
}

void Network::startTimer()
{
    if (!m_timer) {
        TRAP_IGNORE(m_timer = CPeriodic::NewL(CActive::EPriorityStandard));
        if (!m_timer)
            return;
    }
    if (!m_timer->IsActive())
        m_timer->Start(KTimeoutCheckInterval, KTimeoutCheckInterval, TCallBack(checkTimeouts, this));
}

TInt Network::checkTimeouts(TAny* pointer)
{
    auto& network = *static_cast<Network*>(pointer);
    network.m_pool.checkTimeouts();
    // An idle browser should let the phone sleep.
    if (!network.m_pool.hasTransactions() && !network.m_pool.hasConnections())
        network.m_timer->Cancel();
    return KErrNone;
}

int64_t secondsSince1970()
{
    TTime now;
    now.UniversalTime();
    return (now.Int64() - 62168256000000000LL) / 1000000;
}

const tls_platform s_tlsPlatform {
    [](size_t size) { return calloc(1, size); },
    free,
    [](uint8_t* data, size_t size) {
        if (!WTF::SymbianSystem::randomBytes(data, size))
            abort();
    },
    secondsSince1970,
    ExtraRoots::find,
};

} // namespace

bool Stream::open(const SocketChannel::Options& options, int& error)
{
    m_channel.reset(s_network->openChannel(options, *this, error));
    return !!m_channel;
}

void Stream::channelDidClose(int error)
{
    s_network->scheduleCollection();
    if (auto* client = std::exchange(m_client, nullptr))
        client->didFinish(error);
}

void Stream::close()
{
    m_client = nullptr;
    s_network->scheduleCollection();
}

int run(void (*work)(void*), void* context)
{
    CTrapCleanup* cleanup = User::TrapHandler() ? nullptr : CTrapCleanup::New();
    TRAPD(error, {
        s_thread.Open(RThread().Id());
        if (!CActiveScheduler::Current())
            CActiveScheduler::Install(new (ELeave) Scheduler);
        if (tls_start(&s_tlsPlatform))
            User::Leave(KErrNoMemory);
        s_network = new Network;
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
    s_network->setConnectionName(TPtrC(name, static_cast<TInt>(length)));
}

Transaction* startTransaction(const Request& request, TransactionClient& client, int& error)
{
    error = s_network->openConnection();
    if (error)
        return nullptr;
    auto* transaction = s_network->m_pool.start(request, client, error);
    if (transaction)
        s_network->startTimer();
    return transaction;
}

void resumeTransaction(Transaction* transaction)
{
    transaction->resume();
}

void cancelTransaction(Transaction* transaction)
{
    s_network->m_pool.cancel(transaction);
}

Stream* openStream(const char* host, size_t hostLength, uint16_t port, bool secure, StreamClient& client, int& error)
{
    error = s_network->openConnection();
    if (error)
        return nullptr;
    std::string name(host, hostLength);
    if (name.size() > 2 && name.front() == '[')
        name = name.substr(1, name.size() - 2);
    auto stream = std::make_unique<Stream>(client);
    if (!stream->open({ name, port, secure, false, s_network->usesProxy(name) }, error))
        return nullptr;
    s_network->m_streams.push_back(std::move(stream));
    return s_network->m_streams.back().get();
}

void sendToStream(Stream* stream, const uint8_t* data, size_t length)
{
    stream->send(data, length);
}

void closeStream(Stream* stream)
{
    stream->close();
}

} // namespace WebCore::SymbianNetwork
