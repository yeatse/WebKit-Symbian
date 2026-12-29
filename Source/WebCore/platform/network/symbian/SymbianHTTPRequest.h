/*
 * Copyright (C) 2026 The symbian-webkit authors.
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#if USE(SYMBIAN_HTTP)

#include "CurlDownloadBuffer.h"
#include "CurlFormDataStream.h"
#include "CurlMultipartHandle.h"
#include "CurlMultipartHandleClient.h"
#include "CurlResponse.h"
#include "ResourceRequest.h"
#include "SymbianHTTPCache.h"
#include "SymbianHTTPDecoder.h"
#include "SymbianNetworkNative.h"
#include "SynchronousLoaderClient.h"
#include <wtf/FileHandle.h>
#include <wtf/MonotonicTime.h>
#include <wtf/ThreadSafeRefCounted.h>

namespace WebCore {

class SymbianHTTPRequestClient;

// One HTTP exchange on the network thread, or one read of a local file.
class SymbianHTTPRequest final : public ThreadSafeRefCounted<SymbianHTTPRequest>, public CurlMultipartHandleClient, public CanMakeThreadSafeCheckedPtr<SymbianHTTPRequest>, private SymbianNetwork::TransactionClient {
    WTF_MAKE_TZONE_ALLOCATED(SymbianHTTPRequest);
    WTF_MAKE_NONCOPYABLE(SymbianHTTPRequest);
    WTF_OVERRIDE_DELETE_FOR_CHECKED_PTR(SymbianHTTPRequest);
public:
    static Ref<SymbianHTTPRequest> create(const ResourceRequest& request, SymbianHTTPRequestClient& client)
    {
        return adoptRef(*new SymbianHTTPRequest(request, client));
    }
    ~SymbianHTTPRequest();

    // Main thread. Configure the request before resume().
    void setUserPass(const String& user, const String& password);
    // Answers this WWW-Authenticate value without waiting for the server's.
    void setAuthenticationChallenge(const String& challenge, unsigned nonceCount);
    void setMessageQueue(RefPtr<SynchronousLoaderMessageQueue>&& queue) { m_messageQueue = WTF::move(queue); }
    // Zero preserves the normal resource-loading behavior.
    void setDownloadBufferLimit(size_t limit) { RELEASE_ASSERT(m_downloadBuffer.setLimit(limit)); }

    void resume();
    void cancel();
    void setDefersLoading(bool);
    void completeDidReceiveResponse();

    const ResourceRequest& resourceRequest() const LIFETIME_BOUND { return m_request; }
    const String& user() const LIFETIME_BOUND { return m_user; }
    const String& password() const LIFETIME_BOUND { return m_password; }
    const String& authenticationChallenge() const LIFETIME_BOUND { return m_authenticationChallenge; }

private:
    struct PreparedRequest;
    enum class Delivery { Delivered, Paused, Failed };

    SymbianHTTPRequest(const ResourceRequest&, SymbianHTTPRequestClient&);

    // CheckedPtr interface
    uint32_t checkedPtrCount() const final { return CanMakeThreadSafeCheckedPtr::checkedPtrCount(); }
    uint32_t checkedPtrCountWithoutThreadCheck() const final { return CanMakeThreadSafeCheckedPtr::checkedPtrCountWithoutThreadCheck(); }
    void incrementCheckedPtrCount() const final { CanMakeThreadSafeCheckedPtr::incrementCheckedPtrCount(); }
    void decrementCheckedPtrCount() const final { CanMakeThreadSafeCheckedPtr::decrementCheckedPtrCount(); }
    void setDidBeginCheckedPtrDeletion() final { CanMakeThreadSafeCheckedPtr::setDidBeginCheckedPtrDeletion(); }

    PreparedRequest prepareRequest();
    std::optional<SymbianHTTPCache::Key> cacheKey(const PreparedRequest&) const;
    void callClient(Function<void(SymbianHTTPRequest&, SymbianHTTPRequestClient&)>&&);
    void runOnMainThread(Function<void()>&&);
    void didConsumeDownloadData(size_t);

    // The network thread from here on.
    void startWhenConnected(PreparedRequest&&);
    void start(PreparedRequest&&);
    void start(PreparedRequest&&, std::unique_ptr<SymbianHTTPCache::Entry>&&);
    void respondFromCache();
    void deliverCachedBody();
    void cacheIfPossible();
    void didReceiveResponse();
    void continueDelivery();
    Delivery deliver(std::span<const uint8_t>);
    void completeIfPossible();
    void complete();
    void fail(int error);

    // SymbianNetwork::TransactionClient
    void didReceiveStatus(int status, int majorVersion, int minorVersion, const char* reason, size_t) final;
    void didReceiveHeader(const char* name, size_t, const char* value, size_t) final;
    void didReceiveAllHeaders() final;
    SymbianNetwork::DataResult didReceiveData(const uint8_t*, size_t) final;
    int readBody(uint8_t*, size_t) final;
    bool rewindBody() final;
    void didFinish(int error) final;

    // CurlMultipartHandleClient
    void didReceiveHeaderFromMultipart(Vector<String>&&) final;
    void didReceiveDataFromMultipart(std::span<const uint8_t>) final;
    void didCompleteFromMultipart() final;

    // The file queue.
    void openFile();
    void readFile();

    // Main thread.
    SymbianHTTPRequestClient* m_client;
    ResourceRequest m_request;
    String m_user;
    String m_password;
    String m_authenticationChallenge;
    unsigned m_nonceCount { 1 };
    RefPtr<SynchronousLoaderMessageQueue> m_messageQueue;
    bool m_didStart { false };

    std::atomic<bool> m_isCancelled { false };
    std::atomic<bool> m_defersLoading { false };
    CurlDownloadBuffer m_downloadBuffer;

    // Set before the request leaves the main thread.
    std::optional<SymbianHTTPCache::Key> m_cacheKey;
    ResourceRequestCachePolicy m_cachePolicy { ResourceRequestCachePolicy::UseProtocolCachePolicy };

    // The network thread, or the file queue for a local file.
    URL m_url;
    RefPtr<SymbianHTTPRequest> m_protectedThis;
    SymbianNetwork::Transaction* m_transaction { nullptr };
    CurlFormDataStream m_formDataStream;
    unsigned long long m_bodySize { 0 };
    CurlResponse m_response;
    String m_contentEncoding;
    std::unique_ptr<SymbianHTTPDecoder> m_decoder;
    std::unique_ptr<CurlMultipartHandle> m_multipartHandle;
    Vector<uint8_t> m_decodedData;
    size_t m_partOffset { 0 };
    std::optional<int> m_result;
    int m_abortError { 0 };
    uint64_t m_receivedSize { 0 };
    uint64_t m_deliveredSize { 0 };
    MonotonicTime m_startTime;
    FileSystem::FileHandle m_file;
    SymbianHTTPCache::HeaderList m_requestHeaders;
    // What the cache has, then what it is to keep.
    std::unique_ptr<SymbianHTTPCache::Entry> m_cachedEntry;
    std::unique_ptr<SymbianHTTPCache::Entry> m_newEntry;
    SharedBufferBuilder m_newBody;
    size_t m_cachedBodyOffset { 0 };
    bool m_respondsFromCache { false };
    bool m_isFramed { false };
    bool m_didReceiveResponse { false };
    bool m_mayDeliver { false };
    bool m_isComplete { false };
};

} // namespace WebCore

#endif
