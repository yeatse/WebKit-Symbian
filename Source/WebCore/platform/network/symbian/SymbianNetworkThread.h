/*
 * Copyright (C) 2026 The symbian-webkit authors.
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#if USE(SYMBIAN_HTTP)

#include <wtf/Forward.h>
#include <wtf/Function.h>

namespace WebCore::SymbianNetworkThread {

WEBCORE_EXPORT void dispatch(Function<void()>&&);

// The access point the system connected, by the name of its RConnection.
WEBCORE_EXPORT void setConnectionName(std::span<const char16_t>);

} // namespace WebCore::SymbianNetworkThread

#endif
