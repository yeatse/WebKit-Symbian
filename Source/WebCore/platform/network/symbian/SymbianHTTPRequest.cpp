/*
 * Copyright (C) 2026 The symbian-webkit authors.
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include "config.h"
#include "SymbianHTTPRequest.h"

#if USE(SYMBIAN_HTTP)

#include "HTTPParsers.h"
#include "MIMETypeRegistry.h"
#include "ResourceError.h"
#include "SharedBuffer.h"
#include "SymbianHTTPAuthentication.h"
#include "SymbianHTTPRequestClient.h"
#include "SymbianNetworkThread.h"
#include <wtf/Language.h>
#include <wtf/MainThread.h>
#include <wtf/TZoneMallocInlines.h>
#include <wtf/WorkQueue.h>
#include <wtf/symbian/MainThreadProfile.h>
#include <wtf/text/MakeString.h>

namespace WebCore {

using namespace SymbianNetwork;

WTF_MAKE_TZONE_ALLOCATED_IMPL(SymbianHTTPRequest);

static constexpr int defaultTimeoutSeconds = 60;
static constexpr size_t fileChunkSize = 64 * 1024;

static WorkQueue& fileQueue()
{
    static NeverDestroyed<Ref<WorkQueue>> queue = WorkQueue::create("LocalFiles"_s);
    return queue.get();
}

struct SymbianHTTPRequest::PreparedRequest {
    CString method;
    CString url;
    Vector<std::pair<CString, CString>> headers;
    bool hasBody { false };
    int timeoutSeconds { 0 };
    int priority { 3 };
};

SymbianHTTPRequest::SymbianHTTPRequest(const ResourceRequest& request, SymbianHTTPRequestClient& client)
    : m_client(&client)
    , m_request(request.isolatedCopy())
    , m_url(m_request.url().isolatedCopy())
    , m_formDataStream(m_request.httpBody())
{
    ASSERT(isMainThread());
}

SymbianHTTPRequest::~SymbianHTTPRequest()
{
    ASSERT(!m_transaction);
}

void SymbianHTTPRequest::setUserPass(const String& user, const String& password)
{
    m_user = user;
    m_password = password;
}

void SymbianHTTPRequest::setAuthenticationChallenge(const String& challenge, unsigned nonceCount)
{
    m_authenticationChallenge = challenge;
    m_nonceCount = nonceCount;
}

// SymbianHTTPPool frames the message and names the host itself.
static bool isSetByPool(const String& name)
{
    return equalLettersIgnoringASCIICase(name, "host"_s)
        || equalLettersIgnoringASCIICase(name, "connection"_s)
        || equalLettersIgnoringASCIICase(name, "content-length"_s)
        || equalLettersIgnoringASCIICase(name, "transfer-encoding"_s)
        || equalLettersIgnoringASCIICase(name, "expect"_s);
}

// As in RFC 9218, where 3 is the default.
static int urgency(ResourceLoadPriority priority)
{
    switch (priority) {
    case ResourceLoadPriority::VeryHigh:
        return 1;
    case ResourceLoadPriority::High:
        return 2;
    case ResourceLoadPriority::Medium:
        return 3;
    case ResourceLoadPriority::Low:
        return 4;
    case ResourceLoadPriority::VeryLow:
        return 5;
    }
    return 3;
}

auto SymbianHTTPRequest::prepareRequest() -> PreparedRequest
{
    PreparedRequest prepared;
    const auto& method = m_request.httpMethod();
    prepared.method = method.latin1();

    URL url = m_request.url();
    url.removeFragmentIdentifier();
    url.removeCredentials();
    prepared.url = url.string().latin1();

    // Servers do not expect a body with these methods.
    bool forbidsBody = method == "GET"_s || method == "HEAD"_s || method == "OPTIONS"_s || method == "TRACE"_s;
    m_bodySize = forbidsBody ? 0 : m_formDataStream.totalSize();
    prepared.hasBody = m_bodySize || method == "POST"_s || method == "PUT"_s || method == "PATCH"_s;

    auto headers = m_request.httpHeaderFields();
    for (const auto& language : userPreferredLanguages())
        headers.add(HTTPHeaderName::AcceptLanguage, language);
    if (!headers.contains(HTTPHeaderName::AcceptEncoding))
        headers.set(HTTPHeaderName::AcceptEncoding, headers.contains(HTTPHeaderName::Range) ? "identity"_s : SymbianHTTPDecoder::acceptEncoding);
    if (m_bodySize && !headers.contains(HTTPHeaderName::ContentType))
        headers.set(HTTPHeaderName::ContentType, "application/octet-stream"_s);
    if (!m_authenticationChallenge.isNull() && (!m_user.isEmpty() || !m_password.isEmpty())) {
        auto authorization = SymbianHTTPAuthentication::authorization(m_authenticationChallenge, m_user, m_password, method, url, m_nonceCount);
        if (!authorization.isNull())
            headers.set(HTTPHeaderName::Authorization, authorization);
    }
    for (auto& header : headers) {
        if (!isSetByPool(header.key))
            prepared.headers.append({ header.key.latin1(), header.value.latin1() });
    }

    double timeout = m_request.timeoutInterval() ? m_request.timeoutInterval() : m_request.defaultTimeoutInterval();
    prepared.timeoutSeconds = timeout > 0 ? clampTo<int>(std::ceil(timeout), 1, 24 * 60 * 60) : defaultTimeoutSeconds;
    prepared.priority = urgency(m_request.priority());
    return prepared;
}

std::optional<SymbianHTTPCache::Key> SymbianHTTPRequest::cacheKey(const PreparedRequest& prepared) const
{
    if (m_cachePolicy == ResourceRequestCachePolicy::DoNotUseAnyCache || m_downloadBuffer.limit())
        return std::nullopt;
    for (auto& header : prepared.headers) {
        auto name = StringView { header.first.span() };
        if (equalLettersIgnoringASCIICase(name, "range"_s) || equalLettersIgnoringASCIICase(name, "authorization"_s))
            return std::nullopt;
    }
    return SymbianHTTPCache::keyFor(m_request);
}

void SymbianHTTPRequest::resume()
{
    ASSERT(isMainThread());
    if (m_didStart)
        return;
    m_didStart = true;
    if (m_url.protocolIsFile()) {
        fileQueue().dispatch([protectedThis = Ref { *this }] {
            protectedThis->openFile();
        });
        return;
    }
    auto prepared = prepareRequest();
    m_cachePolicy = m_request.cachePolicy();
    if (m_request.httpMethod() == "GET"_s) {
        m_cacheKey = cacheKey(prepared);
        bool mayUseCache = m_cacheKey && m_cachePolicy != ResourceRequestCachePolicy::ReloadIgnoringCacheData && !m_request.isConditional();
        if (mayUseCache && SymbianHTTPCache::mayContain(*m_cacheKey)) {
            SymbianHTTPCache::lookup(*m_cacheKey, [protectedThis = Ref { *this }, prepared = WTF::move(prepared)](auto&& entry) mutable {
                SymbianNetworkThread::dispatch([protectedThis = WTF::move(protectedThis), prepared = WTF::move(prepared), entry = WTF::move(entry)]() mutable {
                    protectedThis->start(WTF::move(prepared), WTF::move(entry));
                });
            });
            return;
        }
    } else if (m_request.httpMethod() != "HEAD"_s && m_request.httpMethod() != "OPTIONS"_s)
        SymbianHTTPCache::remove(SymbianHTTPCache::keyFor(m_request));
    SymbianNetworkThread::dispatch([protectedThis = Ref { *this }, prepared = WTF::move(prepared)]() mutable {
        protectedThis->startWhenConnected(WTF::move(prepared));
    });
}

void SymbianHTTPRequest::cancel()
{
    ASSERT(isMainThread());
    m_client = nullptr;
    if (m_isCancelled.exchange(true) || !m_didStart || m_url.protocolIsFile())
        return;
    SymbianNetworkThread::dispatch([protectedThis = Ref { *this }] {
        auto& request = protectedThis.get();
        if (auto* transaction = std::exchange(request.m_transaction, nullptr))
            cancelTransaction(transaction);
        request.m_protectedThis = nullptr;
        request.m_formDataStream.clean();
        request.m_multipartHandle = nullptr;
        request.m_decoder = nullptr;
    });
}

void SymbianHTTPRequest::setDefersLoading(bool defers)
{
    ASSERT(isMainThread());
    if (m_defersLoading.exchange(defers) == defers || defers || !m_didStart || m_url.protocolIsFile())
        return;
    SymbianNetworkThread::dispatch([protectedThis = Ref { *this }] {
        protectedThis->continueDelivery();
    });
}

void SymbianHTTPRequest::completeDidReceiveResponse()
{
    ASSERT(isMainThread());
    if (m_isCancelled)
        return;
    if (m_url.protocolIsFile()) {
        fileQueue().dispatch([protectedThis = Ref { *this }] {
            protectedThis->readFile();
        });
        return;
    }
    SymbianNetworkThread::dispatch([protectedThis = Ref { *this }] {
        auto& request = protectedThis.get();
        if (request.m_isCancelled)
            return;
        // A multipart response reports each part after the response itself.
        if (std::exchange(request.m_mayDeliver, true) && request.m_multipartHandle)
            request.m_multipartHandle->completeHeaderProcessing();
        request.continueDelivery();
        request.completeIfPossible();
    });
}

void SymbianHTTPRequest::callClient(Function<void(SymbianHTTPRequest&, SymbianHTTPRequestClient&)>&& task)
{
    runOnMainThread([protectedThis = Ref { *this }, task = WTF::move(task)]() mutable {
        if (RefPtr client = protectedThis->m_client)
            task(protectedThis, *client);
    });
}

void SymbianHTTPRequest::runOnMainThread(Function<void()>&& task)
{
    if (WTF::MainThreadProfile::enabled()) {
        task = [task = WTF::move(task)] {
            WTF::MainThreadProfile::Scope profileScope(WTF::MainThreadProfile::Category::Network);
            task();
        };
    }
    if (m_messageQueue) {
        m_messageQueue->append(makeUnique<Function<void()>>(WTF::move(task)));
        return;
    }
    ensureOnMainThread(WTF::move(task));
}

void SymbianHTTPRequest::didConsumeDownloadData(size_t size)
{
    RELEASE_ASSERT(m_downloadBuffer.release(size));
    SymbianNetworkThread::dispatch([protectedThis = Ref { *this }] {
        protectedThis->continueDelivery();
    });
}

void SymbianHTTPRequest::start(PreparedRequest&& prepared, std::unique_ptr<SymbianHTTPCache::Entry>&& entry)
{
    if (m_isCancelled)
        return;
    if (entry) {
        bool matches = entry->matches(prepared.headers);
        bool allowsOld = m_cachePolicy == ResourceRequestCachePolicy::ReturnCacheDataElseLoad || m_cachePolicy == ResourceRequestCachePolicy::ReturnCacheDataDontLoad;
        bool isFresh = m_cachePolicy != ResourceRequestCachePolicy::RefreshAnyCacheData && WallTime::now() < entry->expiry;
        if (matches && (allowsOld || isFresh)) {
            m_startTime = MonotonicTime::now();
            m_cachedEntry = WTF::move(entry);
            respondFromCache();
            return;
        }
        auto tag = entry->header("etag"_s);
        auto lastModified = matches ? entry->header("last-modified"_s) : String();
        if (!tag.isEmpty())
            prepared.headers.append({ "If-None-Match"_span, tag.latin1() });
        if (!lastModified.isEmpty())
            prepared.headers.append({ "If-Modified-Since"_span, lastModified.latin1() });
        if (!tag.isEmpty() || !lastModified.isEmpty())
            m_cachedEntry = WTF::move(entry);
    }
    startWhenConnected(WTF::move(prepared));
}

void SymbianHTTPRequest::startWhenConnected(PreparedRequest&& prepared)
{
    // The main thread, which starts the connection, waits for a synchronous load.
    if (m_messageQueue) {
        start(WTF::move(prepared));
        return;
    }
    bool isUserRequest = m_request.requester() == ResourceRequestRequester::Main;
    SymbianNetworkThread::whenConnected(isUserRequest, [protectedThis = Ref { *this }, prepared = WTF::move(prepared)](int error) mutable {
        if (protectedThis->m_isCancelled)
            return;
        if (error)
            protectedThis->fail(error);
        else
            protectedThis->start(WTF::move(prepared));
    });
}

void SymbianHTTPRequest::respondFromCache()
{
    m_respondsFromCache = true;
    if (m_cachedEntry->hasOldHeaders) {
        m_cachedEntry->headers.removeAllMatching([](auto& header) {
            return startsWithLettersIgnoringASCIICase(header, "date:"_s) || startsWithLettersIgnoringASCIICase(header, "age:"_s);
        });
        m_cachedEntry->headers.append(makeString("Age: "_s, std::max<int64_t>(0, (WallTime::now() - m_cachedEntry->birth).secondsAs<int64_t>())));
    }
    m_response = { };
    m_response.url = m_url.isolatedCopy();
    m_response.statusCode = m_cachedEntry->statusCode;
    m_response.httpVersion = 11;
    m_response.headers = WTF::move(m_cachedEntry->headers);
    m_response.expectedContentLength = m_cachedEntry->body->size();
    didReceiveResponse();
}

void SymbianHTTPRequest::deliverCachedBody()
{
    if (!m_mayDeliver || m_isComplete || m_isCancelled)
        return;
    Ref body = m_cachedEntry->body->makeContiguous();
    if (!m_downloadBuffer.limit() && !body->isEmpty()) {
        m_deliveredSize = body->size();
        callClient([body](auto& request, auto& client) mutable {
            client.httpDidReceiveData(request, WTF::move(body));
        });
    } else {
        while (m_cachedBodyOffset < body->size()) {
            auto chunk = body->span().subspan(m_cachedBodyOffset);
            chunk = chunk.first(std::min(chunk.size(), SymbianHTTPDecoder::maximumChunkSize));
            switch (deliver(chunk)) {
            case Delivery::Paused:
                return;
            case Delivery::Failed:
                fail(ErrorCorrupt);
                return;
            case Delivery::Delivered:
                m_cachedBodyOffset += chunk.size();
            }
        }
    }
    complete();
}

void SymbianHTTPRequest::start(PreparedRequest&& prepared)
{
    if (m_isCancelled)
        return;
    m_startTime = MonotonicTime::now();
    SymbianHTTPCache::didUseNetwork();

    auto headers = prepared.headers.map([](auto& header) {
        return Header { header.first.data(), header.first.length(), header.second.data(), header.second.length() };
    });
    Request request { };
    request.method = prepared.method.data();
    request.methodLength = prepared.method.length();
    request.url = prepared.url.data();
    request.urlLength = prepared.url.length();
    request.headers = headers.span().data();
    request.headerCount = headers.size();
    request.hasBody = prepared.hasBody;
    request.bodySize = m_bodySize;
    request.timeoutSeconds = prepared.timeoutSeconds;
    request.priority = prepared.priority;

    int error = 0;
    m_transaction = startTransaction(request, *this, error);
    if (m_transaction)
        m_protectedThis = this;
    else
        fail(error);
    m_requestHeaders = WTF::move(prepared.headers);
}

void SymbianHTTPRequest::continueDelivery()
{
    if (m_respondsFromCache)
        deliverCachedBody();
    else if (m_transaction && !m_isCancelled)
        resumeTransaction(m_transaction);
}

void SymbianHTTPRequest::didReceiveStatus(int status, int majorVersion, int minorVersion, const char* reason, size_t reasonLength)
{
    m_response = { };
    m_contentEncoding = { };
    m_response.url = m_url.isolatedCopy();
    m_response.statusCode = status;
    m_response.httpVersion = majorVersion * 10 + minorVersion;
    m_response.headers.append(makeString("HTTP/"_s, majorVersion, '.', minorVersion, ' ', status, ' ', byteCast<Latin1Character>(std::span { reason, reasonLength })));
}

void SymbianHTTPRequest::didReceiveHeader(const char* name, size_t nameLength, const char* value, size_t valueLength)
{
    m_response.headers.append(makeString(byteCast<Latin1Character>(std::span { name, nameLength }), ": "_s, byteCast<Latin1Character>(std::span { value, valueLength })));
}

void SymbianHTTPRequest::didReceiveAllHeaders()
{
    if (m_isCancelled)
        return;
    SymbianHTTPCache::didUseNetwork();
    if (m_cachedEntry && m_response.statusCode == 304) {
        m_cachedEntry->revalidate(m_response);
        SymbianHTTPCache::didRevalidate(*m_cacheKey, *m_cachedEntry);
        respondFromCache();
        return;
    }
    m_cachedEntry = nullptr;
    bool isTransferEncoded = false;
    std::optional<long long> contentLength;
    StringBuilder challenge;
    for (const auto& header : m_response.headers) {
        auto separator = header.find(':');
        if (separator == notFound)
            continue;
        auto name = StringView { header }.left(separator);
        auto value = StringView { header }.substring(separator + 1).trim(deprecatedIsSpaceOrNewline);
        if (equalLettersIgnoringASCIICase(name, "transfer-encoding"_s))
            isTransferEncoded = true;
        else if (equalLettersIgnoringASCIICase(name, "content-length"_s) && !contentLength) {
            if (auto length = parseContentLength(value))
                contentLength = *length;
        } else if (equalLettersIgnoringASCIICase(name, "content-encoding"_s))
            m_contentEncoding = value.toString();
        else if (equalLettersIgnoringASCIICase(name, "www-authenticate"_s))
            challenge.append(challenge.isEmpty() ? ""_s : ", "_s, value);
    }
    // Transfer coding frames the message independently of Content-Length.
    if (contentLength && !isTransferEncoded)
        m_response.expectedContentLength = *contentLength;
    m_isFramed = contentLength || isTransferEncoded;
    if (m_response.statusCode == 401)
        m_response.availableHttpAuth = SymbianHTTPAuthentication::schemes(challenge.toString());

    m_decoder = SymbianHTTPDecoder::create(m_contentEncoding);
    m_multipartHandle = CurlMultipartHandle::createIfNeeded(*this, m_response);
    if (m_cacheKey && !m_multipartHandle)
        m_newEntry = SymbianHTTPCache::entryFor(m_response, m_requestHeaders);
    // The client leaves a redirect without waiting for its end.
    if (m_newEntry && m_newEntry->statusCode >= 300)
        SymbianHTTPCache::store(*m_cacheKey, WTF::move(m_newEntry));
    didReceiveResponse();
}

void SymbianHTTPRequest::didReceiveResponse()
{
    auto& metrics = m_response.networkLoadMetrics;
    metrics.fetchStart = m_startTime;
    metrics.requestStart = m_startTime;
    metrics.responseStart = MonotonicTime::now();
    metrics.protocol = m_response.httpVersion == 10 ? "http/1.0"_s : "http/1.1"_s;

    m_didReceiveResponse = true;
    callClient([response = m_response.isolatedCopy()](auto& request, auto& client) mutable {
        client.httpDidReceiveResponse(request, WTF::move(response));
    });
}

DataResult SymbianHTTPRequest::didReceiveData(const uint8_t* data, size_t size)
{
    if (m_isCancelled)
        return DataResult::Abort;
    if (!m_mayDeliver || m_defersLoading)
        return DataResult::Hold;

    if (!m_decoder) {
        switch (deliver({ data, size })) {
        case Delivery::Paused:
            return DataResult::Hold;
        case Delivery::Failed:
            m_abortError = ErrorCorrupt;
            return DataResult::Abort;
        case Delivery::Delivered:
            break;
        }
        m_receivedSize += size;
        return DataResult::Consumed;
    }

    // A held part comes back whole, so remember how far it was decoded.
    auto input = std::span { data, size }.subspan(m_partOffset);
    while (true) {
        if (!m_decodedData.isEmpty()) {
            auto delivery = deliver(m_decodedData.span());
            if (delivery == Delivery::Paused) {
                m_partOffset = size - input.size();
                return DataResult::Hold;
            }
            m_decodedData.shrink(0);
            if (delivery == Delivery::Failed) {
                m_abortError = ErrorCorrupt;
                return DataResult::Abort;
            }
        }
        if (input.empty() && !m_decoder->hasMoreOutput())
            break;
        if (!m_decoder->decode(input, m_decodedData)) {
            m_abortError = ErrorCorrupt;
            return DataResult::Abort;
        }
    }
    m_partOffset = 0;
    m_receivedSize += size;
    return DataResult::Consumed;
}

auto SymbianHTTPRequest::deliver(std::span<const uint8_t> data) -> Delivery
{
    auto size = data.size();
    if (m_multipartHandle) {
        if (m_downloadBuffer.limit())
            return Delivery::Failed;
        m_deliveredSize += size;
        m_multipartHandle->didReceiveMessage(data);
        return m_multipartHandle->hasError() ? Delivery::Failed : Delivery::Delivered;
    }

    switch (m_downloadBuffer.reserve(size)) {
    case CurlDownloadBuffer::Reservation::Paused:
        return Delivery::Paused;
    case CurlDownloadBuffer::Reservation::TooLarge:
        return Delivery::Failed;
    case CurlDownloadBuffer::Reservation::Disabled:
        m_deliveredSize += size;
        {
            Ref buffer = SharedBuffer::create(data);
            if (m_newEntry && m_deliveredSize <= SymbianHTTPCache::maximumBodySize)
                m_newBody.append(buffer.get());
            else if (m_newEntry) {
                m_newEntry = nullptr;
                m_newBody.reset();
            }
            callClient([buffer = WTF::move(buffer)](auto& request, auto& client) mutable {
                client.httpDidReceiveData(request, WTF::move(buffer));
            });
        }
        return Delivery::Delivered;
    case CurlDownloadBuffer::Reservation::Accepted:
        m_newEntry = nullptr;
        m_newBody.reset();
        break;
    }
    m_deliveredSize += size;
    runOnMainThread([protectedThis = Ref { *this }, buffer = RefPtr<SharedBuffer> { SharedBuffer::create(data) }, size]() mutable {
        CompletionHandler<void()> consumed = [protectedThis, size] {
            protectedThis->didConsumeDownloadData(size);
        };
        if (RefPtr client = protectedThis->m_client) {
            client->httpDidReceiveDownloadData(protectedThis, buffer.releaseNonNull(), WTF::move(consumed));
            return;
        }
        // Drop the buffer before returning its budget.
        buffer = nullptr;
        consumed();
    });
    return Delivery::Delivered;
}

int SymbianHTTPRequest::readBody(uint8_t* buffer, size_t size)
{
    auto length = m_formDataStream.read(byteCast<char>(buffer), size);
    if (!length)
        return ErrorNotFound;
    callClient([sent = m_formDataStream.totalReadSize(), total = m_bodySize](auto& request, auto& client) {
        client.httpDidSendData(request, sent, total);
    });
    return static_cast<int>(*length);
}

bool SymbianHTTPRequest::rewindBody()
{
    m_formDataStream.rewind();
    return true;
}

void SymbianHTTPRequest::didFinish(int error)
{
    RefPtr protectedThis = std::exchange(m_protectedThis, nullptr);
    m_transaction = nullptr;
    if (m_isCancelled || m_respondsFromCache)
        return;
    SymbianHTTPCache::didUseNetwork();
    m_result = std::exchange(m_abortError, 0);
    if (!*m_result)
        m_result = error;
    if (!*m_result && !m_didReceiveResponse)
        m_result = ErrorDisconnected;
    completeIfPossible();
}

void SymbianHTTPRequest::completeIfPossible()
{
    if (!m_result || m_isComplete || m_isCancelled)
        return;
    if (*m_result) {
        fail(*m_result);
        return;
    }
    // A response without a body still waits for the client's decision.
    if (!m_mayDeliver)
        return;
    if (m_multipartHandle) {
        if (!m_multipartHandle->completed())
            m_multipartHandle->didCompleteMessage();
        return;
    }
    cacheIfPossible();
    complete();
}

void SymbianHTTPRequest::cacheIfPossible()
{
    // A body that ends with the connection may have lost its end.
    bool isWhole = m_isFramed && (m_response.expectedContentLength < 0 || static_cast<uint64_t>(m_response.expectedContentLength) == m_receivedSize);
    if (!m_newEntry || !isWhole)
        return;
    m_newEntry->body = m_newBody.takeBuffer();
    SymbianHTTPCache::store(*m_cacheKey, WTF::move(m_newEntry));
}

void SymbianHTTPRequest::complete()
{
    m_isComplete = true;
    m_formDataStream.clean();
    auto metrics = m_response.networkLoadMetrics.isolatedCopy();
    metrics.responseBodyBytesReceived = m_receivedSize;
    metrics.responseBodyDecodedSize = m_deliveredSize;
    metrics.responseEnd = MonotonicTime::now();
    metrics.markComplete();
    callClient([metrics = WTF::move(metrics)](auto& request, auto& client) mutable {
        client.httpDidComplete(request, WTF::move(metrics));
    });
}

void SymbianHTTPRequest::fail(int error)
{
    if (m_request.requester() == ResourceRequestRequester::Main)
        WTFLogAlways("network: a page failed to load (%d)", error);
    m_isComplete = true;
    m_formDataStream.clean();
    callClient([error, url = m_url.isolatedCopy()](auto& request, auto& client) {
        client.httpDidFailWithError(request, ResourceError(error, url, error == ErrorTimedOut ? ResourceError::Type::Timeout : ResourceError::Type::General));
    });
}

void SymbianHTTPRequest::didReceiveHeaderFromMultipart(Vector<String>&& headers)
{
    if (m_isCancelled)
        return;
    auto response = m_response.isolatedCopy();
    response.expectedContentLength = -1;
    response.headers = crossThreadCopy(WTF::move(headers));
    callClient([response = WTF::move(response)](auto& request, auto& client) mutable {
        client.httpDidReceiveResponse(request, WTF::move(response));
    });
}

void SymbianHTTPRequest::didReceiveDataFromMultipart(std::span<const uint8_t> data)
{
    if (m_isCancelled || data.empty())
        return;
    callClient([buffer = SharedBuffer::create(data)](auto& request, auto& client) mutable {
        client.httpDidReceiveData(request, WTF::move(buffer));
    });
}

void SymbianHTTPRequest::didCompleteFromMultipart()
{
    // The handle is still on the stack.
    SymbianNetworkThread::dispatch([protectedThis = Ref { *this }] {
        if (!protectedThis->m_isCancelled && !protectedThis->m_isComplete)
            protectedThis->complete();
    });
}

void SymbianHTTPRequest::openFile()
{
    if (m_isCancelled)
        return;
    m_startTime = MonotonicTime::now();
    auto path = m_url.fileSystemPath();
    m_file = FileSystem::openFile(path, FileSystem::FileOpenMode::Read);
    if (!m_file) {
        fail(ErrorNotFound);
        return;
    }
    m_response.url = m_url.isolatedCopy();
    m_response.statusCode = 200;
    if (auto size = m_file.size())
        m_response.expectedContentLength = *size;
    m_response.headers.append(makeString("Content-Type: "_s, MIMETypeRegistry::mimeTypeForPath(path)));
    m_response.networkLoadMetrics.fetchStart = m_startTime;
    m_response.networkLoadMetrics.responseStart = MonotonicTime::now();
    callClient([response = m_response.isolatedCopy()](auto& request, auto& client) mutable {
        client.httpDidReceiveResponse(request, WTF::move(response));
    });
}

void SymbianHTTPRequest::readFile()
{
    Vector<uint8_t> chunk(fileChunkSize);
    while (!m_isCancelled && m_file) {
        auto length = m_file.read(chunk.mutableSpan());
        if (!length) {
            m_file = { };
            fail(ErrorCorrupt);
            return;
        }
        if (!*length) {
            m_file = { };
            complete();
            return;
        }
        m_receivedSize += *length;
        m_deliveredSize += *length;
        callClient([buffer = SharedBuffer::create(chunk.span().first(*length))](auto& request, auto& client) mutable {
            client.httpDidReceiveData(request, WTF::move(buffer));
        });
    }
    m_file = { };
}

} // namespace WebCore

#endif
