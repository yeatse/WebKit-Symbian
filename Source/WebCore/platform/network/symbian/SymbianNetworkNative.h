/*
 * Copyright (C) 2026 The symbian-webkit authors.
 * SPDX-License-Identifier: BSD-2-Clause
 */

// The boundary between WebCore and the engine's HTTP client on the phone's sockets.
// Neither Symbian's nor WTF's headers may appear here.
#pragma once

#include <stddef.h>
#include <stdint.h>

namespace WebCore::SymbianNetwork {

// Codes of the system's error space that WebCore names itself.
enum : int {
    ErrorNone = 0,
    ErrorNotFound = -1,
    ErrorCancelled = -3,
    ErrorNoMemory = -4,
    ErrorNotSupported = -5,
    ErrorArgument = -6,
    ErrorNotReady = -18,
    ErrorCorrupt = -20,
    ErrorEndOfFile = -25,
    ErrorTimedOut = -33,
    ErrorCouldNotConnect = -34,
    ErrorDisconnected = -36,
    ErrorBadName = -28,
    ErrorHostNotFound = -5120,
    ErrorTooManyRedirects = -7300,
    ErrorInvalidCertificate = -7404,
    ErrorSecureConnectionFailed = -7400,
};

struct Header {
    const char* name;
    size_t nameLength;
    const char* value;
    size_t valueLength;
};

struct Request {
    const char* method;
    size_t methodLength;
    const char* url;
    size_t urlLength;
    const Header* headers;
    size_t headerCount;
    bool hasBody;
    int64_t bodySize;
    int timeoutSeconds;
    int priority; // 0, the most urgent, to 7, as in RFC 9218
};

enum class DataResult { Consumed, Hold, Abort };

// Everything below runs on the network thread, client calls included.
class TransactionClient {
public:
    // The status line, then each header field line, then the end of them.
    // A resubmitted request may report them again until the end is reported.
    virtual void didReceiveStatus(int status, int majorVersion, int minorVersion, const char* reason, size_t) = 0;
    virtual void didReceiveHeader(const char* name, size_t nameLength, const char* value, size_t valueLength) = 0;
    virtual void didReceiveAllHeaders() = 0;
    // A part that is held is offered again, whole, after resume().
    virtual DataResult didReceiveData(const uint8_t*, size_t) = 0;
    // Returns the number of bytes read, or a negative value on failure.
    virtual int readBody(uint8_t*, size_t) = 0;
    virtual bool rewindBody() = 0;
    // The last call; the transaction is gone when it returns.
    virtual void didFinish(int error) = 0;

protected:
    ~TransactionClient() = default;
};

class StreamClient {
public:
    virtual void didOpen() = 0;
    virtual void didSendData() = 0;
    virtual void didReceiveData(const uint8_t*, size_t) = 0;
    // The last call; ErrorEndOfFile is an orderly close by the peer.
    virtual void didFinish(int error) = 0;

protected:
    ~StreamClient() = default;
};

class Transaction;
class Stream;

// Runs the network thread's scheduler; work(context) runs after each wake().
int run(void (*work)(void*), void* context);
// Any thread. Calls before run() is ready are not lost.
void wake();

// The connection that sockets use, by the name RConnection::Name() gives; none
// when it closed.
void setConnectionName(const uint16_t*, size_t);

Transaction* startTransaction(const Request&, TransactionClient&, int& error);
void resumeTransaction(Transaction*);
// The client is not called again.
void cancelTransaction(Transaction*);

Stream* openStream(const char* host, size_t hostLength, uint16_t port, bool secure, StreamClient&, int& error);
// The data must stay valid until didSendData(); one send at a time.
void sendToStream(Stream*, const uint8_t*, size_t);
void closeStream(Stream*);

} // namespace WebCore::SymbianNetwork
