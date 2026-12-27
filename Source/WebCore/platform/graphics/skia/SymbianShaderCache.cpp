#include "config.h"
#include "SymbianShaderCache.h"

#if USE(SKIA) && OS(SYMBIAN)

#include <stdio.h>
#include <wtf/NeverDestroyed.h>

namespace WebCore {

// Changes with the Skia version and with the caps that the generated code depends on.
static constexpr uint32_t fileVersion = 0x53480001;
static constexpr size_t maximumFileSize = 512 * 1024;

SymbianShaderCache& SymbianShaderCache::singleton()
{
    static NeverDestroyed<SymbianShaderCache> cache;
    return cache;
}

void SymbianShaderCache::setPath(const char* path)
{
    Locker locker { m_lock };
    m_path = CString { path };
}

void SymbianShaderCache::readFile()
{
    if (m_read || m_path.isNull())
        return;
    m_read = true;
    FILE* file = fopen(m_path.data(), "rb");
    if (!file)
        return;
    uint32_t version = 0;
    bool valid = fread(&version, sizeof(version), 1, file) == 1 && version == fileVersion;
    m_fileSize = valid ? sizeof(version) : 0;
    while (valid) {
        uint32_t sizes[2];
        if (fread(sizes, sizeof(sizes), 1, file) != 1 || sizes[0] > maximumFileSize || sizes[1] > maximumFileSize)
            break;
        auto key = SkData::MakeUninitialized(sizes[0]);
        auto data = SkData::MakeUninitialized(sizes[1]);
        if (fread(key->writable_data(), 1, sizes[0], file) != sizes[0] || fread(data->writable_data(), 1, sizes[1], file) != sizes[1]) {
            // A partial entry at the end would hide what is appended after it.
            m_fileSize = 0;
            break;
        }
        m_fileSize += sizeof(sizes) + sizes[0] + sizes[1];
        m_entries.append({ WTF::move(key), WTF::move(data) });
    }
    fclose(file);
}

sk_sp<SkData> SymbianShaderCache::load(const SkData& key)
{
    Locker locker { m_lock };
    readFile();
    for (auto& [entryKey, data] : m_entries) {
        if (entryKey->equals(&key))
            return data;
    }
    return nullptr;
}

void SymbianShaderCache::store(const SkData& key, const SkData& data)
{
    Locker locker { m_lock };
    m_entries.append({ SkData::MakeWithCopy(key.data(), key.size()), SkData::MakeWithCopy(data.data(), data.size()) });
    if (m_path.isNull() || m_fileSize > maximumFileSize)
        return;
    FILE* file = fopen(m_path.data(), m_fileSize ? "ab" : "wb");
    if (!file)
        return;
    if (!m_fileSize) {
        fwrite(&fileVersion, sizeof(fileVersion), 1, file);
        m_fileSize = sizeof(fileVersion);
    }
    uint32_t sizes[2] = { static_cast<uint32_t>(key.size()), static_cast<uint32_t>(data.size()) };
    fwrite(sizes, sizeof(sizes), 1, file);
    fwrite(key.data(), 1, key.size(), file);
    fwrite(data.data(), 1, data.size(), file);
    fclose(file);
    m_fileSize += sizeof(sizes) + key.size() + data.size();
}

} // namespace WebCore

#endif
