/*
 * Copyright (C) 2026 The symbian-webkit authors.
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include "config.h"
#include "SymbianNetworkThread.h"

#if USE(SYMBIAN_HTTP)

#include "SymbianNetworkNative.h"
#include <wtf/Deque.h>
#include <wtf/Lock.h>
#include <wtf/NeverDestroyed.h>
#include <wtf/MainThread.h>
#include <wtf/Threading.h>
#include <wtf/Vector.h>
#include <wtf/symbian/SymbianSystem.h>

namespace WebCore::SymbianNetworkThread {

static Lock taskLock;

static Deque<Function<void()>>& tasks() WTF_REQUIRES_LOCK(taskLock)
{
    static NeverDestroyed<Deque<Function<void()>>> tasks;
    return tasks;
}

static void performTasks(void*)
{
    Deque<Function<void()>> ready;
    {
        Locker locker { taskLock };
        ready = std::exchange(tasks(), { });
    }
    while (!ready.isEmpty())
        ready.takeFirst()();
}

void dispatch(Function<void()>&& task)
{
    static std::once_flag once;
    std::call_once(once, [] {
        Thread::create("Network"_s, [] {
            // Below the UI thread, it would send requests only once the page
            // has nothing to do: up to 0.8 s late.
            int thread = WTF::SymbianSystem::openCurrentThread();
            WTF::SymbianSystem::setThreadSharesUIPriority(thread, true);
            WTF::SymbianSystem::closeThread(thread);
            int error = SymbianNetwork::run(performTasks, nullptr);
            RELEASE_ASSERT_WITH_MESSAGE(!error, "The network thread did not start: %d", error);
        })->detach();
    });
    {
        Locker locker { taskLock };
        tasks().append(WTF::move(task));
    }
    SymbianNetwork::wake();
}

// Main thread.
static Function<void()>& connectionStarter()
{
    static NeverDestroyed<Function<void()>> starter;
    return starter;
}

// Network thread, but for the first value of the state.
enum class ConnectionState : uint8_t { NotManaged, Closed, Failed, Starting, Open };
static ConnectionState connectionState { ConnectionState::NotManaged };

static Deque<Function<void(int)>>& waitingTasks()
{
    static NeverDestroyed<Deque<Function<void(int)>>> tasks;
    return tasks;
}

static void setConnectionState(ConnectionState state, int error)
{
    connectionState = state;
    auto tasks = std::exchange(waitingTasks(), { });
    while (!tasks.isEmpty())
        tasks.takeFirst()(error);
}

void setConnectionStarter(Function<void()>&& starter)
{
    connectionStarter() = WTF::move(starter);
    connectionState = ConnectionState::Closed;
}

void connectionDidStart(std::span<const char16_t> name)
{
    dispatch([name = Vector<char16_t> { name }] {
        SymbianNetwork::setConnectionName(reinterpret_cast<const uint16_t*>(name.span().data()), name.size());
        setConnectionState(ConnectionState::Open, 0);
    });
}

void connectionDidFail()
{
    dispatch([] {
        setConnectionState(ConnectionState::Failed, SymbianNetwork::ErrorNotReady);
    });
}

void connectionDidClose()
{
    dispatch([] {
        SymbianNetwork::setConnectionName(nullptr, 0);
        connectionState = ConnectionState::Closed;
    });
}

void whenConnected(bool isUserRequest, Function<void(int)>&& task)
{
    switch (connectionState) {
    case ConnectionState::NotManaged:
    case ConnectionState::Open:
        task(0);
        return;
    case ConnectionState::Failed:
        if (!isUserRequest) {
            task(SymbianNetwork::ErrorNotReady);
            return;
        }
        [[fallthrough]];
    case ConnectionState::Closed:
        connectionState = ConnectionState::Starting;
        callOnMainThread([] {
            connectionStarter()();
        });
        break;
    case ConnectionState::Starting:
        break;
    }
    waitingTasks().append(WTF::move(task));
}

} // namespace WebCore::SymbianNetworkThread

#endif
