/*
 * Copyright (C) 2026 The symbian-webkit authors.
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#if USE(SYMBIAN_HTTP)

#include <wtf/Forward.h>

namespace WebCore::SymbianHTTPAuthentication {

// The schemes a WWW-Authenticate value offers that authorization() can answer.
enum Scheme : long {
    None = 0,
    Basic = 1 << 0,
    Digest = 1 << 1,
};
long schemes(const String& challenge);

// The Authorization value for a request, or a null string.
String authorization(const String& challenge, const String& user, const String& password, const String& method, const URL&, unsigned nonceCount);

} // namespace WebCore::SymbianHTTPAuthentication

#endif
