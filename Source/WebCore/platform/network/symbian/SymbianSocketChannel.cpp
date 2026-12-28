/*
 * Copyright (C) 2026 The symbian-webkit authors.
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include "SymbianSocketChannel.h"

#include <algorithm>
#include <cstring>
#include <new>
#include <tls_client.h>

namespace WebCore::SymbianNetwork {

static constexpr size_t receiveBufferSize = 32 * 1024;
static constexpr size_t recordSize = 16 * 1024;
static constexpr size_t maximumTunnelResponseSize = 16 * 1024;

// One thread, and no reader keeps what it is given.
static uint8_t s_record[recordSize];

SocketChannel::SocketChannel(const Options& options, ChannelClient& client)
    : m_options(options)
    , m_client(&client)
{
}

SocketChannel::~SocketChannel()
{
    m_socket = nullptr;
    tls_close(m_tls);
}

bool SocketChannel::start(std::unique_ptr<Socket>&& socket)
{
    m_socket = std::move(socket);
    m_received.reset(new (std::nothrow) uint8_t[receiveBufferSize]);
    if (!m_received)
        return false;
    if (!m_options.isSecure)
        return true;
    static constexpr tls_transport transport { sendRecords, receiveRecords };
    m_tls = tls_open(m_options.host.c_str(), m_options.port, m_options.allowsHTTP2, &transport, this);
    return m_tls;
}

void SocketChannel::send(const uint8_t* data, size_t size)
{
    if (!m_client)
        return;
    if (!m_tls || m_state != State::Open)
        m_unsent.insert(m_unsent.end(), data, data + size);
    else {
        while (size) {
            int length = tls_write(m_tls, data, size);
            if (length <= 0) {
                // The caller may not expect its end now; reading tells it.
                m_didReceiveEnd = true;
                m_receivedSize = m_receivedOffset = 0;
                m_socket->schedule();
                return;
            }
            data += length;
            size -= length;
        }
    }
    flush();
}

void SocketChannel::setReading(bool reading)
{
    if (m_isReading == reading)
        return;
    m_isReading = reading;
    if (reading && m_client && !m_isPumping)
        m_socket->schedule();
}

void SocketChannel::socketDidConnect()
{
    if (!m_client)
        return;
    if (m_options.usesTunnel) {
        m_state = State::Tunnelling;
        std::string target = (m_options.host.find(':') == std::string::npos ? m_options.host : '[' + m_options.host + ']') + ':' + std::to_string(m_options.port);
        std::string request = "CONNECT " + target + " HTTP/1.1\r\nHost: " + target + "\r\n\r\n";
        m_unsent.assign(request.begin(), request.end());
        flush();
    } else if (m_tls)
        m_state = State::Handshaking;
    else
        didOpen(false);
    pump();
}

void SocketChannel::socketDidReceive(size_t size)
{
    m_isReceiving = false;
    m_receivedOffset = 0;
    m_receivedSize = size;
    if (!size)
        m_didReceiveEnd = true;
    pump();
}

void SocketChannel::socketDidSend()
{
    m_sending.clear();
    flush();
    if (m_sending.empty() && m_state == State::Open && m_client)
        m_client->channelDidSend();
}

void SocketChannel::pump()
{
    if (m_isPumping)
        return;
    m_isPumping = true;
    while (m_client && m_isReading && advance()) { }
    m_isPumping = false;
    if (m_client && m_isReading && m_state != State::Connecting)
        receive();
}

// False when more has to arrive first.
bool SocketChannel::advance()
{
    switch (m_state) {
    case State::Connecting:
        return false;
    case State::Tunnelling:
        return readTunnelResponse();
    case State::Handshaking: {
        int result = tls_handshake(m_tls);
        if (result == TLS_OK)
            didOpen(tls_uses_http2(m_tls));
        else if (result != TLS_AGAIN)
            close(errorFor(result));
        return result == TLS_OK || m_receivedOffset < m_receivedSize;
    }
    case State::Open:
        break;
    }
    if (m_tls) {
        int length = tls_read(m_tls, s_record, sizeof(s_record));
        if (length > 0)
            m_client->channelDidReceive(s_record, length);
        else if (length != TLS_AGAIN)
            close(errorFor(length));
        // The library may want another call after a message of its own.
        return length > 0 || m_receivedOffset < m_receivedSize;
    }
    if (m_receivedOffset < m_receivedSize) {
        auto offset = std::exchange(m_receivedOffset, m_receivedSize);
        m_client->channelDidReceive(m_received.get() + offset, m_receivedSize - offset);
        return true;
    }
    if (m_didReceiveEnd)
        close(ErrorEndOfFile);
    return false;
}

bool SocketChannel::readTunnelResponse()
{
    while (m_receivedOffset < m_receivedSize) {
        m_tunnelResponse += static_cast<char>(m_received[m_receivedOffset++]);
        if (!m_tunnelResponse.ends_with("\r\n\r\n") && !m_tunnelResponse.ends_with("\n\n"))
            continue;
        auto space = m_tunnelResponse.find(' ');
        if (space == std::string::npos || m_tunnelResponse[space + 1] != '2') {
            close(ErrorCouldNotConnect);
            return false;
        }
        m_tunnelResponse = { };
        m_state = State::Handshaking;
        if (!m_tls)
            didOpen(false);
        return true;
    }
    if (m_didReceiveEnd || m_tunnelResponse.size() > maximumTunnelResponseSize)
        close(ErrorCouldNotConnect);
    return false;
}

void SocketChannel::didOpen(bool usesHTTP2)
{
    m_state = State::Open;
    m_client->channelDidOpen(usesHTTP2);
}

void SocketChannel::receive()
{
    if (m_isReceiving || m_didReceiveEnd || m_receivedOffset < m_receivedSize)
        return;
    m_isReceiving = true;
    m_socket->receive(m_received.get(), receiveBufferSize);
}

void SocketChannel::flush()
{
    if (!m_client || m_unsent.empty() || !m_sending.empty() || m_state == State::Connecting)
        return;
    std::swap(m_sending, m_unsent);
    m_socket->send(m_sending.data(), m_sending.size());
}

void SocketChannel::close(int error)
{
    // Its caller may be the socket, which lives until the channel goes.
    if (auto* client = std::exchange(m_client, nullptr))
        client->channelDidClose(error);
}

int SocketChannel::errorFor(int result)
{
    switch (result) {
    case TLS_CLOSED:
        return ErrorEndOfFile;
    case TLS_TRUNCATED:
        return ErrorDisconnected;
    case TLS_BAD_CERTIFICATE:
        return ErrorInvalidCertificate;
    case TLS_NO_MEMORY:
        return ErrorNoMemory;
    }
    return ErrorSecureConnectionFailed;
}

int SocketChannel::sendRecords(void* context, const uint8_t* data, size_t size)
{
    auto& self = *static_cast<SocketChannel*>(context);
    self.m_unsent.insert(self.m_unsent.end(), data, data + size);
    if (self.m_state == State::Handshaking)
        self.flush();
    return static_cast<int>(size);
}

int SocketChannel::receiveRecords(void* context, uint8_t* data, size_t size)
{
    auto& self = *static_cast<SocketChannel*>(context);
    size = std::min(size, self.m_receivedSize - self.m_receivedOffset);
    if (!size)
        return self.m_didReceiveEnd ? TLS_TRUNCATED : TLS_AGAIN;
    memcpy(data, self.m_received.get() + self.m_receivedOffset, size);
    self.m_receivedOffset += size;
    return static_cast<int>(size);
}

} // namespace WebCore::SymbianNetwork
