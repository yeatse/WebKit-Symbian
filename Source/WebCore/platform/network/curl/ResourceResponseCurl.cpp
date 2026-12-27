/*
 * Copyright (C) 2018 Sony Interactive Entertainment Inc.
 *
 * Redistribution and use in source and binary forms, with or without
 * modification, are permitted provided that the following conditions
 * are met:
 * 1. Redistributions of source code must retain the above copyright
 *    notice, this list of conditions and the following disclaimer.
 * 2. Redistributions in binary form must reproduce the above copyright
 *    notice, this list of conditions and the following disclaimer in the
 *    documentation and/or other materials provided with the distribution.
 * 
 * THIS SOFTWARE IS PROVIDED BY APPLE INC. AND ITS CONTRIBUTORS ``AS IS''
 * AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO,
 * THE IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR
 * PURPOSE ARE DISCLAIMED. IN NO EVENT SHALL APPLE INC. OR ITS CONTRIBUTORS
 * BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR
 * CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF
 * SUBSTITUTE GOODS OR SERVICES; LOSS OF USE, DATA, OR PROFITS; OR BUSINESS
 * INTERRUPTION) HOWEVER CAUSED AND ON ANY THEORY OF LIABILITY, WHETHER IN
 * CONTRACT, STRICT LIABILITY, OR TORT (INCLUDING NEGLIGENCE OR OTHERWISE)
 * ARISING IN ANY WAY OUT OF THE USE OF THIS SOFTWARE, EVEN IF ADVISED OF
 * THE POSSIBILITY OF SUCH DAMAGE.
 */

#include "config.h"

#if USE(CURL) || USE(SYMBIAN_HTTP)
#include "ResourceResponse.h"

#if USE(CURL)
#include "CurlContext.h"
#endif
#include "CurlResponse.h"
#include "HTTPParsers.h"
#include <array>
#include <pal/text/TextEncoding.h>

namespace WebCore {

static bool isAppendableHeader(const String &key)
{
    static constexpr auto appendableHeaders = WTF::toArray<ASCIILiteral>({
        "access-control-allow-headers"_s,
        "access-control-allow-methods"_s,
        "access-control-allow-origin"_s,
        "access-control-expose-headers"_s,
        "allow"_s,
        "cache-control"_s,
        "connection"_s,
        "content-encoding"_s,
        "content-language"_s,
        "if-match"_s,
        "if-none-match"_s,
        "keep-alive"_s,
        "pragma"_s,
        "proxy-authenticate"_s,
        "public"_s,
        "server"_s,
        "set-cookie"_s,
        "te"_s,
        "timing-allow-origin"_s,
        "trailer"_s,
        "transfer-encoding"_s,
        "upgrade"_s,
        "user-agent"_s,
        "vary"_s,
        "via"_s,
        "warning"_s,
        "www-authenticate"_s
    });

    // Custom headers start with 'X-', and need no further checking.
    if (startsWithLettersIgnoringASCIICase(key, "x-"_s))
        return true;

    for (const auto& header : appendableHeaders) {
        if (equalIgnoringASCIICase(key, header))
            return true;
    }

    return false;
}

ResourceResponse::ResourceResponse(CurlResponse& response)
    : ResourceResponseBase()
{
    setURL(URL { response.url });
    setExpectedContentLength(response.expectedContentLength);
    setHTTPStatusCode(response.statusCode ? response.statusCode : response.httpConnectCode);

    for (const auto& header : response.headers)
        appendHTTPHeaderField(header);

#if USE(SYMBIAN_HTTP)
    if (response.httpVersion)
        setHTTPVersion(response.httpVersion == 10 ? "HTTP/1.0"_s : "HTTP/1.1"_s);
#else
    switch (response.httpVersion) {
    case CURL_HTTP_VERSION_1_0:
        setHTTPVersion("HTTP/1.0"_s);
        break;
    case CURL_HTTP_VERSION_1_1:
        setHTTPVersion("HTTP/1.1"_s);
        break;
    case CURL_HTTP_VERSION_2_0:
        setHTTPVersion("HTTP/2"_s);
        break;
    case CURL_HTTP_VERSION_3:
        setHTTPVersion("HTTP/3"_s);
        break;
    case CURL_HTTP_VERSION_NONE:
    default:
        break;
    }
#endif

    setMimeType(extractMIMETypeFromMediaType(httpHeaderField(HTTPHeaderName::ContentType)).convertToASCIILowercase());
    setTextEncodingName(extractCharsetFromMediaType(httpHeaderField(HTTPHeaderName::ContentType)).toString());
    setCertificateInfo(WTF::move(response.certificateInfo));
    setSource(ResourceResponse::Source::Network);
}

void ResourceResponse::appendHTTPHeaderField(const String& header)
{
    if (startsWithLettersIgnoringASCIICase(header, "http/"_s)) {
        setHTTPStatusText(String { extractReasonPhraseFromHTTPStatusLine(header.trim(deprecatedIsSpaceOrNewline)) });
        return;
    }

    if (auto splitPosition = header.find(':'); splitPosition != notFound) {
        auto key = header.left(splitPosition).trim(deprecatedIsSpaceOrNewline);
        auto value = header.substring(splitPosition + 1).trim(deprecatedIsSpaceOrNewline);

        if (isAppendableHeader(key))
            addHTTPHeaderField(key, value);
        else
            setHTTPHeaderField(key, value);
    }
}

// The filename* parameter of RFC 6266, encoded as RFC 8187 defines.
static String extendedFilename(StringView contentDisposition)
{
    bool isQuoted = false;
    unsigned start = 0;
    for (unsigned i = 0; i <= contentDisposition.length(); ++i) {
        if (i < contentDisposition.length()) {
            char16_t character = contentDisposition[i];
            if (isQuoted && character == '\\') {
                ++i;
                continue;
            }
            if (character == '"')
                isQuoted = !isQuoted;
            if (isQuoted || character != ';')
                continue;
        }
        auto parameter = contentDisposition.substring(start, i - start);
        start = i + 1;
        auto equals = parameter.find('=');
        if (equals == notFound || !equalLettersIgnoringASCIICase(parameter.left(equals).trim(isASCIIWhitespace<char16_t>), "filename*"_s))
            continue;
        auto value = parameter.substring(equals + 1).trim(isASCIIWhitespace<char16_t>);
        auto charsetEnd = value.find('\'');
        auto languageEnd = charsetEnd == notFound ? notFound : value.find('\'', charsetEnd + 1);
        if (languageEnd == notFound)
            return { };
        PAL::TextEncoding encoding(value.left(charsetEnd));
        if (!encoding.isValid())
            return { };
        return PAL::decodeURLEscapeSequences(value.substring(languageEnd + 1), encoding);
    }
    return { };
}

String ResourceResponse::platformSuggestedFilename() const
{
    auto value = httpHeaderField(HTTPHeaderName::ContentDisposition);
    if (auto filename = extendedFilename(value); !filename.isEmpty())
        return filename;
    StringView contentDisposition = filenameFromHTTPContentDisposition(value);
    if (contentDisposition.is8Bit())
        return String::fromUTF8WithLatin1Fallback(contentDisposition.span8());
    return contentDisposition.toString();
}

}

#endif
