/*
 * Copyright (C) 2026 The symbian-webkit authors.
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#if OS(SYMBIAN)

#include "SymbianHTTPCache.h"
#include "Timer.h"
#include <JavaScriptCore/CachedBytecode.h>
#include <JavaScriptCore/SourceCodeKey.h>
#include <JavaScriptCore/Strong.h>
#include <wtf/Deque.h>
#include <wtf/HashMap.h>
#include <wtf/ThreadSafeRefCounted.h>
#include <wtf/threads/BinarySemaphore.h>

namespace JSC {
class UnlinkedCodeBlock;
}

namespace WebCore {

class CachedScript;

// One read of the disk, waited for only if the script runs before its end.
class SymbianBytecodeLookup : public ThreadSafeRefCounted<SymbianBytecodeLookup> {
private:
    friend class SymbianBytecodeCache;
    std::unique_ptr<SymbianHTTPCache::Entry> m_entry;
    BinarySemaphore m_semaphore;
};

// Keeps the bytecode of a page's scripts, with the functions that ran, for the
// next visit. It is encoded once the page has been quiet, so that the first
// visit takes no longer.
class SymbianBytecodeCache {
public:
    static SymbianBytecodeCache& singleton();

    RefPtr<SymbianBytecodeLookup> lookUp(const URL&);
    RefPtr<JSC::CachedBytecode> bytecode(CachedScript&, const JSC::SourceProvider&);
    void didUseCodeBlock(JSC::VM&, const JSC::SourceCodeKey&, JSC::UnlinkedCodeBlock*, bool isDecoded);
    void didCompileFunction(const JSC::SourceProvider&);

private:
    friend NeverDestroyed<SymbianBytecodeCache>;
    SymbianBytecodeCache();

    struct Script {
        WTF_DEPRECATED_MAKE_STRUCT_FAST_ALLOCATED(Script);
        JSC::SourceCodeKey key;
        JSC::Strong<JSC::UnlinkedCodeBlock> codeBlock;
        unsigned newFunctions { 0 };
        bool isDecoded { false };
    };

    void timerFired();
    void save(JSC::VM&, Script&&);

    Deque<std::unique_ptr<Script>> m_scripts;
    HashMap<const JSC::SourceProvider*, Script*> m_scriptsByProvider;
    RefPtr<JSC::VM> m_vm;
    Timer m_timer;
    unsigned m_compiledFunctions { 0 };
    unsigned m_compiledFunctionsAtLastCheck { 0 };
};

} // namespace WebCore

#endif
