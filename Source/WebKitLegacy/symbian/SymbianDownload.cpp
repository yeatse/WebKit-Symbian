/*
 * Copyright (C) 2026 The symbian-webkit authors.
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include "SymbianDownload.h"

#include "DownloadFilename.h"
#include <WebCore/AuthenticationChallenge.h>
#include <WebCore/BlobPart.h>
#include <WebCore/BlobRegistry.h>
#include <WebCore/BlobURL.h>
#include <WebCore/DataURLDecoder.h>
#include <WebCore/HTTPHeaderNames.h>
#include <WebCore/NetworkingContext.h>
#include <WebCore/ResourceError.h>
#include <WebCore/ResourceHandle.h>
#include <WebCore/ResourceLoader.h>
#include <WebCore/ResourceRequest.h>
#include <WebCore/ResourceResponse.h>
#include <WebCore/SecurityOrigin.h>
#include <WebCore/SharedBuffer.h>
#include <pal/text/TextEncoding.h>
#include <wtf/MainThread.h>
#include <wtf/text/MakeString.h>
#include <wtf/text/StringBuilder.h>
#include <wtf/unicode/CharacterNames.h>

namespace WebKitSymbian {
using namespace WebCore;

namespace {
// The embedding widens the bytes of a header field.
String headerCharacters(const String& text)
{
    StringBuilder result;
    for (auto character : StringView(text).codeUnits())
        result.append(isLatin1(character) ? character : u'_');
    return result.toString();
}

// Names taken from URLs are escaped, and some servers escape those in headers.
String unescapedFilename(String&& name)
{
    String unescaped = PAL::decodeURLEscapeSequences(name);
    return unescaped.contains(replacementCharacter) ? WTF::move(name) : unescaped;
}

String downloadHeaders(const ResourceResponse& response, const String& filename, std::optional<uint64_t> length)
{
    StringBuilder headers;
    for (const auto& header : response.httpHeaderFields()) {
        // These are of the transfer, or replaced below.
        if (header.keyAsHTTPHeaderName) {
            switch (*header.keyAsHTTPHeaderName) {
            case HTTPHeaderName::ContentDisposition:
            case HTTPHeaderName::ContentEncoding:
            case HTTPHeaderName::ContentLength:
            case HTTPHeaderName::ContentType:
            case HTTPHeaderName::SetCookie:
            case HTTPHeaderName::TransferEncoding:
                continue;
            default:
                break;
            }
        }
        headers.append(header.key, ':', header.value, '\n');
    }
    headers.append("Content-Disposition:attachment; filename=\""_s, headerCharacters(filename), '"');
    auto type = response.httpHeaderField(HTTPHeaderName::ContentType);
    headers.append("\nContent-Type:"_s, type.isEmpty() ? "application/octet-stream"_s : type);
    if (length)
        headers.append("\nContent-Length:"_s, *length);
    return headers.toString();
}

class DownloadNetworkingContext final : public NetworkingContext {
public:
    static Ref<DownloadNetworkingContext> create(NetworkingContext& source)
    {
        return adoptRef(*new DownloadNetworkingContext(source));
    }

private:
    explicit DownloadNetworkingContext(NetworkingContext& source)
        : m_storageProvider(source)
    {
    }
    NetworkStorageSession* storageSession() const final { return m_storageProvider->storageSession(); }
    // A download can outlive its initiating document. Never consult that
    // document (or a replacement document) during a later redirect, and never
    // send a secure referrer over an insecure redirected connection.
    bool shouldClearReferrerOnHTTPSToHTTPRedirect() const final { return true; }
    Ref<StorageSessionProvider> m_storageProvider;
};
}

Ref<SymbianDownload> SymbianDownload::create(SymbianDownloadClient& client, String suggestedFilename)
{
    return adoptRef(*new SymbianDownload(client, WTF::move(suggestedFilename)));
}

SymbianDownload::SymbianDownload(SymbianDownloadClient& client, String&& filename)
    : m_client(&client)
    , m_suggestedFilename(WTF::move(filename))
    , m_progressTimer([this] { progressTimerFired(); })
{
}

SymbianDownload::~SymbianDownload()
{
    m_progressTimer.stop();
    m_client = nullptr;
    stopNetwork();
    if (m_file)
        m_file->cancel();
}

void SymbianDownload::start(NetworkingContext* context, const ResourceRequest& request, RefPtr<SecurityOrigin>&& origin)
{
    ASSERT(isMainThread());
    Ref protectedThis { *this };
    if (m_state != State::Created)
        return;
    m_source = request.url();
    URL blob;
    if (m_source.protocolIsData()) {
        auto data = DataURLDecoder::decode(m_source);
        if (!data)
            return finish({ DownloadFailure::Unsupported, "The data URL is not valid"_s });
        blob = BlobURL::createInternalURL();
        blobRegistry()->registerInternalBlobURL(blob, { BlobPart(WTF::move(data->data)) }, data->contentType);
    } else if (!m_source.protocolIsInHTTPFamily() && !m_source.protocolIsBlob())
        return finish({ DownloadFailure::Unsupported, "Downloads of this kind of address are not supported"_s });
    if (!m_source.protocolIsInHTTPFamily()) {
        // An embedding that knows HTTP only gets the address of the page.
        m_source = URL { origin && origin->isHTTPFamily() ? makeString(origin->toString(), '/') : "http://localhost/"_str };
    }
    if (context && !context->isValid())
        return finish({ DownloadFailure::Cancelled, "The initiating frame is no longer available"_s });
    RefPtr<NetworkingContext> downloadContext;
    if (context)
        downloadContext = DownloadNetworkingContext::create(*context);
    m_state = State::AwaitingResponse;
    m_handle = ResourceHandle::create(downloadContext.get(), blob.isEmpty() ? request : ResourceRequest { URL { blob } }, this, true, false,
        ContentEncodingSniffingPolicy::Default, WTF::move(origin), request.isTopSite());
    if (!m_handle)
        return finish({ DownloadFailure::Network, "Unable to start the download"_s });
    if (!blob.isEmpty())
        blobRegistry()->unregisterBlobURL(blob, std::nullopt);
    m_handle->setDownloadBufferLimit(maximumPendingDataBytes);
    m_handle->setDefersLoading(false);
}

void SymbianDownload::convert(ResourceLoader& loader, const ResourceResponse& response)
{
    ASSERT(isMainThread());
    Ref protectedThis { *this };
    if (m_state != State::Created)
        return;
    m_source = response.url();
    if (!m_source.protocolIsInHTTPFamily())
        return finish({ DownloadFailure::Unsupported, "This response cannot be converted to a download"_s });
    m_handle = loader.takeHandleForDownload(*this, maximumPendingDataBytes);
    if (!m_handle)
        return finish({ DownloadFailure::Unsupported, "No live network response is available; the request was not repeated"_s });
    m_state = State::AwaitingResponse;
    receiveResponse(response);
}

void SymbianDownload::willSendRequestAsync(ResourceHandle*, ResourceRequest&& request, ResourceResponse&&,
    CompletionHandler<void(ResourceRequest&&)>&& continuation)
{
    Ref protectedThis { *this };
    // ResourceHandle keeps the original cookie context, redirect count,
    // cross-origin credential stripping and strict peer/hostname verification.
    // Never authorize a network redirect into a local/non-network protocol.
    if (finished() || !request.url().protocolIsInHTTPFamily()) {
        continuation({ });
        if (!finished())
            finish({ DownloadFailure::Unsupported, "Download redirect used an unsupported protocol"_s });
        return;
    }
    m_source = request.url();
    continuation(WTF::move(request));
}

void SymbianDownload::didReceiveResponseAsync(ResourceHandle*, ResourceResponse&& response, CompletionHandler<void()>&& continuation)
{
    Ref protectedThis { *this };
    if (finished()) {
        continuation();
        return;
    }
    m_continueResponse = WTF::move(continuation);
    receiveResponse(response);
}

void SymbianDownload::receiveResponse(const ResourceResponse& response)
{
    if (response.httpStatusCode() < 200 || response.httpStatusCode() >= 300 || response.httpStatusCode() == 206)
        return finish({ DownloadFailure::HTTPStatus, "The server did not return a complete successful response"_s, response.httpStatusCode() });
    if (response.isMultipart())
        return finish({ DownloadFailure::Unsupported, "Multipart downloads are not supported"_s });
    const bool isHTTP = response.url().protocolIsInHTTPFamily();
    if (isHTTP)
        m_source = response.url();
    // libcurl checks encoded Content-Length and transfer framing. Only an
    // explicit unencoded, unframed Content-Length describes bytes we write.
    // In particular, unknown is not zero, including HTTP/2 without this field.
    m_total = std::nullopt;
    if (response.httpHeaderField(HTTPHeaderName::ContentEncoding).isEmpty()
        && response.httpHeaderField(HTTPHeaderName::TransferEncoding).isEmpty()
        && !response.httpHeaderField(HTTPHeaderName::ContentLength).isEmpty()
        && response.expectedContentLength() >= 0)
        m_total = static_cast<uint64_t>(response.expectedContentLength());
    if (m_total && *m_total > DownloadFile::maximumSize)
        return finish({ DownloadFailure::SizeLimit, "The download exceeds the supported 2 GiB minus one byte limit"_s });
    String name = response.suggestedFilename();
    if (name.isEmpty())
        name = m_suggestedFilename;
    if (name.isEmpty())
        name = m_source.lastPathComponent().toString();
    name = unescapedFilename(WTF::move(name));
    uint16_t buffer[128];
    unsigned length = name.is8Bit()
        ? makeDownloadFilename(name.span8().data(), name.length(), buffer, 128)
        : makeDownloadFilename(name.span16().data(), name.length(), buffer, 128);
    char16_t stringBuffer[128];
    for (unsigned i = 0; i < length; ++i)
        stringBuffer[i] = buffer[i];
    m_suggestedFilename = String(std::span { stringBuffer, length });
    m_state = State::ChoosingDestination;
    m_handle->setDefersLoading(true);
    String headers = downloadHeaders(response, m_suggestedFilename, m_total);
    const bool resumable = isHTTP && m_handle->firstRequest().httpMethod() == "GET"_s
        && response.httpHeaderField(HTTPHeaderName::ContentEncoding).isEmpty();
    // Do not enter a native modal loop inside the document's content-policy
    // callback. Let the old loader finish its policy-change teardown first.
    callOnMainThread([protectedThis = Ref { *this }, headers = WTF::move(headers).isolatedCopy(), resumable] {
        if (protectedThis->m_state != State::ChoosingDestination || !protectedThis->m_client)
            return;
        if (protectedThis->takenByClient(headers, resumable))
            return;
        protectedThis->m_client->chooseDownloadDestination(protectedThis, protectedThis->m_source,
            protectedThis->m_suggestedFilename, [protectedThis](String&& path) mutable {
                protectedThis->chooseDestination(WTF::move(path));
            });
    });
}

bool SymbianDownload::takenByClient(const String& headers, bool resumable)
{
    m_sink = m_client->takeDownload(*this, m_source, headers, m_suggestedFilename, resumable);
    if (!m_sink)
        return false;
    m_client = nullptr;
    m_selfWhileTaken = this;
    m_state = State::Receiving;
    m_sink->start(*this);
    if (auto continuation = std::exchange(m_continueResponse, { }))
        continuation();
    if (!finished())
        m_handle->setDefersLoading(m_paused);
    return true;
}

void SymbianDownload::setPaused(bool paused)
{
    m_paused = paused;
    if (m_state == State::Receiving && !m_continueResponse)
        m_handle->setDefersLoading(paused);
}

void SymbianDownload::chooseDestination(String&& path)
{
    ASSERT(isMainThread());
    Ref protectedThis { *this };
    if (m_state != State::ChoosingDestination || !m_client)
        return;
    if (path.isEmpty())
        return cancel();
    if (path.length() > 256)
        return finish({ DownloadFailure::Destination, "The selected download path is too long"_s });
    uint16_t nativePath[256];
    for (unsigned i = 0; i < path.length(); ++i)
        nativePath[i] = path[i];
    if (!isValidDownloadDestination(nativePath, path.length()))
        return finish({ DownloadFailure::Destination, "The selected download path is invalid"_s });
    m_file = m_client->createDownloadFile();
    if (finished() || !m_client)
        return;
    if (!m_file)
        return finish({ DownloadFailure::Destination, "The application has no download file backend"_s });
    int error = m_file->open(nativePath, path.length());
    if (error)
        return finish({ DownloadFailure::Destination, "Unable to create an exclusive download file; existing files are never replaced"_s, error });
    m_destination = WTF::move(path);
    m_state = State::Receiving;
    if (auto continuation = std::exchange(m_continueResponse, { }))
        continuation();
    if (finished())
        return;
    m_handle->setDefersLoading(false);
    reportProgress();
}

void SymbianDownload::didReceiveBuffer(ResourceHandle*, const FragmentedSharedBuffer& buffer, int)
{
    Ref protectedThis { *this };
    if (m_state != State::Receiving)
        return;
    if (buffer.size() > DownloadFile::maximumSize - m_received)
        return finish({ DownloadFailure::SizeLimit, "The download exceeds the supported 2 GiB minus one byte limit"_s });
    if (m_sink) {
        m_received += buffer.size();
        buffer.forEachSegment([&](std::span<const uint8_t> segment) {
            if (m_sink)
                m_sink->append(segment.data(), segment.size());
        });
        return;
    }
    int error = 0;
    buffer.forEachSegment([&](std::span<const uint8_t> segment) {
        if (!error)
            error = m_file->append(segment.data(), segment.size());
    });
    if (error)
        return finish({ DownloadFailure::Write, "Unable to write the download (check disk space and media availability)"_s, error });
    m_received += buffer.size();
    reportProgress();
}

void SymbianDownload::reportProgress()
{
    Ref protectedThis { *this };
    if (finished() || !m_client)
        return;
    auto now = MonotonicTime::now();
    if (m_lastProgress && now - m_lastProgress < 100_ms) {
        // A short burst can stop before another buffer arrives. Deliver its
        // latest count once at the end of this budget instead of losing it.
        if (!m_progressTimer.isActive())
            m_progressTimer.startOneShot(100_ms - (now - m_lastProgress));
        return;
    }
    progressTimerFired();
}

void SymbianDownload::progressTimerFired()
{
    Ref protectedThis { *this };
    m_progressTimer.stop();
    if (finished() || !m_client)
        return;
    m_lastProgress = MonotonicTime::now();
    m_client->downloadProgress(*this, m_received, m_total);
}

void SymbianDownload::didFinishLoading(ResourceHandle*, const NetworkLoadMetrics&)
{
    Ref protectedThis { *this };
    if (finished())
        return;
    if (m_state != State::Receiving || (!m_file && !m_sink))
        return finish({ DownloadFailure::Network, "The response ended before the download destination was ready"_s });
    if (m_total && m_received != *m_total)
        return finish({ DownloadFailure::Network, "The received size does not match Content-Length"_s });
    if (int error = m_file ? m_file->finish() : 0)
        return finish({ DownloadFailure::Finish, "Unable to flush or publish the download; the destination was not replaced"_s, error });
    finish({ });
}

void SymbianDownload::didFail(ResourceHandle*, const ResourceError& error)
{
    finish({ DownloadFailure::Network, error.localizedDescription(), error.errorCode() });
}

void SymbianDownload::wasBlocked(ResourceHandle*)
{
    finish({ DownloadFailure::Network, "The download address or port was blocked"_s });
}

void SymbianDownload::cannotShowURL(ResourceHandle*)
{
    finish({ DownloadFailure::Unsupported, "The download URL is unsupported"_s });
}

void SymbianDownload::didReceiveAuthenticationChallenge(ResourceHandle* handle, const AuthenticationChallenge& challenge)
{
    // Match the port's current authentication policy; never invent credentials
    // or disable certificate validation to turn a failure into a download.
    handle->receivedRequestToContinueWithoutCredential(challenge);
}

void SymbianDownload::stopNetwork()
{
    if (auto handle = std::exchange(m_handle, nullptr)) {
        handle->cancel();
        handle->clearClient();
    }
    if (auto continuation = std::exchange(m_continueResponse, { }))
        continuation();
}

void SymbianDownload::finish(DownloadResult&& result)
{
    Ref protectedThis { *this };
    m_progressTimer.stop();
    if (finished())
        return;
    m_state = State::Finished;
    stopNetwork();
    if (m_file) {
        result.cleanupError = m_file->cancel();
        m_file = nullptr;
    }
    if (auto* client = std::exchange(m_client, nullptr))
        client->downloadFinished(*this, m_destination, result);
    if (auto* sink = std::exchange(m_sink, nullptr)) {
        constexpr int generalError = -2;
        sink->finish(result.failure == DownloadFailure::None ? 0 : result.errorCode < 0 ? result.errorCode : generalError);
    }
    m_selfWhileTaken = nullptr;
}

void SymbianDownload::cancel()
{
    m_sink = nullptr;
    finish({ DownloadFailure::Cancelled, "Download cancelled"_s });
}

void SymbianDownload::destinationFailed(int nativeError)
{
    if (m_state == State::ChoosingDestination)
        finish({ DownloadFailure::Destination, "The native save dialog could not select a destination"_s, nativeError });
}

void SymbianDownload::detachClient()
{
    m_client = nullptr;
    cancel();
}

} // namespace WebKitSymbian
