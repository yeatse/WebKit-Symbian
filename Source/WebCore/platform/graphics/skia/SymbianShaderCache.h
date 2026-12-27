#pragma once

#if USE(SKIA) && OS(SYMBIAN)

WTF_IGNORE_WARNINGS_IN_THIRD_PARTY_CODE_BEGIN
#include <skia/core/SkData.h>
#include <skia/gpu/ganesh/GrContextOptions.h>
WTF_IGNORE_WARNINGS_IN_THIRD_PARTY_CODE_END
#include <wtf/HashMap.h>
#include <wtf/Lock.h>
#include <wtf/Vector.h>
#include <wtf/text/CString.h>

namespace WebCore {

// GLSL that Skia has generated, kept in one file across runs: the SkSL compiler and its modules
// then never start for the usual pages.
class SymbianShaderCache final : public GrContextOptions::PersistentCache {
public:
    WEBCORE_EXPORT static SymbianShaderCache& singleton();

    WEBCORE_EXPORT void setPath(const char*);

    sk_sp<SkData> load(const SkData& key) final;
    void store(const SkData& key, const SkData&) final;

private:
    void readFile() WTF_REQUIRES_LOCK(m_lock);

    Lock m_lock;
    CString m_path WTF_GUARDED_BY_LOCK(m_lock);
    bool m_read WTF_GUARDED_BY_LOCK(m_lock) { false };
    size_t m_fileSize WTF_GUARDED_BY_LOCK(m_lock) { 0 };
    Vector<std::pair<sk_sp<SkData>, sk_sp<SkData>>> m_entries WTF_GUARDED_BY_LOCK(m_lock);
};

} // namespace WebCore

#endif
