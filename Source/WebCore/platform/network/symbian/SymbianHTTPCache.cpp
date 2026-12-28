/*
 * Copyright (C) 2026 The symbian-webkit authors.
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include "config.h"
#include "SymbianHTTPCache.h"

#if USE(SYMBIAN_HTTP)

#include "CacheValidation.h"
#include "CurlResponse.h"
#include "ResourceRequest.h"
#include "ResourceResponse.h"
#include <wtf/FileHandle.h>
#include <wtf/FileSystem.h>
#include <wtf/HashMap.h>
#include <wtf/Lock.h>
#include <wtf/MonotonicTime.h>
#include <wtf/NeverDestroyed.h>
#include <wtf/SHA1.h>
#include <wtf/WorkQueue.h>
#include <wtf/symbian/SymbianSystem.h>
#include <wtf/text/MakeString.h>
#include <wtf/text/StringToIntegerConversion.h>

namespace WebCore::SymbianHTTPCache {

static constexpr uint32_t fileMagic = 0x31434857;
static constexpr uint32_t indexMagic = 0x31494857;
// That of the phone's own browser.
static constexpr uint64_t defaultMaximumSize = 32 * 1024 * 1024;
static constexpr unsigned clusterSize = 4096;
static constexpr size_t maximumPendingSize = 4 * 1024 * 1024;
static constexpr size_t maximumMetadataSize = 64 * 1024;
static constexpr Seconds quietPeriod = 2_s;
static constexpr unsigned directoryCount = 16;

struct FileHeader {
    uint32_t magic;
    Key key;
    uint32_t metadataSize;
    uint32_t bodySize;
};

struct IndexEntry {
    double expiry { 0 };
    double birth { 0 };
    double lastUse { 0 };
    uint32_t size { 0 }; // On the disk.
    uint32_t hasOldHeaders { 0 };
};

struct IndexRecord {
    IndexEntry entry;
    uint32_t name;
    uint32_t reserved;
};

struct State {
    Lock lock;
    String directory WTF_GUARDED_BY_LOCK(lock);
    HashMap<uint32_t, IndexEntry> index WTF_GUARDED_BY_LOCK(lock);
    HashMap<uint32_t, std::pair<Key, std::unique_ptr<Entry>>> pending WTF_GUARDED_BY_LOCK(lock);
    uint64_t totalSize WTF_GUARDED_BY_LOCK(lock) { 0 };
    uint64_t maximumSize WTF_GUARDED_BY_LOCK(lock) { defaultMaximumSize };
    size_t pendingSize WTF_GUARDED_BY_LOCK(lock) { 0 };
    MonotonicTime lastNetworkUse WTF_GUARDED_BY_LOCK(lock);
    bool isReady WTF_GUARDED_BY_LOCK(lock) { false };
    bool isFlushScheduled WTF_GUARDED_BY_LOCK(lock) { false };
    bool isIndexChanged WTF_GUARDED_BY_LOCK(lock) { false };
    bool isSwept WTF_GUARDED_BY_LOCK(lock) { false };
    unsigned pendingLookups WTF_GUARDED_BY_LOCK(lock) { 0 };
    int thread WTF_GUARDED_BY_LOCK(lock) { 0 }; // The queue's, once it runs.
};

static State& state()
{
    static NeverDestroyed<State> state;
    return state;
}

static WorkQueue& queue()
{
    static NeverDestroyed<Ref<WorkQueue>> queue = WorkQueue::create("HTTPCache"_s, WorkQueue::QOS::Utility);
    return queue.get();
}

// Names a file, so two keys may share one: the file holds the whole key.
static uint32_t nameFor(const Key& key)
{
    uint32_t name;
    memcpySpan(asMutableByteSpan(name), std::span { key }.first(sizeof(name)));
    return std::clamp<uint32_t>(name, 1, std::numeric_limits<uint32_t>::max() - 1);
}

// Names of eight characters take one directory entry on a FAT drive.
static String pathFor(const String& directory, uint32_t name)
{
    return makeString(directory, '/', hex(name % directoryCount, 1), '/', hex(name / directoryCount, 8));
}

static String indexPath(const String& directory)
{
    return makeString(directory, "/index"_s);
}

static std::pair<StringView, StringView> splitHeader(const String& header)
{
    auto separator = header.find(':');
    if (separator == notFound)
        return { header, { } };
    return { StringView { header }.left(separator), StringView { header }.substring(separator + 1).trim(deprecatedIsSpaceOrNewline) };
}

static CString requestHeader(const HeaderList& headers, StringView name)
{
    for (auto& header : headers) {
        if (equalIgnoringASCIICase(StringView { header.first.span() }, name))
            return header.second;
    }
    return ""_span;
}

Entry Entry::isolatedCopy() const
{
    Entry copy;
    copy.statusCode = statusCode;
    copy.headers = headers.map([](auto& header) { return header.isolatedCopy(); });
    copy.varying = varying.map([](auto& header) { return std::pair { CString { header.first.span() }, CString { header.second.span() } }; });
    copy.body = body;
    copy.expiry = expiry;
    copy.birth = birth;
    copy.hasOldHeaders = hasOldHeaders;
    return copy;
}

bool Entry::matches(const HeaderList& requestHeaders) const
{
    for (auto& header : varying) {
        if (requestHeader(requestHeaders, StringView { header.first.span() }) != header.second)
            return false;
    }
    return true;
}

String Entry::header(ASCIILiteral wanted) const
{
    for (auto& header : headers) {
        auto [name, value] = splitHeader(header);
        if (equalIgnoringASCIICase(name, wanted))
            return value.toString();
    }
    return { };
}

static void setLifetime(Entry& entry, const URL& url)
{
    CurlResponse copy;
    copy.url = url;
    copy.statusCode = entry.statusCode;
    copy.headers = entry.headers;
    ResourceResponse response(copy);
    auto now = WallTime::now();
    entry.birth = now - computeCurrentAge(response, now);
    entry.expiry = entry.birth;
    if (!response.cacheControlContainsNoCache())
        entry.expiry += std::min<Seconds>(computeFreshnessLifetimeForHTTPFamily(response, now), 24_h * 365);
}

// What a 304 response says of itself, or should not say.
static bool isUpdatedByRevalidation(StringView name)
{
    return !startsWithLettersIgnoringASCIICase(name, "content-"_s) && !startsWithLettersIgnoringASCIICase(name, "x-content-"_s)
        && !equalLettersIgnoringASCIICase(name, "transfer-encoding"_s) && !equalLettersIgnoringASCIICase(name, "connection"_s)
        && !equalLettersIgnoringASCIICase(name, "keep-alive"_s) && !equalLettersIgnoringASCIICase(name, "x-frame-options"_s);
}

void Entry::revalidate(const CurlResponse& response)
{
    Vector<String> updates;
    for (auto& header : response.headers) {
        auto [name, value] = splitHeader(header);
        if (!value.isNull() && isUpdatedByRevalidation(name))
            updates.append(header.isolatedCopy());
    }
    headers.removeAllMatching([&](auto& old) {
        return updates.containsIf([&](auto& update) {
            return equalIgnoringASCIICase(splitHeader(old).first, splitHeader(update).first);
        });
    });
    headers.appendVector(updates);
    setLifetime(*this, response.url);
    hasOldHeaders = false;
}

std::unique_ptr<Entry> entryFor(const CurlResponse& response, const HeaderList& requestHeaders)
{
    bool isRedirect = false;
    switch (response.statusCode) {
    case 200:
    case 203:
        break;
    case 301:
    case 302:
    case 307:
    case 308:
        isRedirect = true;
        break;
    default:
        return nullptr;
    }

    auto entry = makeUnique<Entry>();
    entry->statusCode = response.statusCode;
    bool hasValidator = false;
    bool hasLifetime = false;
    for (auto& header : response.headers) {
        auto [name, value] = splitHeader(header);
        if (equalLettersIgnoringASCIICase(name, "set-cookie"_s)) {
            // Cookies are not set again, and a redirect that sets one is part of a login.
            if (isRedirect)
                return nullptr;
            continue;
        }
        if (equalLettersIgnoringASCIICase(name, "cache-control"_s)) {
            if (value.containsIgnoringASCIICase("no-store"_s))
                return nullptr;
            hasLifetime |= value.containsIgnoringASCIICase("max-age"_s);
        } else if (equalLettersIgnoringASCIICase(name, "expires"_s))
            hasLifetime = true;
        else if (equalLettersIgnoringASCIICase(name, "etag"_s) || equalLettersIgnoringASCIICase(name, "last-modified"_s))
            hasValidator = true;
        else if (equalLettersIgnoringASCIICase(name, "vary"_s)) {
            for (auto part : value.split(',')) {
                auto varying = part.trim(deprecatedIsSpaceOrNewline);
                if (varying == "*"_s)
                    return nullptr;
                // Bodies are kept decoded.
                if (!equalLettersIgnoringASCIICase(varying, "accept-encoding"_s))
                    entry->varying.append({ varying.utf8(), requestHeader(requestHeaders, varying) });
            }
        }
        entry->headers.append(header.isolatedCopy());
    }
    if (isRedirect && !hasLifetime && response.statusCode != 301 && response.statusCode != 308)
        return nullptr;

    setLifetime(*entry, response.url);
    if (isRedirect) {
        hasValidator = false;
        entry->expiry = std::min(entry->expiry, entry->birth + 24_h * 7);
    }
    if (entry->expiry <= WallTime::now() && !hasValidator)
        return nullptr;
    return entry;
}

static Key keyFor(const String& kind, const URL& url)
{
    SHA1 sha1;
    sha1.addUTF8Bytes(kind);
    sha1.addUTF8Bytes("\n"_s);
    sha1.addUTF8Bytes(url.stringWithoutFragmentIdentifier());
    Key key;
    SHA1::Digest digest;
    sha1.computeHash(digest);
    std::copy(digest.begin(), digest.end(), key.begin());
    return key;
}

Key keyFor(const ResourceRequest& request)
{
    return keyFor(request.cachePartition(), request.url());
}

Key bytecodeKeyFor(const URL& url)
{
    return keyFor("\nbytecode"_s, url);
}

static void removeFromIndex(State& state, uint32_t name) WTF_REQUIRES_LOCK(state.lock)
{
    auto iterator = state.index.find(name);
    if (iterator == state.index.end())
        return;
    state.totalSize -= iterator->value.size;
    state.index.remove(iterator);
    state.isIndexChanged = true;
}

static void readIndex()
{
    auto& state = SymbianHTTPCache::state();
    String directory;
    {
        Locker locker { state.lock };
        directory = state.directory.isolatedCopy();
    }
    HashMap<uint32_t, IndexEntry> index;
    uint64_t totalSize = 0;
    bool isValid = false;
    if (auto data = FileSystem::readEntireFile(indexPath(directory)); data && data->size() >= sizeof(uint32_t) * 2) {
        uint32_t header[2];
        memcpySpan(asMutableByteSpan(header), data->span().first(sizeof(header)));
        if (header[0] == indexMagic && data->size() == sizeof(header) + header[1] * sizeof(IndexRecord)) {
            isValid = true;
            for (uint32_t i = 0; i < header[1]; ++i) {
                IndexRecord record;
                memcpySpan(asMutableByteSpan(record), data->span().subspan(sizeof(header) + i * sizeof(record), sizeof(record)));
                if (record.name && record.name != std::numeric_limits<uint32_t>::max() && index.add(record.name, record.entry).isNewEntry)
                    totalSize += record.entry.size;
            }
        }
    }
    if (!isValid)
        FileSystem::deleteNonEmptyDirectory(directory);
    for (unsigned i = 0; i < directoryCount && !isValid; ++i)
        FileSystem::makeAllDirectories(makeString(directory, '/', hex(i, 1)));

    Locker locker { state.lock };
    state.index = WTF::move(index);
    state.totalSize = totalSize;
    state.isReady = true;
}

static void writeIndex()
{
    auto& state = SymbianHTTPCache::state();
    Vector<uint8_t> data;
    String path;
    {
        Locker locker { state.lock };
        if (!std::exchange(state.isIndexChanged, false))
            return;
        path = indexPath(state.directory);
        uint32_t header[2] { indexMagic, state.index.size() };
        data.reserveInitialCapacity(sizeof(header) + header[1] * sizeof(IndexRecord));
        data.append(asByteSpan(header));
        for (auto& [name, entry] : state.index) {
            IndexRecord record { entry, name, 0 };
            data.append(asByteSpan(record));
        }
    }
    FileSystem::overwriteEntireFile(path, data.span());
}

static void evict()
{
    auto& state = SymbianHTTPCache::state();
    String directory;
    {
        Locker locker { state.lock };
        directory = state.directory.isolatedCopy();
    }
    auto freeSpace = FileSystem::volumeFreeSpace(directory).value_or(0);
    Vector<String> paths;
    {
        Locker locker { state.lock };
        uint64_t limit = std::min(state.maximumSize, (freeSpace + state.totalSize) / 4);
        if (state.totalSize <= limit)
            return;
        Vector<std::pair<double, uint32_t>> entries;
        for (auto& [name, entry] : state.index)
            entries.append({ entry.lastUse, name });
        std::ranges::sort(entries);
        for (auto& entry : entries) {
            if (state.totalSize <= limit / 10 * 9)
                break;
            removeFromIndex(state, entry.second);
            paths.append(pathFor(state.directory, entry.second));
        }
    }
    for (auto& path : paths)
        FileSystem::deleteFile(path);
}

// Deletes what is not in the index: files written shortly before the process was killed.
static void sweep()
{
    auto& state = SymbianHTTPCache::state();
    String directory;
    {
        Locker locker { state.lock };
        if (!state.isReady || std::exchange(state.isSwept, true))
            return;
        directory = state.directory.isolatedCopy();
    }
    for (unsigned i = 0; i < directoryCount; ++i) {
        for (auto& file : FileSystem::listDirectory(makeString(directory, '/', hex(i, 1)))) {
            auto quotient = parseInteger<uint32_t>(file, 16);
            uint32_t name = quotient.value_or(0) * directoryCount + i;
            if (quotient) {
                Locker locker { state.lock };
                if (state.index.contains(name))
                    continue;
            }
            FileSystem::deleteFile(makeString(directory, '/', hex(i, 1), '/', file));
        }
    }
}

static void appendLine(Vector<uint8_t>& data, std::span<const char> line)
{
    data.append(byteCast<uint8_t>(line));
    data.append('\n');
}

static bool writeEntry(const String& path, const Key& key, const Entry& entry, uint32_t& size)
{
    Vector<uint8_t> data(sizeof(FileHeader));
    appendLine(data, String::number(entry.statusCode).latin1().span());
    appendLine(data, String::number(entry.varying.size()).latin1().span());
    for (auto& header : entry.varying) {
        appendLine(data, header.first.span());
        appendLine(data, header.second.span());
    }
    for (auto& header : entry.headers)
        appendLine(data, header.latin1().span());
    FileHeader header { fileMagic, key, static_cast<uint32_t>(data.size() - sizeof(FileHeader)), static_cast<uint32_t>(entry.body->size()) };
    if (header.metadataSize > maximumMetadataSize)
        return false;
    memcpySpan(data.mutableSpan().first(sizeof(header)), asByteSpan(header));

    auto file = FileSystem::openFile(path, FileSystem::FileOpenMode::Truncate);
    if (!file)
        return false;
    size = roundUpToMultipleOf<clusterSize>(data.size() + entry.body->size());
    Ref body = entry.body->makeContiguous();
    return file.write(data.span()) == data.size() && (body->isEmpty() || file.write(body->span()) == body->size());
}

static std::unique_ptr<Entry> readEntry(const String& path, const Key& key)
{
    auto file = FileSystem::openFile(path, FileSystem::FileOpenMode::Read);
    FileHeader header;
    if (!file || file.read(asMutableByteSpan(header)) != sizeof(header) || header.magic != fileMagic || header.key != key
        || header.metadataSize > maximumMetadataSize || header.bodySize > maximumBytecodeSize)
        return nullptr;
    Vector<uint8_t> metadata(header.metadataSize);
    Vector<uint8_t> body(header.bodySize);
    if (file.read(metadata.mutableSpan()) != metadata.size() || (body.size() && file.read(body.mutableSpan()) != body.size()))
        return nullptr;

    auto lines = StringView { byteCast<Latin1Character>(metadata.span()) }.splitAllowingEmptyEntries('\n');
    auto iterator = lines.begin();
    auto nextLine = [&] {
        StringView line;
        if (iterator != lines.end()) {
            line = *iterator;
            ++iterator;
        }
        return line;
    };
    auto entry = makeUnique<Entry>();
    entry->statusCode = parseInteger<int>(nextLine()).value_or(0);
    auto varyingCount = parseInteger<unsigned>(nextLine()).value_or(0);
    while (varyingCount-- && iterator != lines.end()) {
        auto name = nextLine().toString().latin1();
        entry->varying.append({ WTF::move(name), nextLine().toString().latin1() });
    }
    while (iterator != lines.end()) {
        if (auto line = nextLine(); !line.isEmpty())
            entry->headers.append(line.toString());
    }
    if (!entry->statusCode)
        return nullptr;
    entry->body = SharedBuffer::create(WTF::move(body));
    return entry;
}

static void scheduleFlush(State&, Seconds) WTF_REQUIRES_LOCK(state().lock);

static void didWrite(const Key& key, const Entry* pendingEntry, uint32_t size)
{
    auto& state = SymbianHTTPCache::state();
    Locker locker { state.lock };
    auto name = nameFor(key);
    removeFromIndex(state, name);
    if (auto iterator = state.pending.find(name); iterator != state.pending.end() && iterator->value.second.get() == pendingEntry) {
        auto& written = *iterator->value.second;
        if (size) {
            state.index.set(name, IndexEntry { written.expiry.secondsSinceEpoch().value(), written.birth.secondsSinceEpoch().value(), WallTime::now().secondsSinceEpoch().value(), size, written.hasOldHeaders });
            state.totalSize += size;
            state.isIndexChanged = true;
        }
        state.pendingSize -= written.body->size();
        state.pending.remove(iterator);
    }
}

static void flush()
{
    auto& state = SymbianHTTPCache::state();
    Key key;
    std::unique_ptr<Entry> entry;
    const Entry* pendingEntry = nullptr;
    String path;
    {
        Locker locker { state.lock };
        state.isFlushScheduled = false;
        auto quietTime = MonotonicTime::now() - state.lastNetworkUse;
        if (quietTime < quietPeriod && state.pendingSize < maximumPendingSize) {
            scheduleFlush(state, quietPeriod - quietTime);
            return;
        }
        if (auto iterator = state.pending.begin(); iterator != state.pending.end()) {
            key = iterator->value.first;
            // It stays in the list, for lookup(), until it is written.
            pendingEntry = iterator->value.second.get();
            entry = makeUnique<Entry>(pendingEntry->isolatedCopy());
            path = pathFor(state.directory, iterator->key);
        }
    }
    if (!entry) {
        evict();
        writeIndex();
        sweep();
        return;
    }

    uint32_t size = 0;
    bool isWritten = writeEntry(path, key, *entry, size);
    if (!isWritten)
        FileSystem::deleteFile(path);

    didWrite(key, pendingEntry, isWritten ? size : 0);
    evict();
    Locker locker { state.lock };
    scheduleFlush(state, 0_s);
}

static void scheduleFlush(State& state, Seconds delay)
{
    if (std::exchange(state.isFlushScheduled, true))
        return;
    if (delay > 0_s)
        queue().dispatchAfter(delay, flush);
    else
        queue().dispatch(flush);
}

void initialize(const String& directory)
{
    {
        auto& state = SymbianHTTPCache::state();
        Locker locker { state.lock };
        state.directory = directory.isolatedCopy();
    }
    queue().dispatch([] {
        {
            auto& state = SymbianHTTPCache::state();
            Locker locker { state.lock };
            state.thread = WTF::SymbianSystem::openCurrentThread();
            if (state.pendingLookups)
                WTF::SymbianSystem::setThreadSharesUIPriority(state.thread, true);
        }
        readIndex();
    });
}

// The queue writes behind the page's back, but the page waits for what it reads.
static void setLookupIsPending(bool pending)
{
    auto& state = SymbianHTTPCache::state();
    Locker locker { state.lock };
    if (pending ? !state.pendingLookups++ : !--state.pendingLookups)
        WTF::SymbianSystem::setThreadSharesUIPriority(state.thread, pending);
}

void clear()
{
    queue().dispatch([] {
        auto& state = SymbianHTTPCache::state();
        String directory;
        {
            Locker locker { state.lock };
            state.index.clear();
            state.pending.clear();
            state.pendingSize = 0;
            state.totalSize = 0;
            directory = state.directory.isolatedCopy();
        }
        // Without its index, a cache that is only partly deleted is not used.
        FileSystem::deleteFile(indexPath(directory));
        readIndex();
    });
}

void setMaximumSize(uint64_t size)
{
    auto& state = SymbianHTTPCache::state();
    Locker locker { state.lock };
    if (std::exchange(state.maximumSize, size) != size)
        scheduleFlush(state, quietPeriod);
}

bool mayContain(const Key& key)
{
    auto& state = SymbianHTTPCache::state();
    Locker locker { state.lock };
    if (state.directory.isNull())
        return false;
    auto name = nameFor(key);
    return !state.isReady || state.index.contains(name) || state.pending.contains(name);
}

void lookup(const Key& key, Function<void(std::unique_ptr<Entry>&&)>&& completion)
{
    setLookupIsPending(true);
    queue().dispatch([key, completion = WTF::move(completion)] {
        auto& state = SymbianHTTPCache::state();
        auto name = nameFor(key);
        std::unique_ptr<Entry> entry;
        String path;
        IndexEntry indexEntry;
        {
            Locker locker { state.lock };
            if (auto iterator = state.pending.find(name); iterator != state.pending.end()) {
                if (iterator->value.first == key)
                    entry = makeUnique<Entry>(iterator->value.second->isolatedCopy());
            } else if (auto iterator = state.index.find(name); iterator != state.index.end()) {
                iterator->value.lastUse = WallTime::now().secondsSinceEpoch().value();
                indexEntry = iterator->value;
                path = pathFor(state.directory, name);
            }
        }
        if (!entry && !path.isNull()) {
            entry = readEntry(path, key);
            if (entry) {
                entry->expiry = WallTime::fromRawSeconds(indexEntry.expiry);
                entry->birth = WallTime::fromRawSeconds(indexEntry.birth);
                entry->hasOldHeaders = indexEntry.hasOldHeaders;
            } else {
                {
                    Locker locker { state.lock };
                    removeFromIndex(state, name);
                }
                FileSystem::deleteFile(path);
            }
        }
        completion(WTF::move(entry));
        setLookupIsPending(false);
    });
}

void store(const Key& key, std::unique_ptr<Entry>&& entry)
{
    auto& state = SymbianHTTPCache::state();
    Locker locker { state.lock };
    if (state.directory.isNull())
        return;
    if (!entry->body)
        entry->body = SharedBuffer::create();
    auto name = nameFor(key);
    if (auto iterator = state.pending.find(name); iterator != state.pending.end())
        state.pendingSize -= iterator->value.second->body->size();
    state.pendingSize += entry->body->size();
    state.pending.set(name, std::pair { key, WTF::move(entry) });
    scheduleFlush(state, quietPeriod);
}

void didRevalidate(const Key& key, const Entry& entry)
{
    auto& state = SymbianHTTPCache::state();
    Locker locker { state.lock };
    auto name = nameFor(key);
    if (auto iterator = state.pending.find(name); iterator != state.pending.end()) {
        if (iterator->value.first == key) {
            iterator->value.second->expiry = entry.expiry;
            iterator->value.second->birth = entry.birth;
            iterator->value.second->hasOldHeaders = true;
        }
    } else if (auto iterator = state.index.find(name); iterator != state.index.end()) {
        iterator->value.expiry = entry.expiry.secondsSinceEpoch().value();
        iterator->value.birth = entry.birth.secondsSinceEpoch().value();
        iterator->value.hasOldHeaders = true;
        state.isIndexChanged = true;
        scheduleFlush(state, quietPeriod);
    }
}

void remove(const Key& key)
{
    auto& state = SymbianHTTPCache::state();
    Locker locker { state.lock };
    auto name = nameFor(key);
    if (auto iterator = state.pending.find(name); iterator != state.pending.end()) {
        state.pendingSize -= iterator->value.second->body->size();
        state.pending.remove(iterator);
    }
    if (!state.index.contains(name))
        return;
    removeFromIndex(state, name);
    queue().dispatch([name] {
        auto& state = SymbianHTTPCache::state();
        String path;
        {
            Locker locker { state.lock };
            if (state.index.contains(name))
                return;
            path = pathFor(state.directory, name);
        }
        FileSystem::deleteFile(path);
    });
}

void didUseNetwork()
{
    auto& state = SymbianHTTPCache::state();
    Locker locker { state.lock };
    state.lastNetworkUse = MonotonicTime::now();
}

} // namespace WebCore::SymbianHTTPCache

#endif
