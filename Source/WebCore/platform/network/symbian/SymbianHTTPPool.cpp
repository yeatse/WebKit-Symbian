/*
 * Copyright (C) 2026 The symbian-webkit authors.
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include "SymbianHTTPPool.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <nghttp2/nghttp2.h>

namespace WebCore::SymbianNetwork {

static constexpr unsigned maximumConnectionsPerOrigin = 6;
static constexpr unsigned maximumConnections = 32;
static constexpr unsigned maximumRepeats = 2;
static constexpr size_t maximumHeadSize = 512 * 1024;
static constexpr size_t bodyChunkSize = 16 * 1024;
static constexpr size_t sendAheadSize = 64 * 1024;
static constexpr int32_t streamWindowSize = 256 * 1024;
static constexpr int32_t connectionWindowSize = 4 * 1024 * 1024;
static constexpr uint32_t idleTimeout1 = 30 * 1000;
static constexpr uint32_t idleTimeout2 = 90 * 1000;
static constexpr uint32_t connectTimeout = 45 * 1000;
// After this long in silence a connection may be dead without a word.
static constexpr uint32_t suspiciousSilence = 15 * 1000;
static constexpr uint32_t pingTimeout = 8 * 1000;

static char lower(char c)
{
    return c >= 'A' && c <= 'Z' ? c + ('a' - 'A') : c;
}

static bool equalsIgnoringCase(std::string_view a, std::string_view lowercase)
{
    return a.size() == lowercase.size() && std::equal(a.begin(), a.end(), lowercase.begin(), [](char x, char y) { return lower(x) == y; });
}

static std::string_view trim(std::string_view text)
{
    while (!text.empty() && (text.front() == ' ' || text.front() == '\t'))
        text.remove_prefix(1);
    while (!text.empty() && (text.back() == ' ' || text.back() == '\t' || text.back() == '\r'))
        text.remove_suffix(1);
    return text;
}

static bool hasToken(std::string_view list, std::string_view token)
{
    while (!list.empty()) {
        auto comma = list.find(',');
        if (equalsIgnoringCase(trim(list.substr(0, comma)), token))
            return true;
        if (comma == std::string_view::npos)
            break;
        list.remove_prefix(comma + 1);
    }
    return false;
}

class HTTPConnection final : public ChannelClient {
public:
    HTTPConnection(HTTPPool& pool, const HTTPOrigin& origin)
        : m_pool(pool)
        , m_origin(origin)
        , m_lastReceipt(pool.now())
        , m_lastUse(m_lastReceipt)
    {
    }
    ~HTTPConnection()
    {
        nghttp2_session_del(m_session);
    }

    bool open(bool allowsHTTP2, int& error)
    {
        m_channel.reset(m_pool.m_factory.openChannel(m_origin.host, m_origin.port, m_origin.isSecure, allowsHTTP2, *this, error));
        return !!m_channel;
    }

    const HTTPOrigin& origin() const { return m_origin; }
    bool isClosed() const { return m_state == State::Closed; }
    bool isConnecting() const { return m_state == State::Connecting; }
    bool isIdle() const { return m_state == State::Open && !m_transaction && !m_streams; }
    uint32_t lastUse() const { return m_lastUse; }

    bool canTake() const
    {
        if (m_state != State::Open || m_isDraining)
            return false;
        if (!m_session)
            return !m_transaction;
        return m_streams < nghttp2_session_get_remote_settings(m_session, NGHTTP2_SETTINGS_MAX_CONCURRENT_STREAMS) && nghttp2_session_check_request_allowed(m_session);
    }
    bool usesHTTP2() const { return m_session; }
    bool wasUsed() const { return m_wasUsed; }
    bool isDraining() const { return m_isDraining; }

    void take(Transaction&);
    void release(Transaction&);
    void resume(Transaction&, size_t consumed);
    void close(int error);
    void check(uint32_t now);

private:
    enum class State { Connecting, Open, Closed };
    enum class Parse { Head, Length, UntilClose, ChunkSize, ChunkData, ChunkEnd, Trailer };

    // ChannelClient
    void channelDidOpen(bool usesHTTP2) override;
    void channelDidReceive(const uint8_t*, size_t) override;
    void channelDidSend() override;
    void channelDidClose(int error) override { close(error); }

    // HTTP/1.1
    void sendRequest();
    void sendBody();
    void parse(const uint8_t*, size_t);
    bool parseHead();
    void responseDidEnd();
    bool takeLine(const uint8_t*&, size_t&);

    // HTTP/2
    bool startSession();
    bool submit(Transaction&);
    void sendFrames();
    static HTTPConnection& connection(void* user) { return *static_cast<HTTPConnection*>(user); }
    Transaction* transaction(int32_t stream) const { return static_cast<Transaction*>(nghttp2_session_get_stream_user_data(m_session, stream)); }
    static int onHeader(nghttp2_session*, const nghttp2_frame*, const uint8_t*, size_t, const uint8_t*, size_t, uint8_t, void*);
    static int onFrame(nghttp2_session*, const nghttp2_frame*, void*);
    static int onData(nghttp2_session*, uint8_t, int32_t, const uint8_t*, size_t, void*);
    static int onStreamClose(nghttp2_session*, int32_t, uint32_t, void*);
    static nghttp2_ssize readBody(nghttp2_session*, int32_t, uint8_t*, size_t, uint32_t*, nghttp2_data_source*, void*);

    HTTPPool& m_pool;
    HTTPOrigin m_origin;
    std::unique_ptr<Channel> m_channel;
    State m_state { State::Connecting };
    uint32_t m_lastReceipt;
    uint32_t m_lastUse;
    bool m_wasUsed { false }; // A response came over it.
    bool m_isDraining { false };

    Transaction* m_transaction { nullptr };
    Parse m_parse { Parse::Head };
    std::string m_text;
    uint64_t m_remaining { 0 };
    bool m_isPersistent { false };
    bool m_isParsing { false };

    nghttp2_session* m_session { nullptr };
    unsigned m_streams { 0 };
    bool m_isSending { false };
    bool m_waitsForPing { false };
    uint32_t m_pingTime { 0 };
};

// Transaction

Transaction::Transaction(HTTPPool& pool, const Request& request, TransactionClient& client)
    : m_pool(pool)
    , m_client(&client)
    , m_method(request.method, request.methodLength)
    , m_bodySize(request.hasBody ? request.bodySize : 0)
    , m_timeout(request.timeoutSeconds > 0 ? static_cast<uint32_t>(request.timeoutSeconds) * 1000 : 0)
    , m_lastActivity(pool.now())
    , m_priority(request.priority)
    , m_hasBody(request.hasBody)
{
    m_headers.reserve(request.headerCount);
    for (size_t i = 0; i < request.headerCount; ++i) {
        auto& header = request.headers[i];
        m_headers.emplace_back(std::string(header.name, header.nameLength), std::string(header.value, header.valueLength));
    }
}

bool Transaction::parseURL(const Request& request)
{
    std::string_view url(request.url, request.urlLength);
    auto end = url.find("://");
    if (end == std::string_view::npos)
        return false;
    auto scheme = url.substr(0, end);
    m_origin.isSecure = equalsIgnoringCase(scheme, "https");
    if (!m_origin.isSecure && !equalsIgnoringCase(scheme, "http"))
        return false;
    url.remove_prefix(end + 3);
    auto authority = url.substr(0, url.find_first_of("/?#"));
    url.remove_prefix(authority.size());
    url = url.substr(0, url.find('#'));
    if (auto user = authority.rfind('@'); user != std::string_view::npos)
        authority.remove_prefix(user + 1);
    std::string_view port;
    auto colon = authority.rfind(':');
    if (colon != std::string_view::npos && authority.find(']', colon) == std::string_view::npos) {
        port = authority.substr(colon + 1);
        authority = authority.substr(0, colon);
    }
    if (authority.size() > 2 && authority.front() == '[' && authority.back() == ']')
        authority = authority.substr(1, authority.size() - 2);
    if (authority.empty())
        return false;
    unsigned number = 0;
    for (char c : port) {
        if (c < '0' || c > '9' || (number = number * 10 + (c - '0')) > 65535)
            return false;
    }
    m_origin.port = number ? number : m_origin.isSecure ? 443 : 80;
    m_origin.host.resize(authority.size());
    std::transform(authority.begin(), authority.end(), m_origin.host.begin(), lower);
    m_target.clear();
    if (url.empty() || url.front() != '/')
        m_target = "/";
    m_target += url;
    return true;
}

static std::string authorityOf(const HTTPOrigin& origin)
{
    std::string text = origin.host.find(':') == std::string::npos ? origin.host : '[' + origin.host + ']';
    if (origin.port != (origin.isSecure ? 443 : 80))
        text += ':' + std::to_string(origin.port);
    return text;
}

void Transaction::touch()
{
    m_lastActivity = m_pool.now();
}

void Transaction::didReceiveHead(int status, int majorVersion, int minorVersion, const std::string& reason, const std::vector<std::pair<std::string, std::string>>& headers)
{
    m_didReceiveHead = true;
    touch();
    m_client->didReceiveStatus(status, majorVersion, minorVersion, reason.data(), reason.size());
    for (auto& [name, value] : headers) {
        if (!isFinished())
            m_client->didReceiveHeader(name.data(), name.size(), value.data(), value.size());
    }
    if (!isFinished())
        m_client->didReceiveAllHeaders();
}

bool Transaction::didReceiveData(const uint8_t* data, size_t size)
{
    touch();
    if (!m_held.empty()) {
        m_held.insert(m_held.end(), data, data + size);
        return true;
    }
    switch (m_client->didReceiveData(data, size)) {
    case DataResult::Consumed:
        if (m_connection)
            m_connection->resume(*this, size);
        return true;
    case DataResult::Hold:
        m_held.assign(data, data + size);
        return true;
    case DataResult::Abort:
        break;
    }
    return false;
}

void Transaction::didReceiveEnd()
{
    m_didReceiveEnd = true;
    if (m_held.empty())
        finish(ErrorNone);
}

void Transaction::resume()
{
    if (isFinished() || m_held.empty())
        return;
    touch();
    switch (m_client->didReceiveData(m_held.data(), m_held.size())) {
    case DataResult::Hold:
        return;
    case DataResult::Abort:
        finish(ErrorCancelled);
        return;
    case DataResult::Consumed:
        break;
    }
    size_t size = m_held.size();
    m_held = { };
    if (m_didReceiveEnd)
        finish(ErrorNone);
    else if (m_connection)
        m_connection->resume(*this, size);
}

int Transaction::readBody(uint8_t* buffer, size_t size)
{
    touch();
    int64_t remaining = m_bodySize - m_bodyRead;
    if (remaining <= 0)
        return 0;
    int length = m_client->readBody(buffer, static_cast<size_t>(std::min<int64_t>(remaining, size)));
    if (length <= 0)
        return length ? length : ErrorEndOfFile;
    m_bodyRead += length;
    return length;
}

bool Transaction::prepareToRepeat()
{
    if (m_didReceiveHead || m_repeats >= static_cast<int>(maximumRepeats) || isFinished())
        return false;
    if (m_bodyRead && !m_client->rewindBody())
        return false;
    ++m_repeats;
    m_bodyRead = 0;
    m_stream = 0;
    m_status = 0;
    m_remaining = 0;
    m_responseHeaders.clear();
    return true;
}

void Transaction::finish(int error)
{
    if (isFinished())
        return;
    auto* client = std::exchange(m_client, nullptr);
    if (m_connection)
        m_connection->release(*this);
    m_pool.scheduleCollection();
    client->didFinish(error);
}

// HTTPConnection

void HTTPConnection::channelDidOpen(bool usesHTTP2)
{
    if (m_state != State::Connecting)
        return;
    m_state = State::Open;
    m_lastReceipt = m_lastUse = m_pool.now();
    m_pool.m_protocols[m_origin] = usesHTTP2 ? HTTPPool::Protocol::HTTP2 : HTTPPool::Protocol::HTTP1;
    if (usesHTTP2 && !startSession()) {
        close(ErrorCorrupt);
        return;
    }
    m_pool.dispatch();
}

void HTTPConnection::channelDidReceive(const uint8_t* data, size_t size)
{
    if (m_state != State::Open)
        return;
    m_lastReceipt = m_pool.now();
    m_waitsForPing = false;
    if (!m_session) {
        parse(data, size);
        return;
    }
    m_isParsing = true;
    auto result = nghttp2_session_mem_recv2(m_session, data, size);
    m_isParsing = false;
    if (m_state != State::Open)
        return;
    if (result < 0) {
        close(ErrorCorrupt);
        return;
    }
    sendFrames();
    if (m_state == State::Open && !nghttp2_session_want_read(m_session) && !nghttp2_session_want_write(m_session))
        close(ErrorDisconnected);
    m_pool.dispatch();
}

void HTTPConnection::channelDidSend()
{
    if (m_state != State::Open)
        return;
    if (m_session)
        sendFrames();
    else if (m_transaction)
        sendBody();
}

void HTTPConnection::take(Transaction& transaction)
{
    transaction.m_connection = this;
    transaction.touch();
    m_lastUse = m_pool.now();
    if (!m_session) {
        m_transaction = &transaction;
        m_parse = Parse::Head;
        m_text.clear();
        m_isPersistent = false;
        sendRequest();
        return;
    }
    if (!submit(transaction)) {
        transaction.m_connection = nullptr;
        transaction.finish(ErrorNoMemory);
        return;
    }
    if (m_lastUse - m_lastReceipt > suspiciousSilence && !m_waitsForPing) {
        nghttp2_submit_ping(m_session, NGHTTP2_FLAG_NONE, nullptr);
        m_waitsForPing = true;
        m_pingTime = m_lastUse;
    }
    sendFrames();
}

// The transaction is over, for either side.
void HTTPConnection::release(Transaction& transaction)
{
    transaction.m_connection = nullptr;
    m_lastUse = m_pool.now();
    if (m_state == State::Closed)
        return;
    if (m_session) {
        if (!transaction.m_stream)
            return;
        nghttp2_session_set_stream_user_data(m_session, transaction.m_stream, nullptr);
        if (!transaction.m_held.empty())
            nghttp2_session_consume_stream(m_session, transaction.m_stream, transaction.m_held.size());
        if (!transaction.m_didReceiveEnd) {
            nghttp2_submit_rst_stream(m_session, NGHTTP2_FLAG_NONE, transaction.m_stream, NGHTTP2_CANCEL);
            sendFrames();
        }
        return;
    }
    if (m_transaction != &transaction)
        return;
    m_transaction = nullptr;
    if (!transaction.m_didReceiveEnd || !m_isPersistent || transaction.m_bodyRead < transaction.m_bodySize)
        close(ErrorCancelled);
    else {
        m_channel->setReading(true);
        m_pool.dispatch();
    }
}

void HTTPConnection::resume(Transaction& transaction, size_t consumed)
{
    if (m_state != State::Open)
        return;
    if (!m_session) {
        m_channel->setReading(true);
        return;
    }
    nghttp2_session_consume_stream(m_session, transaction.m_stream, consumed);
    sendFrames();
}

void HTTPConnection::close(int error)
{
    if (m_state == State::Closed)
        return;
    bool wasConnecting = m_state == State::Connecting;
    m_state = State::Closed;
    m_pool.scheduleCollection();
    if (wasConnecting) {
        m_pool.connectionDidFail(*this, error);
        return;
    }
    if (m_session) {
        std::vector<Transaction*> orphans;
        for (auto& transaction : m_pool.m_transactions) {
            if (transaction->m_connection == this)
                orphans.push_back(transaction.get());
        }
        for (auto* transaction : orphans) {
            transaction->m_connection = nullptr;
            if (transaction->m_didReceiveEnd)
                continue; // It still holds data.
            bool isRepeatable = transaction->m_method == "GET" || transaction->m_method == "HEAD" || transaction->m_method == "OPTIONS";
            if (isRepeatable)
                m_pool.repeatOrFinish(*transaction, error == ErrorEndOfFile ? ErrorDisconnected : error);
            else
                transaction->finish(error == ErrorEndOfFile ? ErrorDisconnected : error);
        }
    } else if (auto* transaction = std::exchange(m_transaction, nullptr)) {
        transaction->m_connection = nullptr;
        if (transaction->m_didReceiveHead && m_parse == Parse::UntilClose && (error == ErrorEndOfFile || error == ErrorDisconnected))
            transaction->didReceiveEnd();
        else if (!m_wasUsed || transaction->m_didReceiveHead || !m_text.empty())
            transaction->finish(error == ErrorEndOfFile ? ErrorDisconnected : error);
        else
            m_pool.repeatOrFinish(*transaction, error == ErrorEndOfFile ? ErrorDisconnected : error);
    }
    m_pool.dispatch();
}

void HTTPConnection::check(uint32_t now)
{
    switch (m_state) {
    case State::Connecting:
        if (now - m_lastUse > connectTimeout)
            close(ErrorTimedOut);
        return;
    case State::Open:
        if (isIdle()) {
            if (now - m_lastUse > (m_session ? idleTimeout2 : idleTimeout1))
                close(ErrorNone);
        } else if (m_waitsForPing && now - m_pingTime > pingTimeout)
            close(ErrorDisconnected);
        return;
    case State::Closed:
        return;
    }
}

// HTTP/1.1

void HTTPConnection::sendRequest()
{
    auto& transaction = *m_transaction;
    std::string head = transaction.m_method + ' ';
    if (!m_origin.isSecure && m_pool.m_factory.usesProxy(m_origin.host))
        head += "http://" + authorityOf(m_origin);
    head += transaction.m_target;
    head += " HTTP/1.1\r\nHost: ";
    head += authorityOf(m_origin);
    head += "\r\nConnection: keep-alive\r\n";
    for (auto& [name, value] : transaction.m_headers) {
        head += name;
        head += ": ";
        head += value;
        head += "\r\n";
    }
    if (transaction.m_hasBody)
        head += "Content-Length: " + std::to_string(transaction.m_bodySize) + "\r\n";
    head += "\r\n";
    m_channel->send(reinterpret_cast<const uint8_t*>(head.data()), head.size());
    sendBody();
}

void HTTPConnection::sendBody()
{
    while (m_state == State::Open && m_transaction && m_transaction->m_bodyRead < m_transaction->m_bodySize && m_channel->unsentSize() < sendAheadSize) {
        uint8_t buffer[bodyChunkSize];
        auto* transaction = m_transaction;
        int length = transaction->readBody(buffer, sizeof(buffer));
        if (m_transaction != transaction)
            return;
        if (length <= 0) {
            transaction->finish(length);
            return;
        }
        m_channel->send(buffer, length);
    }
}

// Collects a line in m_text; true once it is complete, without its end.
bool HTTPConnection::takeLine(const uint8_t*& data, size_t& size)
{
    auto* end = static_cast<const uint8_t*>(memchr(data, '\n', size));
    size_t length = end ? end - data : size;
    m_text.append(reinterpret_cast<const char*>(data), length);
    data += length + !!end;
    size -= length + !!end;
    if (end && !m_text.empty() && m_text.back() == '\r')
        m_text.pop_back();
    return end;
}

void HTTPConnection::parse(const uint8_t* data, size_t size)
{
    if (!m_transaction) {
        // Nobody asked: often a server's word of a timeout.
        close(ErrorDisconnected);
        return;
    }
    while (size && m_state == State::Open) {
        if (!m_transaction) {
            close(ErrorCorrupt);
            return;
        }
        switch (m_parse) {
        case Parse::Head: {
            // The end of the head may lie across parts.
            size_t before = m_text.size();
            m_text.append(reinterpret_cast<const char*>(data), size);
            size_t at = before > 3 ? before - 3 : 0;
            size_t end = std::string::npos;
            for (at = m_text.find('\n', at); at != std::string::npos; at = m_text.find('\n', at + 1)) {
                size_t next = at + 1;
                if (next < m_text.size() && m_text[next] == '\r')
                    ++next;
                if (next < m_text.size() && m_text[next] == '\n') {
                    end = next + 1;
                    break;
                }
            }
            if (end == std::string::npos) {
                if (m_text.size() > maximumHeadSize)
                    close(ErrorCorrupt);
                return;
            }
            data += end - before;
            size -= end - before;
            m_text.resize(end);
            if (!parseHead())
                return;
            break;
        }
        case Parse::Length:
        case Parse::ChunkData:
        case Parse::UntilClose: {
            size_t length = m_parse == Parse::UntilClose ? size : static_cast<size_t>(std::min<uint64_t>(size, m_remaining));
            auto* transaction = m_transaction;
            bool goesOn = transaction->didReceiveData(data, length);
            if (m_transaction != transaction)
                return;
            if (!goesOn) {
                transaction->finish(ErrorCancelled);
                return;
            }
            if (!transaction->m_held.empty())
                m_channel->setReading(false);
            data += length;
            size -= length;
            if (m_parse == Parse::UntilClose)
                break;
            m_remaining -= length;
            if (m_remaining)
                break;
            if (m_parse == Parse::Length)
                responseDidEnd();
            else
                m_parse = Parse::ChunkEnd;
            break;
        }
        case Parse::ChunkSize: {
            if (!takeLine(data, size)) {
                if (m_text.size() > maximumHeadSize)
                    close(ErrorCorrupt);
                return;
            }
            uint64_t value = 0;
            size_t digits = 0;
            for (char c : m_text) {
                c = lower(c);
                if (c >= '0' && c <= '9')
                    value = value * 16 + (c - '0');
                else if (c >= 'a' && c <= 'f')
                    value = value * 16 + (c - 'a' + 10);
                else
                    break;
                ++digits;
            }
            m_text.clear();
            if (!digits || digits > 15) {
                close(ErrorCorrupt);
                return;
            }
            m_remaining = value;
            m_parse = value ? Parse::ChunkData : Parse::Trailer;
            break;
        }
        case Parse::ChunkEnd:
            if (!takeLine(data, size))
                return;
            if (!m_text.empty()) {
                close(ErrorCorrupt);
                return;
            }
            m_parse = Parse::ChunkSize;
            break;
        case Parse::Trailer: {
            if (!takeLine(data, size)) {
                if (m_text.size() > maximumHeadSize)
                    close(ErrorCorrupt);
                return;
            }
            bool isLast = m_text.empty();
            m_text.clear();
            if (isLast)
                responseDidEnd();
            break;
        }
        }
    }
}

// False when the connection has nothing more to parse.
bool HTTPConnection::parseHead()
{
    std::string_view text(m_text);
    auto takeRow = [&] {
        auto end = text.find('\n');
        auto row = trim(text.substr(0, end));
        text.remove_prefix(end + 1);
        return row;
    };
    std::string_view line;
    while (!text.empty() && line.empty())
        line = takeRow();

    int major = 1, minor = 0, status = 0;
    std::string reason;
    if (line.starts_with("HTTP/")) {
        line.remove_prefix(5);
        auto space = line.find(' ');
        auto version = line.substr(0, space);
        if (!version.empty() && version[0] >= '0' && version[0] <= '9')
            major = version[0] - '0';
        if (version.size() > 2 && version[2] >= '0' && version[2] <= '9')
            minor = version[2] - '0';
        line = space == std::string_view::npos ? std::string_view() : trim(line.substr(space));
        for (; status < 100 && !line.empty() && line[0] >= '0' && line[0] <= '9'; line.remove_prefix(1))
            status = status * 10 + (line[0] - '0');
        reason = trim(line);
    }
    if (status < 100) {
        close(ErrorCorrupt);
        return false;
    }

    std::vector<std::pair<std::string, std::string>> headers;
    bool isChunked = false, closes = false, keeps = false, hasLength = false, isBroken = false;
    uint64_t length = 0;
    while (!text.empty()) {
        bool continues = text[0] == ' ' || text[0] == '\t';
        auto row = takeRow();
        if (row.empty())
            continue;
        if (continues && !headers.empty()) {
            headers.back().second += ' ';
            headers.back().second += row;
            continue;
        }
        auto colon = row.find(':');
        if (!colon || colon == std::string_view::npos)
            continue;
        auto name = trim(row.substr(0, colon));
        auto value = trim(row.substr(colon + 1));
        if (equalsIgnoringCase(name, "transfer-encoding"))
            isChunked |= hasToken(value, "chunked");
        else if (equalsIgnoringCase(name, "connection")) {
            closes |= hasToken(value, "close");
            keeps |= hasToken(value, "keep-alive");
        } else if (equalsIgnoringCase(name, "content-length")) {
            uint64_t number = 0;
            size_t digits = 0;
            for (; digits < value.size() && value[digits] >= '0' && value[digits] <= '9' && digits < 19; ++digits)
                number = number * 10 + (value[digits] - '0');
            // "5, 5" is one length sent twice.
            if (digits) {
                isBroken |= hasLength && number != length;
                hasLength = true;
                length = number;
            }
        }
        headers.emplace_back(name, value);
    }
    m_text.clear();
    if (status < 200)
        return true;
    if (isBroken && !isChunked) {
        close(ErrorCorrupt);
        return false;
    }

    m_isPersistent = major == 1 && minor ? !closes : keeps && !closes;
    auto* transaction = m_transaction;
    bool hasBody = transaction->m_method != "HEAD" && status != 204 && status != 304;
    if (!hasBody)
        length = 0;
    m_remaining = length;
    if (!hasBody || (hasLength && !isChunked))
        m_parse = Parse::Length;
    else if (isChunked)
        m_parse = Parse::ChunkSize;
    else {
        m_parse = Parse::UntilClose;
        m_isPersistent = false;
    }

    transaction->didReceiveHead(status, major, minor, reason, headers);
    if (m_transaction != transaction || m_state != State::Open)
        return false;
    if (m_parse == Parse::Length && !m_remaining)
        responseDidEnd();
    return true;
}

void HTTPConnection::responseDidEnd()
{
    auto* transaction = m_transaction;
    m_parse = Parse::Head;
    m_text.clear();
    m_wasUsed = true;
    transaction->didReceiveEnd();
    // Held data keeps the transaction, but the connection is free.
    if (m_transaction == transaction && !transaction->isFinished())
        release(*transaction);
}

// HTTP/2

bool HTTPConnection::startSession()
{
    nghttp2_session_callbacks* callbacks = nullptr;
    nghttp2_option* option = nullptr;
    if (nghttp2_session_callbacks_new(&callbacks))
        return false;
    nghttp2_session_callbacks_set_on_header_callback(callbacks, onHeader);
    nghttp2_session_callbacks_set_on_frame_recv_callback(callbacks, onFrame);
    nghttp2_session_callbacks_set_on_data_chunk_recv_callback(callbacks, onData);
    nghttp2_session_callbacks_set_on_stream_close_callback(callbacks, onStreamClose);
    bool ok = !nghttp2_option_new(&option);
    if (ok) {
        nghttp2_option_set_no_auto_window_update(option, 1);
        nghttp2_option_set_max_send_header_block_length(option, 256 * 1024);
        ok = !nghttp2_session_client_new2(&m_session, callbacks, this, option);
        nghttp2_option_del(option);
    }
    nghttp2_session_callbacks_del(callbacks);
    if (!ok)
        return false;
    const nghttp2_settings_entry settings[] = {
        { NGHTTP2_SETTINGS_ENABLE_PUSH, 0 },
        { NGHTTP2_SETTINGS_INITIAL_WINDOW_SIZE, streamWindowSize },
        { NGHTTP2_SETTINGS_HEADER_TABLE_SIZE, 16384 },
    };
    nghttp2_submit_settings(m_session, NGHTTP2_FLAG_NONE, settings, std::size(settings));
    nghttp2_session_set_local_window_size(m_session, NGHTTP2_FLAG_NONE, 0, connectionWindowSize);
    sendFrames();
    return m_state == State::Open;
}

bool HTTPConnection::submit(Transaction& transaction)
{
    static constexpr const char* scheme[] = { "http", "https" };
    std::string authority = authorityOf(m_origin);
    std::string priority = "u=" + std::to_string(transaction.m_priority);
    std::string length;
    std::vector<nghttp2_nv> fields;
    fields.reserve(transaction.m_headers.size() + 6);
    auto add = [&](std::string_view name, std::string_view value) {
        fields.push_back({ reinterpret_cast<uint8_t*>(const_cast<char*>(name.data())), reinterpret_cast<uint8_t*>(const_cast<char*>(value.data())),
            name.size(), value.size(), NGHTTP2_NV_FLAG_NONE });
    };
    add(":method", transaction.m_method);
    add(":scheme", scheme[m_origin.isSecure]);
    add(":authority", authority);
    add(":path", transaction.m_target);
    for (auto& [name, value] : transaction.m_headers) {
        // The field names go out in lowercase; HTTP/1.1 does not mind it.
        std::transform(name.begin(), name.end(), name.begin(), lower);
        if (name != "connection" && name != "keep-alive" && name != "proxy-connection" && name != "te" && name != "upgrade")
            add(name, value);
    }
    if (transaction.m_priority != 3)
        add("priority", priority);
    if (transaction.m_hasBody) {
        length = std::to_string(transaction.m_bodySize);
        add("content-length", length);
    }
    nghttp2_data_provider2 provider;
    provider.source.ptr = nullptr;
    provider.read_callback = readBody;
    int32_t stream = nghttp2_submit_request2(m_session, nullptr, fields.data(), fields.size(), transaction.m_bodySize > 0 ? &provider : nullptr, &transaction);
    if (stream < 0)
        return false;
    transaction.m_stream = stream;
    ++m_streams;
    return true;
}

void HTTPConnection::sendFrames()
{
    // Neither may nghttp2 call itself nor be destroyed in a call.
    if (m_isSending || m_isParsing)
        return;
    m_isSending = true;
    while (m_state == State::Open && m_channel->unsentSize() < sendAheadSize) {
        const uint8_t* data = nullptr;
        auto size = nghttp2_session_mem_send2(m_session, &data);
        if (size < 0) {
            m_isSending = false;
            close(ErrorCorrupt);
            return;
        }
        if (!size)
            break;
        m_channel->send(data, size);
    }
    m_isSending = false;
}

nghttp2_ssize HTTPConnection::readBody(nghttp2_session*, int32_t stream, uint8_t* buffer, size_t size, uint32_t* flags, nghttp2_data_source*, void* user)
{
    auto* transaction = connection(user).transaction(stream);
    if (!transaction)
        return NGHTTP2_ERR_TEMPORAL_CALLBACK_FAILURE;
    int length = transaction->readBody(buffer, size);
    if (length < 0) {
        // Its release resets the stream.
        transaction->finish(length);
        return NGHTTP2_ERR_DEFERRED;
    }
    if (transaction->m_bodyRead >= transaction->m_bodySize)
        *flags |= NGHTTP2_DATA_FLAG_EOF;
    return length;
}

int HTTPConnection::onHeader(nghttp2_session*, const nghttp2_frame* frame, const uint8_t* name, size_t nameLength, const uint8_t* value, size_t valueLength, uint8_t, void* user)
{
    auto* transaction = connection(user).transaction(frame->hd.stream_id);
    if (!transaction || transaction->m_didReceiveHead)
        return 0;
    std::string_view nameText(reinterpret_cast<const char*>(name), nameLength);
    std::string_view valueText(reinterpret_cast<const char*>(value), valueLength);
    if (nameText == ":status") {
        transaction->m_status = 0;
        for (char c : valueText.substr(0, 3))
            transaction->m_status = transaction->m_status * 10 + (c - '0');
    } else if (!nameText.starts_with(':')) {
        if (nameText == "content-length")
            transaction->m_remaining = strtoll(std::string(valueText).c_str(), nullptr, 10);
        transaction->m_responseHeaders.emplace_back(nameText, valueText);
    }
    return 0;
}

int HTTPConnection::onFrame(nghttp2_session*, const nghttp2_frame* frame, void* user)
{
    auto& self = connection(user);
    if (frame->hd.type == NGHTTP2_GOAWAY) {
        self.m_isDraining = true;
        return 0;
    }
    if (frame->hd.type != NGHTTP2_HEADERS && frame->hd.type != NGHTTP2_DATA)
        return 0;
    auto* transaction = self.transaction(frame->hd.stream_id);
    if (!transaction)
        return 0;
    if (frame->hd.type == NGHTTP2_HEADERS && !transaction->m_didReceiveHead) {
        auto headers = std::exchange(transaction->m_responseHeaders, { });
        if (transaction->m_status >= 200)
            transaction->didReceiveHead(transaction->m_status, 2, 0, { }, headers);
        // The client may have left.
        transaction = self.transaction(frame->hd.stream_id);
    }
    if (transaction && (frame->hd.flags & NGHTTP2_FLAG_END_STREAM))
        transaction->didReceiveEnd();
    return 0;
}

int HTTPConnection::onData(nghttp2_session* session, uint8_t, int32_t stream, const uint8_t* data, size_t size, void* user)
{
    // A stream that waits for its client does not hold up the others.
    nghttp2_session_consume_connection(session, size);
    auto* transaction = connection(user).transaction(stream);
    if (!transaction)
        nghttp2_session_consume_stream(session, stream, size);
    else {
        transaction->m_remaining -= size;
        if (!transaction->didReceiveData(data, size))
            transaction->finish(ErrorCancelled);
    }
    return 0;
}

int HTTPConnection::onStreamClose(nghttp2_session*, int32_t stream, uint32_t code, void* user)
{
    auto& self = connection(user);
    --self.m_streams;
    self.m_lastUse = self.m_pool.now();
    auto* transaction = self.transaction(stream);
    if (!transaction)
        return 0;
    transaction->m_connection = nullptr;
    transaction->m_stream = 0;
    if (transaction->m_didReceiveEnd)
        return 0; // It still holds data.
    // Some servers end a whole response so.
    if (code == NGHTTP2_NO_ERROR && transaction->m_didReceiveHead && !transaction->m_remaining) {
        transaction->didReceiveEnd();
        return 0;
    }
    if (code == NGHTTP2_HTTP_1_1_REQUIRED) {
        self.m_pool.m_protocols[self.m_origin] = HTTPPool::Protocol::HTTP1;
        self.m_isDraining = true;
    }
    if (code == NGHTTP2_REFUSED_STREAM || code == NGHTTP2_HTTP_1_1_REQUIRED)
        self.m_pool.repeatOrFinish(*transaction, ErrorDisconnected);
    else
        transaction->finish(ErrorDisconnected);
    return 0;
}

// HTTPPool

HTTPPool::HTTPPool(ChannelFactory& factory)
    : m_factory(factory)
{
}

HTTPPool::~HTTPPool() = default;

Transaction* HTTPPool::start(const Request& request, TransactionClient& client, int& error)
{
    auto transaction = std::make_unique<Transaction>(*this, request, client);
    if (!transaction->parseURL(request)) {
        error = ErrorNotSupported;
        return nullptr;
    }
    error = ErrorNone;
    auto* result = transaction.get();
    m_transactions.push_back(std::move(transaction));
    m_queue.insert(std::upper_bound(m_queue.begin(), m_queue.end(), result, [](auto* a, auto* b) { return a->m_priority < b->m_priority; }), result);
    // The caller first learns of the transaction, then of what becomes of it.
    m_dispatchAgain = true;
    scheduleCollection();
    return result;
}

void HTTPPool::cancel(Transaction* transaction)
{
    transaction->m_client = nullptr;
    if (auto* connection = transaction->m_connection)
        connection->release(*transaction);
    // The client may be in a call from this very transaction.
    scheduleCollection();
}

void HTTPPool::collect()
{
    if (m_dispatchAgain)
        dispatch();
    std::erase_if(m_queue, [](auto* transaction) { return transaction->isFinished(); });
    m_transactions.remove_if([](auto& transaction) { return transaction->isFinished(); });
    m_connections.remove_if([](auto& connection) { return connection->isClosed(); });
}

void HTTPPool::dispatch()
{
    if (m_isDispatching) {
        m_dispatchAgain = true;
        return;
    }
    m_isDispatching = true;
    do {
        m_dispatchAgain = false;
        auto queue = std::exchange(m_queue, { });
        for (auto* transaction : queue) {
            if (!transaction->isFinished() && !send(*transaction))
                m_queue.push_back(transaction);
        }
    } while (m_dispatchAgain);
    m_isDispatching = false;
}

// False if the transaction has to wait.
bool HTTPPool::send(Transaction& transaction)
{
    auto& origin = transaction.m_origin;
    unsigned connecting = 0, open = 0, total = 0;
    HTTPConnection* idle = nullptr;
    if (transaction.m_repeats) {
        // A connection was dead already; the others from then may be so too.
        for (auto& connection : m_connections) {
            if (connection->origin() == origin && connection->isIdle() && connection->wasUsed())
                connection->close(ErrorNone);
        }
    }
    for (auto& connection : m_connections) {
        if (connection->isClosed())
            continue;
        ++total;
        if (connection->isIdle() && (!idle || connection->lastUse() - idle->lastUse() > 0x7fffffff))
            idle = connection.get();
        if (connection->origin() != origin)
            continue;
        if (connection->canTake()) {
            connection->take(transaction);
            return true;
        }
        if (connection->usesHTTP2() && !connection->isDraining())
            return false;
        if (connection->isConnecting())
            ++connecting;
        else
            ++open;
    }
    auto protocol = m_protocols.contains(origin) ? m_protocols[origin] : Protocol::Unknown;
    if (!origin.isSecure)
        protocol = Protocol::HTTP1;
    // One connection may be all that an HTTP/2 server needs.
    if (protocol != Protocol::HTTP1 && connecting)
        return false;
    if (connecting + open >= maximumConnectionsPerOrigin)
        return false;
    // Those that connect serve the first in the queue.
    if (connecting) {
        unsigned waiting = 0;
        for (auto* other : m_queue)
            waiting += other->m_origin == origin;
        if (waiting < connecting)
            return false;
    }
    if (total >= maximumConnections) {
        if (!idle)
            return false;
        idle->close(ErrorNone);
    }
    auto connection = std::make_unique<HTTPConnection>(*this, origin);
    int error = ErrorNone;
    if (!connection->open(protocol != Protocol::HTTP1, error)) {
        transaction.finish(error);
        return true;
    }
    m_connections.push_back(std::move(connection));
    return false;
}

void HTTPPool::repeatOrFinish(Transaction& transaction, int error)
{
    if (!transaction.prepareToRepeat()) {
        transaction.finish(error);
        return;
    }
    transaction.touch();
    m_queue.insert(m_queue.begin(), &transaction);
    m_dispatchAgain = true;
    scheduleCollection();
}

void HTTPPool::connectionDidFail(HTTPConnection& failed, int error)
{
    for (auto& connection : m_connections) {
        if (connection.get() != &failed && !connection->isClosed() && connection->origin() == failed.origin())
            return;
    }
    m_protocols.erase(failed.origin());
    // An old session, which is forgotten now, may be why a handshake fails.
    bool mayRepeat = error == ErrorSecureConnectionFailed || error == ErrorDisconnected || error == ErrorEndOfFile;
    std::vector<Transaction*> waiting;
    for (auto& transaction : m_transactions) {
        if (!transaction->isFinished() && !transaction->m_connection && !transaction->m_didReceiveEnd && transaction->m_origin == failed.origin())
            waiting.push_back(transaction.get());
    }
    for (auto* transaction : waiting) {
        if (mayRepeat && !transaction->m_repeats && transaction->prepareToRepeat())
            m_dispatchAgain = true;
        else
            transaction->finish(error == ErrorEndOfFile ? ErrorDisconnected : error);
    }
    scheduleCollection();
}

void HTTPPool::checkTimeouts()
{
    auto time = now();
    std::vector<Transaction*> late;
    for (auto& transaction : m_transactions) {
        if (!transaction->isFinished() && transaction->m_timeout && transaction->m_held.empty() && time - transaction->m_lastActivity >= transaction->m_timeout)
            late.push_back(transaction.get());
    }
    for (auto* transaction : late)
        transaction->finish(ErrorTimedOut);
    std::vector<HTTPConnection*> connections;
    for (auto& connection : m_connections)
        connections.push_back(connection.get());
    for (auto* connection : connections)
        connection->check(time);
}

void HTTPPool::networkDidClose()
{
    std::vector<Transaction*> unfinished;
    for (auto& transaction : m_transactions) {
        if (!transaction->isFinished() && !transaction->m_didReceiveEnd)
            unfinished.push_back(transaction.get());
    }
    for (auto* transaction : unfinished)
        transaction->finish(ErrorDisconnected);
    for (auto& connection : m_connections)
        connection->close(ErrorNone);
    scheduleCollection();
}

} // namespace WebCore::SymbianNetwork
