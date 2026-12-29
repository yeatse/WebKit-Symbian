/*
 * Copyright (C) 2026 The symbian-webkit authors.
 * SPDX-License-Identifier: BSD-2-Clause
 */
#include "SocketStreamHandleImplSymbian.h"
#include "SocketStreamHandleClient.h"
#include <WebCore/CookieRequestHeaderFieldProxy.h>
#include <WebCore/NetworkStorageSession.h>
#include <WebCore/ResourceError.h>
#include <WebCore/SocketStreamError.h>
#include <WebCore/SymbianNetworkNative.h>
#include <WebCore/SymbianNetworkThread.h>
#include <wtf/Deque.h>
#include <wtf/Function.h>
#include <wtf/MainThread.h>
#include <wtf/ThreadSafeRefCounted.h>
#include <wtf/text/MakeString.h>

namespace WebCore {

// The network thread's half of a stream; the handle belongs to the main thread.
class SymbianSocketStream final : public ThreadSafeRefCounted<SymbianSocketStream>, private SymbianNetwork::StreamClient {
public:
    static Ref<SymbianSocketStream> create(SocketStreamHandleImpl& handle) { return adoptRef(*new SymbianSocketStream(handle)); }

    void open(const URL& url)
    {
        bool isSecure = url.protocolIs("wss"_s) || url.protocolIs("https"_s);
        uint16_t port = url.port().value_or(isSecure ? 443 : 80);
        SymbianNetworkThread::dispatch([this, protectedThis = Ref { *this }, host = url.host().toString().latin1(), port, isSecure] {
            SymbianNetworkThread::whenConnected(false, [this, protectedThis = Ref { *this }, host, port, isSecure](int error) {
                if (m_isClosed)
                    return;
                if (!error)
                    m_stream = SymbianNetwork::openStream(host.data(), host.length(), port, isSecure, *this, error);
                if (m_stream)
                    m_protectedThis = this;
                else
                    report([error](auto& handle) { handle.didFinish(error); });
            });
        });
    }

    void send(std::span<const uint8_t> data)
    {
        SymbianNetworkThread::dispatch([this, protectedThis = Ref { *this }, data = Vector<uint8_t> { data }]() mutable {
            m_queue.append(WTF::move(data));
            if (m_stream && m_queue.size() == 1)
                sendNext();
        });
    }

    void close()
    {
        m_handle = nullptr;
        SymbianNetworkThread::dispatch([this, protectedThis = Ref { *this }] {
            m_isClosed = true;
            if (auto* stream = std::exchange(m_stream, nullptr))
                SymbianNetwork::closeStream(stream);
            m_queue.clear();
            m_protectedThis = nullptr;
        });
    }

private:
    explicit SymbianSocketStream(SocketStreamHandleImpl& handle)
        : m_handle(&handle)
    {
    }

    void report(Function<void(SocketStreamHandleImpl&)>&& task)
    {
        callOnMainThread([protectedThis = Ref { *this }, task = WTF::move(task)] {
            if (RefPtr handle = protectedThis->m_handle)
                task(*handle);
        });
    }

    void sendNext()
    {
        auto data = m_queue.first().span();
        SymbianNetwork::sendToStream(m_stream, data.data(), data.size());
    }

    void didOpen() final
    {
        report([](auto& handle) { handle.didOpen(); });
    }

    void didSendData() final
    {
        auto size = m_queue.takeFirst().size();
        report([size](auto& handle) { handle.didSendData(size); });
        if (!m_queue.isEmpty())
            sendNext();
    }

    void didReceiveData(const uint8_t* data, size_t size) final
    {
        report([data = Vector<uint8_t> { std::span { data, size } }](auto& handle) { handle.didReceiveData(data.span()); });
    }

    void didFinish(int error) final
    {
        RefPtr protectedThis = std::exchange(m_protectedThis, nullptr);
        m_stream = nullptr;
        m_queue.clear();
        report([error](auto& handle) { handle.didFinish(error); });
    }

    SocketStreamHandleImpl* m_handle; // Main thread only.

    RefPtr<SymbianSocketStream> m_protectedThis;
    SymbianNetwork::Stream* m_stream { nullptr };
    Deque<Vector<uint8_t>> m_queue;
    bool m_isClosed { false };
};

SocketStreamHandleImpl::SocketStreamHandleImpl(const URL& url, SocketStreamHandleClient& client, const StorageSessionProvider* provider)
    : SocketStreamHandle(url, client)
    , m_stream(SymbianSocketStream::create(*this))
    , m_storageSessionProvider(provider)
{
    m_stream->open(url);
}

SocketStreamHandleImpl::~SocketStreamHandleImpl()
{
    if (m_stream)
        m_stream->close();
}

void SocketStreamHandleImpl::platformSend(std::span<const uint8_t> data, Function<void(bool)>&& completion)
{
    if (m_state != Open || !m_stream || data.size() > maxBufferSize - m_bufferedAmount) {
        completion(false);
        return;
    }
    Ref protectedThis { *this };
    if (!data.empty()) {
        m_bufferedAmount += data.size();
        m_stream->send(data);
        m_client.didUpdateBufferedAmount(*this, m_bufferedAmount);
    }
    completion(true);
}

void SocketStreamHandleImpl::platformSendHandshake(std::span<const uint8_t> data, const std::optional<CookieRequestHeaderFieldProxy>& proxy, Function<void(bool, bool)>&& completion)
{
    bool secureCookiesAccessed = false;
    Vector<uint8_t> handshake;
    if (proxy) {
        auto* session = m_storageSessionProvider ? m_storageSessionProvider->storageSession() : nullptr;
        if (!session || data.size() < 2 || data[data.size() - 2] != '\r' || data.back() != '\n') {
            completion(false, false);
            return;
        }
        auto cookies = session->cookieRequestHeaderFieldValue(*proxy);
        secureCookiesAccessed = cookies.second;
        if (!cookies.first.isEmpty()) {
            handshake.append(data.first(data.size() - 2));
            auto header = makeString("Cookie: "_s, cookies.first, "\r\n\r\n"_s).utf8();
            handshake.append(byteCast<uint8_t>(header.span()));
            data = handshake.span();
        }
    }
    platformSend(data, [completion = WTF::move(completion), secureCookiesAccessed](bool result) mutable {
        completion(result, secureCookiesAccessed);
    });
}

void SocketStreamHandleImpl::platformClose()
{
    if (m_state == Closed)
        return;
    Ref protectedThis { *this };
    m_state = Closed;
    if (RefPtr stream = std::exchange(m_stream, nullptr))
        stream->close();
    m_bufferedAmount = 0;
    m_client.didCloseSocketStream(*this);
}

void SocketStreamHandleImpl::didOpen()
{
    if (m_state != Connecting)
        return;
    m_state = Open;
    m_client.didOpenSocketStream(*this);
}

void SocketStreamHandleImpl::didSendData(size_t length)
{
    RELEASE_ASSERT(length <= m_bufferedAmount);
    m_bufferedAmount -= length;
    m_client.didUpdateBufferedAmount(*this, m_bufferedAmount);
    if (!m_bufferedAmount && m_state == Closing)
        disconnect();
}

void SocketStreamHandleImpl::didReceiveData(std::span<const uint8_t> data)
{
    if (m_state != Closed)
        m_client.didReceiveSocketStreamData(*this, data);
}

void SocketStreamHandleImpl::didFinish(int error)
{
    if (m_state == Closed)
        return;
    if (error != SymbianNetwork::ErrorEndOfFile)
        m_client.didFailSocketStream(*this, SocketStreamError(error, m_url.string(), ResourceError(error, m_url).localizedDescription()));
    disconnect();
}

} // namespace WebCore
