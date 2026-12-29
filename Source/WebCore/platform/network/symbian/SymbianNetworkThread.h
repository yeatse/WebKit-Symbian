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

// Main thread. The starter answers with one of the three below.
WEBCORE_EXPORT void setConnectionStarter(Function<void()>&&);
// By the name of the RConnection.
WEBCORE_EXPORT void connectionDidStart(std::span<const char16_t> name);
WEBCORE_EXPORT void connectionDidFail();
WEBCORE_EXPORT void connectionDidClose();

// Network thread. Runs the task once there is a connection, or with an error.
// After a failure, only what the user asked for starts one again.
WEBCORE_EXPORT void whenConnected(bool isUserRequest, Function<void(int error)>&&);

} // namespace WebCore::SymbianNetworkThread

#endif
