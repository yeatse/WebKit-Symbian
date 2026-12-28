/*
 * Copyright (C) 2008 Apple Inc. All rights reserved.
 *
 * Redistribution and use in source and binary forms, with or without
 * modification, are permitted provided that the following conditions
 * are met:
 * 1. Redistributions of source code must retain the above copyright
 *    notice, this list of conditions and the following disclaimer.
 * 2. Redistributions in binary form must reproduce the above copyright
 *    notice, this list of conditions and the following disclaimer in the
 *    documentation and/or other materials provided with the distribution.
 *
 * THIS SOFTWARE IS PROVIDED BY APPLE INC. ``AS IS'' AND ANY
 * EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE
 * IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR
 * PURPOSE ARE DISCLAIMED.  IN NO EVENT SHALL APPLE INC. OR
 * CONTRIBUTORS BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL,
 * EXEMPLARY, OR CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT LIMITED TO,
 * PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES; LOSS OF USE, DATA, OR
 * PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND ON ANY THEORY
 * OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT
 * (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE
 * OF THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.
 */

#include "StorageNamespaceImpl.h"

#include "StorageAreaImpl.h"
#include "StorageSyncManager.h"
#include "StorageTracker.h"
#include <WebCore/SecurityOrigin.h>
#include <WebCore/StorageMap.h>
#include <WebCore/StorageType.h>
#include <wtf/CheckedPtr.h>
#include <wtf/CrossThreadCopier.h>
#include <wtf/MainThread.h>
#include <wtf/NeverDestroyed.h>
#include <wtf/text/StringHash.h>

#if OS(SYMBIAN)
#include <WebCore/SQLiteFileSystem.h>
#include <wtf/FileSystem.h>
#endif

using namespace WebCore;

namespace WebKit {

#if OS(SYMBIAN)
static constexpr uint64_t maximumLocalStorageSize = 32 * 1024 * 1024;

// These run on the storage thread, where no database of a file they delete is open.
static HashSet<String> localStorageFiles(const String& directory)
{
    HashSet<String> files;
    for (auto& name : FileSystem::listDirectory(directory)) {
        // Of a journal or a lock, the database may be gone.
        if (auto end = name.find(".localstorage"_s); end != notFound)
            files.add(name.left(end + ".localstorage"_s.length()));
    }
    return files;
}

// The sites that have not written for the longest time go first.
static void trimLocalStorage(const String& directory)
{
    struct File {
        WallTime time;
        uint64_t size;
        String path;
    };
    Vector<File> files;
    uint64_t totalSize = 0;
    for (auto& name : localStorageFiles(directory)) {
        auto path = FileSystem::pathByAppendingComponent(directory, name);
        auto size = FileSystem::fileSize(path).value_or(0);
        totalSize += size;
        files.append({ { }, size, WTF::move(path) });
    }
    if (totalSize <= maximumLocalStorageSize)
        return;
    for (auto& file : files)
        file.time = FileSystem::fileModificationTime(file.path).value_or(WallTime());
    std::ranges::sort(files, { }, &File::time);
    for (auto& file : files) {
        if (totalSize <= maximumLocalStorageSize / 4 * 3)
            break;
        SQLiteFileSystem::deleteDatabaseFile(file.path);
        totalSize -= file.size;
    }
}
#endif

static HashMap<String, WeakRef<StorageNamespaceImpl>>& NODELETE localStorageNamespaceMap()
{
    static NeverDestroyed<HashMap<String, WeakRef<StorageNamespaceImpl>>> localStorageNamespaceMap;

    return localStorageNamespaceMap;
}

Ref<StorageNamespaceImpl> StorageNamespaceImpl::createSessionStorageNamespace(unsigned quota, PAL::SessionID sessionID)
{
    return adoptRef(*new StorageNamespaceImpl(StorageType::Session, String(), quota, sessionID));
}

Ref<StorageNamespaceImpl> StorageNamespaceImpl::getOrCreateLocalStorageNamespace(const String& databasePath, unsigned quota, PAL::SessionID sessionID)
{
    ASSERT(!databasePath.isNull());

    RefPtr<StorageNamespaceImpl> storageNamespace;
    auto& slot = localStorageNamespaceMap().ensure(databasePath, [&] {
        storageNamespace = adoptRef(*new StorageNamespaceImpl(StorageType::Local, databasePath, quota, sessionID));
        return WeakRef { *storageNamespace };
    }).iterator->value;
    return storageNamespace ? storageNamespace.releaseNonNull() : Ref { slot.get() };
}

StorageNamespaceImpl::StorageNamespaceImpl(StorageType storageType, const String& path, unsigned quota, PAL::SessionID sessionID)
    : m_storageType(storageType)
    , m_path(path.isolatedCopy())
    , m_syncManager(nullptr)
    , m_quota(quota)
    , m_isShutdown(false)
    , m_sessionID(sessionID)
{
    if (isLocalStorage(m_storageType) && !m_path.isEmpty())
        m_syncManager = StorageSyncManager::create(m_path);
#if OS(SYMBIAN)
    if (m_syncManager)
        m_syncManager->dispatch([directory = m_path.isolatedCopy()] { trimLocalStorage(directory); });
#endif
}

StorageNamespaceImpl::~StorageNamespaceImpl()
{
    ASSERT(isMainThread());

    if (isLocalStorage(m_storageType)) {
        ASSERT(localStorageNamespaceMap().get(m_path) == this);
        localStorageNamespaceMap().remove(m_path);
    }

    if (!m_isShutdown)
        close();
}

Ref<StorageNamespace> StorageNamespaceImpl::copy(Page&)
{
    ASSERT(isMainThread());
    ASSERT(!m_isShutdown);
    ASSERT(m_storageType == StorageType::Session);

    auto newNamespace = adoptRef(*new StorageNamespaceImpl(m_storageType, m_path, m_quota, m_sessionID));
    for (auto& iter : m_storageAreaMap)
        newNamespace->m_storageAreaMap.set(iter.key, iter.value->copy());

    return WTF::move(newNamespace);
}

Ref<StorageArea> StorageNamespaceImpl::storageArea(const SecurityOrigin& origin)
{
    ASSERT(isMainThread());
    ASSERT(!m_isShutdown);

    return *m_storageAreaMap.ensure(origin.data(), [&] {
        return StorageAreaImpl::create(m_storageType, origin, m_syncManager.get(), m_quota);
    }).iterator->value;
}

void StorageNamespaceImpl::close()
{
    ASSERT(isMainThread());

    if (m_isShutdown)
        return;

    // If we're not a persistent storage, we shouldn't need to do any work here.
    if (m_storageType == StorageType::Session) {
        ASSERT(!m_syncManager);
        return;
    }

    StorageAreaMap::iterator end = m_storageAreaMap.end();
    for (StorageAreaMap::iterator it = m_storageAreaMap.begin(); it != end; ++it)
        it->value->close();

    if (m_syncManager)
        m_syncManager->close();

    m_isShutdown = true;
}

void StorageNamespaceImpl::clearOriginForDeletion(const SecurityOriginData& origin)
{
    ASSERT(isMainThread());

    RefPtr<StorageAreaImpl> storageArea = m_storageAreaMap.get(origin);
    if (storageArea)
        storageArea->clearForOriginDeletion();
}

void StorageNamespaceImpl::clearAllOriginsForDeletion()
{
    ASSERT(isMainThread());

    StorageAreaMap::iterator end = m_storageAreaMap.end();
    for (StorageAreaMap::iterator it = m_storageAreaMap.begin(); it != end; ++it)
        it->value->clearForOriginDeletion();

#if OS(SYMBIAN)
    if (!m_syncManager)
        return;
    HashSet<String> openFiles;
    for (auto& origin : m_storageAreaMap.keys())
        openFiles.add(makeString(origin.databaseIdentifier(), ".localstorage"_s));
    m_syncManager->dispatch([directory = m_path.isolatedCopy(), openFiles = crossThreadCopy(WTF::move(openFiles))] {
        for (auto& name : localStorageFiles(directory)) {
            if (!openFiles.contains(name))
                SQLiteFileSystem::deleteDatabaseFile(FileSystem::pathByAppendingComponent(directory, name));
        }
    });
#endif
}
    
void StorageNamespaceImpl::sync()
{
    ASSERT(isMainThread());
    StorageAreaMap::iterator end = m_storageAreaMap.end();
    for (StorageAreaMap::iterator it = m_storageAreaMap.begin(); it != end; ++it)
        it->value->sync();
}

void StorageNamespaceImpl::closeIdleLocalStorageDatabases()
{
    ASSERT(isMainThread());
    StorageAreaMap::iterator end = m_storageAreaMap.end();
    for (StorageAreaMap::iterator it = m_storageAreaMap.begin(); it != end; ++it)
        it->value->closeDatabaseIfIdle();
}

void StorageNamespaceImpl::setSessionIDForTesting(PAL::SessionID sessionID)
{
    m_sessionID = sessionID;
    for (auto storageAreaMap : m_storageAreaMap.values())
        storageAreaMap->sessionChanged(!sessionID.isEphemeral());
}

} // namespace WebCore
