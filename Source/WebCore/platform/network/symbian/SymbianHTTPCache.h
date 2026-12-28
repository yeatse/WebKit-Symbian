/*
 * Copyright (C) 2026 The symbian-webkit authors.
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#if USE(SYMBIAN_HTTP)

#include "SharedBuffer.h"
#include <array>
#include <wtf/Function.h>
#include <wtf/WallTime.h>
#include <wtf/text/CString.h>

namespace WebCore {

class CurlResponse;
class ResourceRequest;

// The HTTP cache on the phone's disk. Bodies are kept decoded, and are written
// once the network has been quiet for a while.
namespace SymbianHTTPCache {

using Key = std::array<uint8_t, 20>;
using HeaderList = Vector<std::pair<CString, CString>>;

constexpr size_t maximumBodySize = 4 * 1024 * 1024;
constexpr size_t maximumBytecodeSize = 16 * 1024 * 1024;

struct Entry {
    WTF_DEPRECATED_MAKE_STRUCT_FAST_ALLOCATED(Entry);

    Entry isolatedCopy() const;
    // Whether the request sends what the response depended on.
    bool matches(const HeaderList& requestHeaders) const;
    String header(ASCIILiteral name) const;
    // Takes the header fields of a 304 response and a new lifetime from them.
    void revalidate(const CurlResponse&);

    long statusCode { 0 };
    Vector<String> headers;
    HeaderList varying;
    RefPtr<FragmentedSharedBuffer> body;
    WallTime expiry;
    // The response's age counts from here.
    WallTime birth;
    // The header fields are from before the last revalidation.
    bool hasOldHeaders { false };
};

WEBCORE_EXPORT void initialize(const String& directory);
WEBCORE_EXPORT void clear();
WEBCORE_EXPORT void setMaximumSize(uint64_t);

Key keyFor(const ResourceRequest&);
Key bytecodeKeyFor(const URL&);

// An entry without its body for a response the cache may keep.
std::unique_ptr<Entry> entryFor(const CurlResponse&, const HeaderList& requestHeaders);

// False means that lookup() would find nothing.
bool mayContain(const Key&);
// Calls back on the cache's own thread.
void lookup(const Key&, Function<void(std::unique_ptr<Entry>&&)>&&);
void store(const Key&, std::unique_ptr<Entry>&&);
void didRevalidate(const Key&, const Entry&);
void remove(const Key&);
void didUseNetwork();

} // namespace SymbianHTTPCache

} // namespace WebCore

#endif
