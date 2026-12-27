/*
 * Copyright (C) 2026 The symbian-webkit authors.
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include "config.h"
#include "SymbianHTTPAuthentication.h"

#if USE(SYMBIAN_HTTP)

#include <mbedtls/md.h>
#include <wtf/CryptographicallyRandomNumber.h>
#include <wtf/HashMap.h>
#include <wtf/HexNumber.h>
#include <wtf/URL.h>
#include <wtf/text/Base64.h>
#include <wtf/text/MakeString.h>
#include <wtf/text/StringBuilder.h>
#include <wtf/text/StringHash.h>

namespace WebCore::SymbianHTTPAuthentication {

using Parameters = HashMap<String, String>;

struct Challenge {
    String scheme;
    Parameters parameters;
};

static bool isTokenCharacter(char16_t character)
{
    return character > ' ' && character < 0x7f && character != ',' && character != '=' && character != '"';
}

// RFC 9110 11.6.1: schemes and their parameters share one comma separated list.
static Vector<Challenge> parse(const String& value)
{
    Vector<Challenge> challenges;
    unsigned position = 0;
    unsigned length = value.length();
    auto skip = [&](auto&& predicate) {
        while (position < length && predicate(value[position]))
            ++position;
    };
    auto isSpace = [](char16_t character) { return character == ' ' || character == '\t'; };
    while (position < length) {
        skip([&](char16_t character) { return isSpace(character) || character == ','; });
        unsigned start = position;
        skip(isTokenCharacter);
        if (position == start) {
            ++position;
            continue;
        }
        auto token = value.substring(start, position - start).convertToASCIILowercase();
        skip(isSpace);
        if (position >= length || value[position] != '=') {
            challenges.append({ WTF::move(token), { } });
            continue;
        }
        ++position;
        skip(isSpace);
        StringBuilder parameter;
        if (position < length && value[position] == '"') {
            for (++position; position < length && value[position] != '"'; ++position) {
                if (value[position] == '\\' && position + 1 < length)
                    ++position;
                parameter.append(value[position]);
            }
            ++position;
        } else {
            start = position;
            skip([](char16_t character) { return isTokenCharacter(character) || character == '='; });
            parameter.append(StringView { value }.substring(start, position - start));
        }
        if (!challenges.isEmpty())
            challenges.last().parameters.set(WTF::move(token), parameter.toString());
    }
    return challenges;
}

static std::optional<mbedtls_md_type_t> digestAlgorithm(const Parameters& parameters)
{
    auto algorithm = parameters.get("algorithm"_s);
    if (algorithm.isEmpty() || equalLettersIgnoringASCIICase(algorithm, "md5"_s) || equalLettersIgnoringASCIICase(algorithm, "md5-sess"_s))
        return MBEDTLS_MD_MD5;
    if (equalLettersIgnoringASCIICase(algorithm, "sha-256"_s) || equalLettersIgnoringASCIICase(algorithm, "sha-256-sess"_s))
        return MBEDTLS_MD_SHA256;
    return std::nullopt;
}

static bool offersAuthQuality(const String& qualities)
{
    for (auto quality : StringView { qualities }.split(',')) {
        if (equalLettersIgnoringASCIICase(quality.trim(deprecatedIsSpaceOrNewline), "auth"_s))
            return true;
    }
    return false;
}

static bool canAnswerDigest(const Parameters& parameters)
{
    auto qualities = parameters.get("qop"_s);
    return parameters.contains("nonce"_s) && digestAlgorithm(parameters) && (qualities.isEmpty() || offersAuthQuality(qualities));
}

long schemes(const String& value)
{
    long result = None;
    for (auto& challenge : parse(value)) {
        if (challenge.scheme == "basic"_s)
            result |= Basic;
        else if (challenge.scheme == "digest"_s && canAnswerDigest(challenge.parameters))
            result |= Digest;
    }
    return result;
}

static String hash(mbedtls_md_type_t type, const String& text)
{
    auto bytes = text.utf8();
    std::array<uint8_t, MBEDTLS_MD_MAX_SIZE> digest;
    auto* info = mbedtls_md_info_from_type(type);
    if (!info || mbedtls_md(info, byteCast<unsigned char>(bytes.span()).data(), bytes.length(), digest.data()))
        return { };
    StringBuilder result;
    for (auto byte : std::span { digest }.first(mbedtls_md_get_size(info)))
        result.append(hex(byte, 2, Lowercase));
    return result.toString();
}

static String quoted(const String& value)
{
    return makeString('"', makeStringByReplacingAll(makeStringByReplacingAll(value, '\\', "\\\\"_s), '"', "\\\""_s), '"');
}

static String digestAuthorization(const Parameters& parameters, const String& user, const String& password, const String& method, const URL& url, unsigned nonceCount)
{
    auto type = *digestAlgorithm(parameters);
    auto algorithm = parameters.get("algorithm"_s);
    auto realm = parameters.get("realm"_s);
    auto nonce = parameters.get("nonce"_s);
    auto opaque = parameters.get("opaque"_s);
    bool hasQuality = !parameters.get("qop"_s).isEmpty();
    auto uri = makeString(url.path().isEmpty() ? "/"_s : url.path(), url.queryWithLeadingQuestionMark());
    auto clientNonce = makeString(hex(cryptographicallyRandomNumber<uint64_t>(), 16, Lowercase));
    auto count = makeString(hex(nonceCount, 8, Lowercase));

    auto secret = hash(type, makeString(user, ':', realm, ':', password));
    if (algorithm.endsWithIgnoringASCIICase("-sess"_s))
        secret = hash(type, makeString(secret, ':', nonce, ':', clientNonce));
    auto target = hash(type, makeString(method, ':', uri));
    auto response = hasQuality
        ? hash(type, makeString(secret, ':', nonce, ':', count, ':', clientNonce, ":auth:"_s, target))
        : hash(type, makeString(secret, ':', nonce, ':', target));

    StringBuilder result;
    result.append("Digest username="_s, quoted(user), ", realm="_s, quoted(realm), ", nonce="_s, quoted(nonce), ", uri="_s, quoted(uri), ", response=\""_s, response, '"');
    if (!algorithm.isEmpty())
        result.append(", algorithm="_s, algorithm);
    if (!opaque.isNull())
        result.append(", opaque="_s, quoted(opaque));
    if (hasQuality)
        result.append(", qop=auth, nc="_s, count, ", cnonce=\""_s, clientNonce, '"');
    return result.toString();
}

String authorization(const String& value, const String& user, const String& password, const String& method, const URL& url, unsigned nonceCount)
{
    auto challenges = parse(value);
    for (auto& challenge : challenges) {
        if (challenge.scheme == "digest"_s && canAnswerDigest(challenge.parameters))
            return digestAuthorization(challenge.parameters, user, password, method, url, nonceCount);
    }
    for (auto& challenge : challenges) {
        if (challenge.scheme == "basic"_s)
            return makeString("Basic "_s, base64Encoded(byteCast<uint8_t>(makeString(user, ':', password).utf8().span())));
    }
    return { };
}

} // namespace WebCore::SymbianHTTPAuthentication

#endif
