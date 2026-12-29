/*
 * Copyright (C) 2026 The symbian-webkit authors.
 * SPDX-License-Identifier: BSD-2-Clause
 */

// HTTP/1.1 and HTTP/2 over channels that the platform opens. No Symbian or WTF
// header may appear here: SymbianNetworkNative.cpp and host tests share it.
#pragma once

#include "SymbianNetworkNative.h"

#include <list>
#include <map>
#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

struct nghttp2_session;

namespace WebCore::SymbianNetwork {

class ChannelClient {
public:
    virtual void channelDidOpen(bool usesHTTP2) = 0;
    virtual void channelDidReceive(const uint8_t*, size_t) = 0;
    // Everything that was to be sent is with the system.
    virtual void channelDidSend() = 0;
    // The last call; ErrorEndOfFile is an orderly close by the peer.
    virtual void channelDidClose(int error) = 0;

protected:
    ~ChannelClient() = default;
};

// A connection to a server, with TLS if the server's scheme asks for it.
class Channel {
public:
    virtual ~Channel() = default;
    virtual void send(const uint8_t*, size_t) = 0;
    virtual size_t unsentSize() const = 0;
    virtual void setReading(bool) = 0;
};

class ChannelFactory {
public:
    virtual Channel* openChannel(const std::string& host, uint16_t port, bool isSecure, bool allowsHTTP2, ChannelClient&, int& error) = 0;
    // Requests without TLS name the whole URL to a proxy.
    virtual bool usesProxy(const std::string& host) = 0;
    // Asks for a call of HTTPPool::collect() when nothing of the pool is on the stack.
    virtual void scheduleCollection() = 0;
    virtual uint32_t milliseconds() = 0;

protected:
    ~ChannelFactory() = default;
};

class HTTPConnection;
class HTTPPool;

struct HTTPOrigin {
    std::string host;
    uint16_t port { 0 };
    bool isSecure { false };

    auto operator<=>(const HTTPOrigin&) const = default;
};

class Transaction {
public:
    Transaction(HTTPPool&, const Request&, TransactionClient&);

    bool parseURL(const Request&);
    void resume();

private:
    friend class HTTPConnection;
    friend class HTTPPool;

    bool isFinished() const { return !m_client; }
    void didReceiveHead(int status, int majorVersion, int minorVersion, const std::string& reason, const std::vector<std::pair<std::string, std::string>>&);
    // False when the client wants no more.
    bool didReceiveData(const uint8_t*, size_t);
    void didReceiveEnd();
    int readBody(uint8_t*, size_t);
    bool prepareToRepeat();
    void finish(int error);
    void touch();

    HTTPPool& m_pool;
    TransactionClient* m_client;
    HTTPConnection* m_connection { nullptr };
    HTTPOrigin m_origin;
    std::string m_method;
    std::string m_target;
    std::vector<std::pair<std::string, std::string>> m_headers;
    std::vector<uint8_t> m_held;
    int64_t m_bodySize;
    int64_t m_bodyRead { 0 };
    uint32_t m_timeout;
    uint32_t m_lastActivity;
    int m_priority;
    int m_repeats { 0 };
    int32_t m_stream { 0 };
    bool m_hasBody;
    bool m_didReceiveHead { false };
    bool m_didReceiveEnd { false };

    // What an HTTP/2 response has said so far.
    int m_status { 0 };
    int64_t m_remaining { 0 }; // of its Content-Length
    std::vector<std::pair<std::string, std::string>> m_responseHeaders;
};

class HTTPPool {
public:
    explicit HTTPPool(ChannelFactory&);
    ~HTTPPool();

    // Null, with an error, if the request makes no sense.
    Transaction* start(const Request&, TransactionClient&, int& error);
    void cancel(Transaction*);
    void collect();
    void checkTimeouts();
    // The network is gone, though not every socket may know yet.
    void networkDidClose();
    bool hasTransactions() const { return !m_transactions.empty(); }
    bool hasConnections() const { return !m_connections.empty(); }

private:
    friend class HTTPConnection;
    friend class Transaction;

    enum class Protocol { Unknown, HTTP1, HTTP2 };

    void dispatch();
    bool send(Transaction&);
    void repeatOrFinish(Transaction&, int error);
    void connectionDidFail(HTTPConnection&, int error);
    void scheduleCollection() { m_factory.scheduleCollection(); }
    uint32_t now() { return m_factory.milliseconds(); }

    ChannelFactory& m_factory;
    std::list<std::unique_ptr<Transaction>> m_transactions;
    std::vector<Transaction*> m_queue; // in the order of priority
    std::list<std::unique_ptr<HTTPConnection>> m_connections;
    std::map<HTTPOrigin, Protocol> m_protocols;
    bool m_isDispatching { false };
    bool m_dispatchAgain { false };
};

} // namespace WebCore::SymbianNetwork
