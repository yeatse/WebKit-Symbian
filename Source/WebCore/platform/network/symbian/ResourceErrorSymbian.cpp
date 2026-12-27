/*
 * Copyright (C) 2026 The symbian-webkit authors.
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include "config.h"
#include "ResourceError.h"

#if USE(SYMBIAN_HTTP)

#include "SymbianNetworkNative.h"
#include <wtf/NeverDestroyed.h>
#include <wtf/text/MakeString.h>

namespace WebCore {

using namespace SymbianNetwork;

static const String& symbianErrorDomain()
{
    static NeverDestroyed<const String> errorDomain(MAKE_STATIC_STRING_IMPL("SymbianErrorDomain"));
    return errorDomain;
}

static String errorDescription(int error)
{
    // securesocket.dll reports its errors, and the peer's alerts, in -7400...-7699.
    if (error <= -7400 && error > -7700)
        return makeString("The secure connection could not be made ("_s, error, ')');
    switch (error) {
    case ErrorNotFound:
        return "The resource could not be found"_s;
    case ErrorCancelled:
        return "The load was cancelled"_s;
    case ErrorNotSupported:
        return "The address uses a protocol that is not supported"_s;
    case ErrorArgument:
    case ErrorBadName:
        return "The address is not valid"_s;
    case ErrorNotReady:
        return "There is no network connection"_s;
    case ErrorCorrupt:
        return "The server's response could not be understood"_s;
    case ErrorTimedOut:
        return "The server did not respond in time"_s;
    case ErrorCouldNotConnect:
        return "The server could not be reached"_s;
    case ErrorEndOfFile:
    case ErrorDisconnected:
        return "The server closed the connection"_s;
    case ErrorHostNotFound:
        return "The server could not be found"_s;
    case ErrorTooManyRedirects:
        return "The server redirected too many times"_s;
    default:
        return makeString("The network reported an error ("_s, error, ')');
    }
}

ResourceError::ResourceError(int error, const URL& failingURL, Type type)
    : ResourceErrorBase(symbianErrorDomain(), error, failingURL, errorDescription(error), type, IsSanitized::No)
{
}

ResourceError ResourceError::fromIPCData(std::optional<IPCData>&& ipcData)
{
    if (!ipcData)
        return { };
    return { ipcData->domain, ipcData->errorCode, ipcData->failingURL, ipcData->localizedDescription, ipcData->type, ipcData->isSanitized };
}

auto ResourceError::ipcData() const -> std::optional<IPCData>
{
    if (isNull())
        return std::nullopt;
    return IPCData { type(), domain(), errorCode(), failingURL(), localizedDescription(), m_isSanitized };
}

bool ResourceError::isCertificationVerificationError() const
{
    return domain() == symbianErrorDomain() && errorCode() == ErrorInvalidCertificate;
}

void ResourceError::doPlatformIsolatedCopy(const ResourceError&)
{
}

bool ResourceError::platformCompare(const ResourceError&, const ResourceError&)
{
    return true;
}

} // namespace WebCore

#endif
