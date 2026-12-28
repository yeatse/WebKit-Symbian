/*
 * Copyright (C) 2026 The symbian-webkit authors.
 * SPDX-License-Identifier: BSD-2-Clause
 */

// The engine's HTTP client over the host's sockets, for test.sh.
// fetch [-p PARALLEL] [-k CA.der] [-x PROXYHOST:PORT] [-h HOLD] < requests ; each line is
// METHOD URL [BODYSIZE [PRIORITY]], or "wait MS". Prints a line for each response.
#include "SymbianSocketChannel.h"

#include <CommonCrypto/CommonDigest.h>
#include <arpa/inet.h>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <fcntl.h>
#include <fstream>
#include <functional>
#include <iostream>
#include <netdb.h>
#include <poll.h>
#include <sstream>
#include <sys/socket.h>
#include <tls_client.h>
#include <unistd.h>

using namespace WebCore::SymbianNetwork;

static std::vector<uint8_t> s_root;
static std::string s_proxyHost;
static int s_proxyPort;
static int s_hold;
static int s_opened;
static std::deque<std::function<void()>> s_tasks;
static bool s_collect;

class HostSocket final : public Socket {
public:
    static std::list<HostSocket*> all;

    HostSocket(const std::string& host, uint16_t port, SocketClient& client)
        : m_client(client)
    {
        ++s_opened;
        addrinfo hints { };
        hints.ai_socktype = SOCK_STREAM;
        addrinfo* list = nullptr;
        if (getaddrinfo(host.c_str(), std::to_string(port).c_str(), &hints, &list))
            m_error = ErrorHostNotFound;
        else {
            for (auto* a = list; a; a = a->ai_next) {
                fd = socket(a->ai_family, SOCK_STREAM, 0);
                if (!connect(fd, a->ai_addr, a->ai_addrlen))
                    break;
                ::close(fd);
                fd = -1;
            }
            freeaddrinfo(list);
            if (fd < 0)
                m_error = ErrorCouldNotConnect;
            else
                fcntl(fd, F_SETFL, O_NONBLOCK);
        }
        all.push_back(this);
    }
    ~HostSocket()
    {
        all.remove(this);
        if (fd >= 0)
            ::close(fd);
    }
    void receive(uint8_t* data, size_t size) override { m_in = data; m_inSize = size; }
    void send(const uint8_t* data, size_t size) override { m_out = data; m_outSize = size; }
    void schedule() override { m_wakes = true; }

    short events() const { return (m_in ? POLLIN : 0) | (m_out ? POLLOUT : 0); }
    bool isPending() const { return m_error || !m_didConnect || m_wakes; }
    void step(short events)
    {
        if (std::exchange(m_wakes, false)) {
            m_client.socketDidWake();
            return;
        }
        if (m_error) {
            m_client.socketDidFail(std::exchange(m_error, 0));
            m_didConnect = true;
            return;
        }
        if (!std::exchange(m_didConnect, true)) {
            m_client.socketDidConnect();
            return;
        }
        if (m_out && (events & (POLLOUT | POLLHUP | POLLERR))) {
            ssize_t n = ::send(fd, m_out, std::min<size_t>(m_outSize, 1 + rand() % 20000), 0);
            if (n < 0 && errno != EAGAIN) {
                m_out = nullptr;
                m_client.socketDidFail(ErrorDisconnected);
                return;
            }
            if (n > 0) {
                m_out += n;
                m_outSize -= n;
            }
            if (!m_outSize) {
                m_out = nullptr;
                m_client.socketDidSend();
                return;
            }
        }
        if (m_in && (events & (POLLIN | POLLHUP | POLLERR))) {
            ssize_t n = recv(fd, m_in, std::min<size_t>(m_inSize, 1 + rand() % (rand() % 4 ? 32768 : 7)), 0);
            if (n < 0 && errno == EAGAIN)
                return;
            m_in = nullptr;
            if (n < 0)
                m_client.socketDidFail(ErrorDisconnected);
            else
                m_client.socketDidReceive(n);
        }
    }
    int fd { -1 };

private:
    SocketClient& m_client;
    uint8_t* m_in { nullptr };
    size_t m_inSize { 0 };
    const uint8_t* m_out { nullptr };
    size_t m_outSize { 0 };
    int m_error { 0 };
    bool m_didConnect { false };
    bool m_wakes { false };
};
std::list<HostSocket*> HostSocket::all;

static uint32_t now()
{
    return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

class Factory final : public ChannelFactory {
public:
    Channel* openChannel(const std::string& host, uint16_t port, bool isSecure, bool allowsHTTP2, ChannelClient& client, int& error) override
    {
        bool proxied = usesProxy(host);
        auto channel = std::make_unique<SocketChannel>(SocketChannel::Options { host, port, isSecure, allowsHTTP2, proxied && isSecure }, client);
        if (!channel->start(std::make_unique<HostSocket>(proxied ? s_proxyHost : host, proxied ? s_proxyPort : port, channel->socketClient()))) {
            error = ErrorNoMemory;
            return nullptr;
        }
        return channel.release();
    }
    bool usesProxy(const std::string&) override { return s_proxyPort; }
    void scheduleCollection() override { s_collect = true; }
    uint32_t milliseconds() override { return now(); }
};

static int s_active;

class Fetch final : public TransactionClient {
public:
    Fetch(HTTPPool& pool, std::string method, std::string url, int64_t body, int priority)
        : m_pool(pool), m_method(method), m_url(url), m_body(body), m_priority(priority), m_start(now())
    {
        CC_SHA256_Init(&m_sum);
        ++s_active;
    }
    void start()
    {
        Header headers[] = { { "User-Agent", 10, "fetch/1", 7 }, { "Accept", 6, "*/*", 3 } };
        Request r { m_method.data(), m_method.size(), m_url.data(), m_url.size(), headers, 2, m_body >= 0, m_body, 20, m_priority };
        int error;
        m_transaction = m_pool.start(r, *this, error);
        if (!m_transaction)
            didFinish(error);
    }
    void didReceiveStatus(int status, int major, int, const char*, size_t) override { m_status = status; m_major = major; }
    void didReceiveHeader(const char*, size_t, const char*, size_t) override { ++m_headers; }
    void didReceiveAllHeaders() override { }
    DataResult didReceiveData(const uint8_t* data, size_t size) override
    {
        if (s_hold && rand() % s_hold == 0 && !m_isHeld) {
            m_isHeld = true;
            s_tasks.push_back([this] { m_isHeld = false; m_transaction->resume(); });
            return DataResult::Hold;
        }
        if (m_isHeld)
            abort();
        CC_SHA256_Update(&m_sum, data, size);
        m_size += size;
        if (m_url.find("abort") != std::string::npos && m_size > 100000)
            return DataResult::Abort;
        return DataResult::Consumed;
    }
    int readBody(uint8_t* data, size_t size) override { memset(data, 'x', size); return size; }
    bool rewindBody() override { return true; }
    void didFinish(int error) override
    {
        uint8_t digest[32];
        CC_SHA256_Final(digest, &m_sum);
        printf("%s %d h%d %d headers=%d size=%lld sum=%02x%02x%02x%02x time=%u %s\n", m_method.c_str(), error, m_major, m_status, m_headers, (long long)m_size, digest[0], digest[1], digest[2], digest[3], now() - m_start, m_url.c_str());
        --s_active;
        s_tasks.push_back([this] { delete this; });
    }

private:
    HTTPPool& m_pool;
    std::string m_method, m_url;
    int64_t m_body;
    int m_priority;
    uint32_t m_start;
    Transaction* m_transaction { nullptr };
    CC_SHA256_CTX m_sum;
    int64_t m_size { 0 };
    int m_status { 0 }, m_major { 0 }, m_headers { 0 };
    bool m_isHeld { false };
};

static const uint8_t* findRoot(const uint8_t* subject, size_t size, unsigned* position, size_t* rootSize)
{
    // The one root given, by a search for the name in it.
    if (*position || s_root.empty() || !memmem(s_root.data(), s_root.size(), subject, size))
        return nullptr;
    *position = 1;
    *rootSize = s_root.size();
    return s_root.data();
}

int main(int argc, char** argv)
{
    int parallel = 1000;
    for (int i = 1; i + 1 < argc; i += 2) {
        std::string value = argv[i + 1];
        switch (argv[i][1]) {
        case 'p': parallel = atoi(value.c_str()); break;
        case 'h': s_hold = atoi(value.c_str()); break;
        case 'k': {
            std::ifstream file(value, std::ios::binary);
            s_root.assign(std::istreambuf_iterator<char>(file), { });
            break;
        }
        case 'x':
            s_proxyHost = value.substr(0, value.find(':'));
            s_proxyPort = atoi(value.substr(value.find(':') + 1).c_str());
        }
    }
    signal(SIGPIPE, SIG_IGN);
    setvbuf(stdout, nullptr, _IOLBF, 0);
    static const tls_platform platform { [](size_t n) { return calloc(1, n); }, free, [](uint8_t* d, size_t n) { arc4random_buf(d, n); }, [] { return static_cast<int64_t>(time(nullptr)); }, findRoot };
    if (tls_start(&platform))
        return 1;
    Factory factory;
    {
        HTTPPool pool(factory);
        std::string line;
        uint32_t waitUntil = 0, lastCheck = now();
        bool atEnd = false;
        for (;;) {
            while (!atEnd && !waitUntil && s_active < parallel) {
                if (!std::getline(std::cin, line)) {
                    atEnd = true;
                    break;
                }
                std::istringstream words(line);
                std::string method, url;
                int64_t body = -1;
                int priority = 3;
                words >> method >> url;
                if (method.empty())
                    continue;
                if (method == "wait") {
                    waitUntil = now() + atoi(url.c_str());
                    break;
                }
                if (!(words >> body))
                    body = -1;
                if (!(words >> priority))
                    priority = 3;
                (new Fetch(pool, method, url, body, priority))->start();
            }
            if (waitUntil && static_cast<int>(now() - waitUntil) > 0 )
                waitUntil = 0;
            auto tasks = std::exchange(s_tasks, { });
            for (auto& task : tasks)
                task();
            if (std::exchange(s_collect, false))
                pool.collect();
            if (now() - lastCheck > 1000) {
                lastCheck = now();
                pool.checkTimeouts();
            }
            if (atEnd && !s_active && s_tasks.empty() && !s_collect)
                break;
            std::vector<pollfd> fds;
            std::vector<HostSocket*> sockets(HostSocket::all.begin(), HostSocket::all.end());
            bool pending = !s_tasks.empty() || s_collect;
            for (auto* s : sockets) {
                pending |= s->isPending();
                fds.push_back({ s->fd, s->events(), 0 });
            }
            poll(fds.data(), fds.size(), pending ? 0 : 50);
            for (size_t i = 0; i < sockets.size(); ++i) {
                if (sockets[i]->isPending() || fds[i].revents)
                    sockets[i]->step(fds[i].revents);
            }
        }
    }
    printf("connections %d left %zu\n", s_opened, HostSocket::all.size());
    return 0;
}
