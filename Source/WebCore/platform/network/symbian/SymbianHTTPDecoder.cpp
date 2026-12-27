/*
 * Copyright (C) 2026 The symbian-webkit authors.
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include "config.h"
#include "SymbianHTTPDecoder.h"

#if USE(SYMBIAN_HTTP)

#include <brotli/decode.h>
#include <zlib.h>

namespace WebCore {

class ZlibDecoder final : public SymbianHTTPDecoder {
public:
    enum class Format { Gzip, Deflate };

    explicit ZlibDecoder(Format format)
        : m_format(format)
    {
    }
    ~ZlibDecoder() final
    {
        if (m_isInitialized)
            inflateEnd(&m_stream);
    }

private:
    bool decode(std::span<const uint8_t>& input, Vector<uint8_t>& output) final
    {
        if (m_isFinished) {
            input = { };
            return true;
        }
        if (!m_isInitialized) {
            if (input.empty())
                return true;
            // Servers send "deflate" both with and without zlib's header.
            bool isRaw = m_format == Format::Deflate && (input[0] & 0x0f) != Z_DEFLATED;
            if (inflateInit2(&m_stream, isRaw ? -MAX_WBITS : MAX_WBITS + 32) != Z_OK)
                return false;
            m_isInitialized = true;
        }
        output.grow(maximumChunkSize);
        m_stream.next_in = const_cast<Bytef*>(input.data());
        m_stream.avail_in = input.size();
        m_stream.next_out = output.mutableSpan().data();
        m_stream.avail_out = output.size();
        int result = inflate(&m_stream, Z_NO_FLUSH);
        input = input.last(m_stream.avail_in);
        output.shrink(output.size() - m_stream.avail_out);
        m_hasMoreOutput = result == Z_OK && !m_stream.avail_out;
        switch (result) {
        case Z_STREAM_END:
            // Another gzip member may follow; anything else is padding.
            if (m_format == Format::Gzip && !input.empty() && input[0] == 0x1f && inflateReset(&m_stream) == Z_OK)
                return true;
            m_isFinished = true;
            input = { };
            return true;
        case Z_OK:
        case Z_BUF_ERROR:
            return true;
        default:
            return false;
        }
    }

    z_stream m_stream { };
    Format m_format;
    bool m_isInitialized { false };
    bool m_isFinished { false };
};

class BrotliDecoder final : public SymbianHTTPDecoder {
public:
    BrotliDecoder()
        : m_state(BrotliDecoderCreateInstance(nullptr, nullptr, nullptr))
    {
    }
    ~BrotliDecoder() final { BrotliDecoderDestroyInstance(m_state); }

private:
    bool decode(std::span<const uint8_t>& input, Vector<uint8_t>& output) final
    {
        if (!m_state)
            return false;
        if (BrotliDecoderIsFinished(m_state)) {
            input = { };
            return true;
        }
        output.grow(maximumChunkSize);
        size_t inputSize = input.size();
        const uint8_t* nextInput = input.data();
        size_t outputSize = output.size();
        uint8_t* nextOutput = output.mutableSpan().data();
        auto result = BrotliDecoderDecompressStream(m_state, &inputSize, &nextInput, &outputSize, &nextOutput, nullptr);
        input = input.last(inputSize);
        output.shrink(output.size() - outputSize);
        m_hasMoreOutput = result == BROTLI_DECODER_RESULT_NEEDS_MORE_OUTPUT;
        return result != BROTLI_DECODER_RESULT_ERROR;
    }

    BrotliDecoderState* m_state;
};

std::unique_ptr<SymbianHTTPDecoder> SymbianHTTPDecoder::create(const String& contentEncoding)
{
    auto encoding = contentEncoding.trim(deprecatedIsSpaceOrNewline);
    if (equalLettersIgnoringASCIICase(encoding, "gzip"_s) || equalLettersIgnoringASCIICase(encoding, "x-gzip"_s))
        return makeUnique<ZlibDecoder>(ZlibDecoder::Format::Gzip);
    if (equalLettersIgnoringASCIICase(encoding, "deflate"_s))
        return makeUnique<ZlibDecoder>(ZlibDecoder::Format::Deflate);
    if (equalLettersIgnoringASCIICase(encoding, "br"_s))
        return makeUnique<BrotliDecoder>();
    return nullptr;
}

} // namespace WebCore

#endif
