/*
 * Copyright (C) 2026 The symbian-webkit authors.
 * SPDX-License-Identifier: BSD-2-Clause
 */

// A channel over a socket of the platform, with TLS and a proxy's tunnel.
// No Symbian or WTF header may appear here: host tests share it.
#pragma once

#include "SymbianHTTPPool.h"

struct tls_connection;

namespace WebCore::SymbianNetwork {

class SocketClient {
public:
    virtual void socketDidConnect() = 0;
    // Nothing means that the peer sends no more.
    virtual void socketDidReceive(size_t) = 0;
    virtual void socketDidSend() = 0;
    // After Socket::schedule().
    virtual void socketDidWake() = 0;
    virtual void socketDidFail(int error) = 0;

protected:
    ~SocketClient() = default;
};

// Finds the host and connects from its creation on, and calls its client only from the event loop.
class Socket {
public:
    virtual ~Socket() = default;
    virtual void receive(uint8_t*, size_t) = 0;
    virtual void send(const uint8_t*, size_t) = 0;
    virtual void schedule() = 0;
};

class SocketChannel final : public Channel, private SocketClient {
public:
    struct Options {
        std::string host;
        uint16_t port { 0 };
        bool isSecure { false };
        bool allowsHTTP2 { false };
        bool usesTunnel { false };
    };

    SocketChannel(const Options&, ChannelClient&);
    ~SocketChannel();

    SocketClient& socketClient() { return *this; }
    // False when memory lacks.
    bool start(std::unique_ptr<Socket>&&);
    bool isClosed() const { return !m_client; }

    // Channel
    void send(const uint8_t*, size_t) override;
    size_t unsentSize() const override { return m_sending.size() + m_unsent.size(); }
    void setReading(bool) override;

private:
    enum class State { Connecting, Tunnelling, Handshaking, Open };

    void socketDidConnect() override;
    void socketDidReceive(size_t) override;
    void socketDidSend() override;
    void socketDidWake() override { pump(); }
    void socketDidFail(int error) override { close(error); }

    void pump();
    bool advance();
    bool readTunnelResponse();
    void didOpen(bool usesHTTP2);
    void receive();
    void flush();
    void close(int error);
    static int errorFor(int tlsResult);
    static int sendRecords(void*, const uint8_t*, size_t);
    static int receiveRecords(void*, uint8_t*, size_t);

    Options m_options;
    ChannelClient* m_client;
    std::unique_ptr<Socket> m_socket;
    tls_connection* m_tls { nullptr };
    State m_state { State::Connecting };
    std::unique_ptr<uint8_t[]> m_received;
    size_t m_receivedOffset { 0 };
    size_t m_receivedSize { 0 };
    std::vector<uint8_t> m_sending; // The socket has it.
    std::vector<uint8_t> m_unsent;
    std::string m_tunnelResponse;
    bool m_isReceiving { false };
    bool m_didReceiveEnd { false };
    bool m_isReading { true };
    bool m_isPumping { false };
};

} // namespace WebCore::SymbianNetwork
