/*
 * Copyright (C) 2026 The symbian-webkit authors.
 * SPDX-License-Identifier: BSD-2-Clause
 */
#pragma once

#include "SocketStreamHandle.h"
#include <WebCore/StorageSessionProvider.h>
#include <pal/SessionID.h>

namespace WebCore {

class SymbianSocketStream;

class SocketStreamHandleImpl final : public SocketStreamHandle {
public:
    static Ref<SocketStreamHandleImpl> create(const URL& url, SocketStreamHandleClient& client, PAL::SessionID, const String&, SourceApplicationAuditToken&&, const StorageSessionProvider* provider, bool)
    {
        // The Legacy API's insecure-certificate switch must not relax Symbian TLS.
        return adoptRef(*new SocketStreamHandleImpl(url, client, provider));
    }
    ~SocketStreamHandleImpl();
    static void setLegacyTLSEnabled(bool) { }
    size_t bufferedAmount() final { return m_bufferedAmount; }

    // SymbianSocketStream reports here on the main thread.
    void didOpen();
    void didSendData(size_t);
    void didReceiveData(std::span<const uint8_t>);
    void didFinish(int error);

private:
    SocketStreamHandleImpl(const URL&, SocketStreamHandleClient&, const StorageSessionProvider*);
    void platformSend(std::span<const uint8_t>, Function<void(bool)>&&) final;
    void platformSendHandshake(std::span<const uint8_t>, const std::optional<CookieRequestHeaderFieldProxy>&, Function<void(bool, bool)>&&) final;
    void platformClose() final;

    RefPtr<SymbianSocketStream> m_stream;
    size_t m_bufferedAmount { 0 };
    RefPtr<const StorageSessionProvider> m_storageSessionProvider;
    static constexpr size_t maxBufferSize = 16 * 1024 * 1024;
};

} // namespace WebCore
