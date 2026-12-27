/*
 * Copyright (C) 2026 The symbian-webkit authors.
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <wtf/AbstractRefCounted.h>
#include <wtf/CompletionHandler.h>
#include <wtf/Ref.h>

namespace WebCore {

class CurlResponse;
class NetworkLoadMetrics;
class ResourceError;
class SharedBuffer;
class SymbianHTTPRequest;

// Called on the main thread.
class SymbianHTTPRequestClient : public AbstractRefCounted {
public:
    virtual void httpDidSendData(SymbianHTTPRequest&, unsigned long long bytesSent, unsigned long long totalBytesToBeSent) = 0;
    virtual void httpDidReceiveResponse(SymbianHTTPRequest&, CurlResponse&&) = 0;
    virtual void httpDidReceiveData(SymbianHTTPRequest&, Ref<SharedBuffer>&&) = 0;
    // Consumers that defer delivery retain consumed with the buffer. It must
    // run after that buffer is consumed or discarded, including cancellation.
    virtual void httpDidReceiveDownloadData(SymbianHTTPRequest&, Ref<SharedBuffer>&&, CompletionHandler<void()>&& consumed) = 0;
    virtual void httpDidComplete(SymbianHTTPRequest&, NetworkLoadMetrics&&) = 0;
    virtual void httpDidFailWithError(SymbianHTTPRequest&, ResourceError&&) = 0;
};

} // namespace WebCore
