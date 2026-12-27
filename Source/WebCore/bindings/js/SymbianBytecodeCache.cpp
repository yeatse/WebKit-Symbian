/*
 * Copyright (C) 2026 The symbian-webkit authors.
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include "config.h"
#include "SymbianBytecodeCache.h"

#if OS(SYMBIAN)

#include "CachedScript.h"
#include <JavaScriptCore/BytecodeCacheError.h>
#include <JavaScriptCore/CachedTypes.h>
#include <JavaScriptCore/DeferGC.h>
#include <JavaScriptCore/JSLock.h>
#include <JavaScriptCore/StrongInlines.h>
#include <JavaScriptCore/UnlinkedCodeBlock.h>
#include <JavaScriptCore/VM.h>
#include <wtf/HexNumber.h>
#include <wtf/text/MakeString.h>

// Set by the linker script of an image that has a build identifier.
extern "C" __attribute__((weak)) const uint8_t symbian_build_id[8];

namespace WebCore {

// Smaller scripts take longer to read than to compile.
static constexpr unsigned minimumSourceLength = 4096;
static constexpr size_t maximumWaitingScripts = 128;
static constexpr Seconds checkInterval = 2_s;
static constexpr unsigned quietFunctionCount = 30;

SymbianBytecodeCache& SymbianBytecodeCache::singleton()
{
    static NeverDestroyed<SymbianBytecodeCache> cache;
    return cache;
}

SymbianBytecodeCache::SymbianBytecodeCache()
    : m_timer([this] { timerFired(); })
{
}

static uint64_t computeHash(std::span<const uint8_t> data)
{
    uint64_t hash = data.size();
    for (; data.size() >= sizeof(uint32_t); skip(data, sizeof(uint32_t)))
        hash = (static_cast<uint32_t>(hash) ^ reinterpretCastSpanStartTo<const uint32_t>(data)) * 0x9E3779B1ULL + (hash >> 32);
    for (auto byte : data)
        hash = (hash ^ byte) * 0x100000001B3ULL;
    return hash;
}

// Bytecode is of one engine and one source.
static String identify(const JSC::SourceProvider& provider)
{
    auto source = provider.source();
    auto hash = source.is8Bit() ? computeHash(asBytes(source.span8())) : computeHash(asBytes(source.span16()));
    StringBuilder builder;
    for (auto byte : std::span { symbian_build_id })
        builder.append(hex(byte, 2));
    builder.append('-', source.length(), '-', hex(hash), provider.isModuleType() ? "-module"_s : "-script"_s);
    return builder.toString();
}

RefPtr<SymbianBytecodeLookup> SymbianBytecodeCache::lookUp(const URL& url)
{
    if (!symbian_build_id || !url.protocolIsInHTTPFamily())
        return nullptr;
    auto key = SymbianHTTPCache::bytecodeKeyFor(url);
    if (!SymbianHTTPCache::mayContain(key))
        return nullptr;
    Ref lookup = adoptRef(*new SymbianBytecodeLookup);
    SymbianHTTPCache::lookup(key, [lookup](auto&& entry) {
        lookup->m_entry = WTF::move(entry);
        lookup->m_semaphore.signal();
    });
    return lookup;
}

RefPtr<JSC::CachedBytecode> SymbianBytecodeCache::bytecode(CachedScript& script, const JSC::SourceProvider& provider)
{
    RefPtr lookup = script.takeBytecodeLookup();
    if (!lookup)
        return nullptr;
    lookup->m_semaphore.wait();
    auto entry = WTF::move(lookup->m_entry);
    if (!entry || entry->headers.size() != 1 || entry->headers[0] != identify(provider))
        return nullptr;
    auto data = MallocSpan<uint8_t, JSC::VMMalloc>::malloc(entry->body->size());
    entry->body->copyTo(data.mutableSpan());
    return JSC::CachedBytecode::create(WTF::move(data), { });
}

void SymbianBytecodeCache::didUseCodeBlock(JSC::VM& vm, const JSC::SourceCodeKey& key, JSC::UnlinkedCodeBlock* codeBlock, bool isDecoded)
{
    auto& provider = key.source().provider();
    if (!symbian_build_id || provider.source().length() < minimumSourceLength || !URL { provider.sourceURL() }.protocolIsInHTTPFamily())
        return;
    if (m_scripts.size() == maximumWaitingScripts || m_scriptsByProvider.contains(&provider))
        return;
    m_vm = &vm;
    auto script = makeUnique<Script>(Script { key, { vm, codeBlock }, 0, isDecoded });
    m_scriptsByProvider.add(&provider, script.get());
    m_scripts.append(WTF::move(script));
    m_timer.startOneShot(checkInterval);
}

void SymbianBytecodeCache::didCompileFunction(const JSC::SourceProvider& provider)
{
    ++m_compiledFunctions;
    if (auto* script = m_scriptsByProvider.get(&provider))
        ++script->newFunctions;
}

void SymbianBytecodeCache::timerFired()
{
    bool isQuiet = m_compiledFunctions - std::exchange(m_compiledFunctionsAtLastCheck, m_compiledFunctions) < quietFunctionCount;
    if (!isQuiet) {
        m_timer.startOneShot(checkInterval);
        return;
    }
    if (m_scripts.isEmpty())
        return;
    auto script = m_scripts.takeFirst();
    m_scriptsByProvider.remove(&script->key.source().provider());
    // The functions of later visits are worth another file only if there are many.
    if (!script->isDecoded || script->newFunctions >= 100)
        save(*m_vm, WTF::move(*script));
    if (!m_scripts.isEmpty())
        m_timer.startOneShot(50_ms);
}

void SymbianBytecodeCache::save(JSC::VM& vm, Script&& script)
{
    JSC::JSLockHolder locker(vm);
    JSC::DeferGC deferGC(vm);
    auto& provider = script.key.source().provider();
    RefPtr bytecode = JSC::encodeCodeBlock(vm, script.key, script.codeBlock.get());
    if (!bytecode || !bytecode->size() || bytecode->size() > SymbianHTTPCache::maximumBytecodeSize)
        return;
    auto entry = makeUnique<SymbianHTTPCache::Entry>();
    entry->statusCode = 1;
    entry->headers.append(identify(provider));
    entry->body = SharedBuffer::create(bytecode->span());
    SymbianHTTPCache::store(SymbianHTTPCache::bytecodeKeyFor(URL { provider.sourceURL() }), WTF::move(entry));
}

} // namespace WebCore

#endif
