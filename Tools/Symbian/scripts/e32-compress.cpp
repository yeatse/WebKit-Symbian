// Compresses an E32 image with Symbian's byte-pair scheme, the one of the
// programs in the phones' ROFS: each 4 KB page on its own, so that the kernel
// can still page the code in from the file on demand.
//
//   e32-compress IMAGE        rewrites the image
//   e32-compress --check IMAGE ORIGINAL
//
// After the unchanged header come the code and the rest of the image, each as
// a table (its size, the decompressed size, the number of pages and the size
// of every page) with the compressed pages behind it.
#include <algorithm>
#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iterator>
#include <string>
#include <thread>
#include <vector>

using Bytes = std::vector<uint8_t>;

namespace {

constexpr size_t kPageSize = 4096;
constexpr size_t kTableHeader = 10;
constexpr size_t kHeaderCrc = 0x14, kCompression = 0x1c, kCodeSize = 0x30;
constexpr size_t kCodeOffset = 0x64, kUncompressedSize = 0x7c;
constexpr uint32_t kBytePair = 0x102822aa;
constexpr uint32_t kCrcInitializer = 0xc90fdaa2;

[[noreturn]] void fail(const std::string& message)
{
    fprintf(stderr, "e32-compress: %s\n", message.c_str());
    exit(1);
}

uint32_t read32(const Bytes& bytes, size_t offset)
{
    if (offset + 4 > bytes.size())
        fail("truncated image");
    return bytes[offset] | bytes[offset + 1] << 8 | bytes[offset + 2] << 16 | uint32_t(bytes[offset + 3]) << 24;
}

void write32(Bytes& bytes, size_t offset, uint32_t value)
{
    for (int i = 0; i < 4; ++i)
        bytes[offset + i] = value >> 8 * i;
}

uint32_t headerCrc(Bytes header)
{
    write32(header, kHeaderCrc, kCrcInitializer);
    uint32_t crc = 0;
    for (uint8_t byte : header) {
        crc ^= byte;
        for (int bit = 0; bit < 8; ++bit)
            crc = crc >> 1 ^ (crc & 1 ? 0xedb88320 : 0);
    }
    return crc;
}

struct Token {
    bool used = false;
    uint8_t first = 0, second = 0;
};

// A page is the number of tokens, the marker, the tokens and the data. A token
// stands for two bytes, which may be tokens too; the marker precedes bytes
// that stand for themselves although they are a token or the marker.
class PageCompressor {
public:
    Bytes compress(const uint8_t* page, size_t size)
    {
        Bytes data;
        uint32_t frequency[256] = {};
        bool reserved[256] = {};
        Token tokens[256];
        int tokenCount = 0;
        for (size_t i = 0; i < size; ++i)
            ++frequency[page[i]];
        auto leastFrequent = [&] {
            int best = -1;
            for (int byte = 0; byte < 256; ++byte) {
                if (!reserved[byte] && (best < 0 || frequency[byte] < frequency[best]))
                    best = byte;
            }
            return best;
        };

        const int marker = leastFrequent();
        reserved[marker] = true;
        for (size_t i = 0; i < size; ++i) {
            if (page[i] == marker)
                data.push_back(marker);
            data.push_back(page[i]);
        }

        while (tokenCount < 255) {
            const int code = leastFrequent();
            if (code < 0)
                break;
            int pair = 0;
            const int count = mostFrequentPair(data, marker, frequency, pair);
            if (count - int(frequency[code]) <= (tokenCount < 32 ? 3 : 2))
                break;
            const uint8_t first = pair & 0xff, second = pair >> 8;
            tokens[code] = { true, first, second };
            ++tokenCount;
            reserved[code] = reserved[first] = reserved[second] = true;

            size_t out = 0;
            Bytes next(data.size() + frequency[code]);
            for (size_t i = 0; i < data.size(); ++i) {
                if (data[i] == marker) {
                    next[out++] = marker;
                    next[out++] = data[++i];
                } else if (data[i] == code) {
                    next[out++] = marker;
                    next[out++] = code;
                } else if (data[i] == first && i + 1 < data.size() && data[i + 1] == second) {
                    next[out++] = code;
                    ++i;
                } else
                    next[out++] = data[i];
            }
            next.resize(out);
            data = std::move(next);
        }

        Bytes result { uint8_t(tokenCount) };
        if (tokenCount) {
            result.push_back(marker);
            if (tokenCount >= 32) {
                for (int i = 0; i < 256; i += 8) {
                    int mask = 0;
                    for (int bit = 0; bit < 8; ++bit)
                        mask |= tokens[i + bit].used << bit;
                    result.push_back(mask);
                }
            }
            for (int code = 0; code < 256; ++code) {
                if (!tokens[code].used)
                    continue;
                if (tokenCount < 32)
                    result.push_back(code);
                result.push_back(tokens[code].first);
                result.push_back(tokens[code].second);
            }
            result.insert(result.end(), data.begin(), data.end());
        }
        // Without tokens there is no marker either.
        if (!tokenCount || result.size() > size) {
            result.assign(1, 0);
            result.insert(result.end(), page, page + size);
        }
        return result;
    }

private:
    int mostFrequentPair(const Bytes& data, int marker, const uint32_t* frequency, int& pair)
    {
        std::vector<uint16_t>& seen = m_seen;
        seen.clear();
        int last = -1;
        for (size_t i = 0; i + 1 < data.size(); ++i) {
            if (data[i] == marker || data[i + 1] == marker) {
                i += data[i] == marker ? 1 : 2;
                last = -1;
                continue;
            }
            const int current = data[i] | data[i + 1] << 8;
            // Three equal bytes hold one replaceable pair, not two.
            if (current == last) {
                last = -1;
                continue;
            }
            last = current;
            if (!m_count[current]++)
                seen.push_back(current);
        }
        int best = 0;
        uint32_t bestRarity = 0;
        for (uint16_t candidate : seen) {
            const int count = m_count[candidate];
            m_count[candidate] = 0;
            const uint32_t rarity = frequency[candidate & 0xff] + frequency[candidate >> 8];
            if (count > best || (count == best && rarity < bestRarity)) {
                best = count;
                bestRarity = rarity;
                pair = candidate;
            }
        }
        return best;
    }

    std::vector<uint16_t> m_count = std::vector<uint16_t>(0x10000);
    std::vector<uint16_t> m_seen;
};

// Follows BytePairDecompress of the kernel, with its limits.
bool decompressPage(const uint8_t* in, size_t size, uint8_t* out, size_t outSize)
{
    const uint8_t* end = in + size;
    const uint8_t* outEnd = out + outSize;
    Token tokens[256];
    int marker = -1;
    if (in == end)
        return false;
    if (int count = *in++) {
        if (end - in < 1 + (count < 32 ? 3 * count : 32 + 2 * count))
            return false;
        marker = *in++;
        if (count < 32) {
            for (; count; --count, in += 3)
                tokens[in[0]] = { true, in[1], in[2] };
        } else {
            const uint8_t* mask = in;
            in += 32;
            for (int code = 0; code < 256; ++code) {
                if (mask[code >> 3] >> (code & 7) & 1) {
                    if (!count--)
                        return false;
                    tokens[code] = { true, in[0], in[1] };
                    in += 2;
                }
            }
            if (count)
                return false;
        }
        if (tokens[marker].used)
            return false;
    }
    uint8_t stack[256];
    while (in < end) {
        int depth = 0;
        int byte = *in++;
        if (byte == marker) {
            if (in == end || out == outEnd)
                return false;
            *out++ = *in++;
            continue;
        }
        for (;;) {
            for (; tokens[byte].used; byte = tokens[byte].first) {
                if (depth == 256)
                    return false;
                stack[depth++] = tokens[byte].second;
            }
            if (out == outEnd || byte == marker)
                return false;
            *out++ = byte;
            if (!depth)
                break;
            byte = stack[--depth];
        }
    }
    return out == outEnd;
}

Bytes compressSection(const uint8_t* data, size_t size)
{
    const size_t count = (size + kPageSize - 1) / kPageSize;
    if (count > 0xffff)
        fail("too many pages");
    std::vector<Bytes> pages(count);
    std::atomic<size_t> next { 0 };
    std::vector<std::thread> threads;
    for (unsigned i = 0; i < std::max(1u, std::thread::hardware_concurrency()); ++i) {
        threads.emplace_back([&] {
            PageCompressor compressor;
            for (size_t page; (page = next++) < count;)
                pages[page] = compressor.compress(data + page * kPageSize, std::min(kPageSize, size - page * kPageSize));
        });
    }
    for (auto& thread : threads)
        thread.join();

    Bytes result(kTableHeader);
    write32(result, 4, size);
    result[8] = count;
    result[9] = count >> 8;
    for (const Bytes& page : pages) {
        result.push_back(page.size());
        result.push_back(page.size() >> 8);
    }
    for (const Bytes& page : pages)
        result.insert(result.end(), page.begin(), page.end());
    write32(result, 0, result.size());
    return result;
}

void decompressSection(const Bytes& image, size_t& position, Bytes& output)
{
    const size_t start = position;
    const size_t stored = read32(image, position);
    const size_t size = read32(image, position + 4);
    const size_t count = read32(image, position + 6) >> 16;
    const size_t table = position + kTableHeader;
    position = table + 2 * count;
    if (position > image.size() || count != (size + kPageSize - 1) / kPageSize)
        fail("invalid page table");
    for (size_t page = 0; page < count; ++page) {
        const size_t length = image[table + 2 * page] | image[table + 2 * page + 1] << 8;
        const size_t expected = std::min(kPageSize, size - page * kPageSize);
        const size_t offset = output.size();
        output.resize(offset + expected);
        if (position + length > image.size() || !decompressPage(&image[position], length, &output[offset], expected))
            fail("invalid page");
        position += length;
    }
    if (position != start + stored)
        fail("invalid section size");
}

Bytes load(const char* path)
{
    std::ifstream file(path, std::ios::binary);
    if (!file)
        fail(std::string("cannot read ") + path);
    Bytes bytes { std::istreambuf_iterator<char>(file), {} };
    if (bytes.size() < 0x9c || memcmp(&bytes[0x10], "EPOC", 4))
        fail(std::string(path) + " is not an E32 image");
    return bytes;
}

Bytes expand(const Bytes& image)
{
    const size_t header = read32(image, kCodeOffset);
    if (read32(image, kCompression) != kBytePair || header > image.size())
        fail("not a byte-pair image");
    Bytes result(image.begin(), image.begin() + header);
    size_t position = header;
    decompressSection(image, position, result);
    if (result.size() != header + read32(image, kCodeSize))
        fail("the first section is not the code");
    if (position < image.size())
        decompressSection(image, position, result);
    if (position != image.size() || result.size() != header + read32(image, kUncompressedSize))
        fail("invalid image size");
    write32(result, kCompression, 0);
    Bytes start(result.begin(), result.begin() + header);
    write32(result, kHeaderCrc, headerCrc(start));
    return result;
}

} // namespace

int main(int argc, char** argv)
{
    if (argc == 4 && !strcmp(argv[1], "--check")) {
        if (expand(load(argv[2])) != load(argv[3]))
            fail("the images differ");
        return 0;
    }
    if (argc != 2)
        fail("usage: e32-compress IMAGE | --check IMAGE ORIGINAL");
    const Bytes image = load(argv[1]);
    const size_t header = read32(image, kCodeOffset);
    const size_t code = read32(image, kCodeSize);
    if (read32(image, kCompression))
        fail("already compressed");
    if (header > image.size() || code > image.size() - header)
        fail("invalid code section");
    Bytes result(image.begin(), image.begin() + header);
    write32(result, kCompression, kBytePair);
    write32(result, kUncompressedSize, image.size() - header);
    write32(result, kHeaderCrc, headerCrc(result));
    for (auto [offset, size] : { std::pair { header, code }, std::pair { header + code, image.size() - header - code } }) {
        if (!size)
            continue;
        const Bytes section = compressSection(&image[offset], size);
        result.insert(result.end(), section.begin(), section.end());
    }
    if (expand(result) != image)
        fail("the compressed image does not expand to the original");
    std::ofstream file(argv[1], std::ios::binary | std::ios::trunc);
    if (!file.write(reinterpret_cast<const char*>(result.data()), result.size()).flush())
        fail("cannot write the image");
    printf("%s: %zu -> %zu bytes\n", argv[1], image.size(), result.size());
}
