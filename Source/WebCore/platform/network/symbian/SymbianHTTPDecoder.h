/*
 * Copyright (C) 2026 The symbian-webkit authors.
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#if USE(SYMBIAN_HTTP)

#include <span>
#include <wtf/Vector.h>
#include <wtf/text/WTFString.h>

namespace WebCore {

// Decodes a Content-Encoding a bounded chunk at a time.
class SymbianHTTPDecoder {
    WTF_DEPRECATED_MAKE_FAST_ALLOCATED(SymbianHTTPDecoder);
public:
    static constexpr auto acceptEncoding = "gzip, deflate, br"_s;
    static constexpr size_t maximumChunkSize = 32 * 1024;

    // Null if the content needs no decoding, or none this port knows.
    static std::unique_ptr<SymbianHTTPDecoder> create(const String& contentEncoding);
    virtual ~SymbianHTTPDecoder() = default;

    // Appends one chunk at most and advances the input past what it used.
    virtual bool decode(std::span<const uint8_t>& input, Vector<uint8_t>& output) = 0;
    bool hasMoreOutput() const { return m_hasMoreOutput; }

protected:
    bool m_hasMoreOutput { false };
};

} // namespace WebCore

#endif
