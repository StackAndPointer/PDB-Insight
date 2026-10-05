#include "PdbLoadService.h"
#include "PDBCache.h"
#include "PDBParser.h"
#include <chrono>
#include <mutex>

namespace {
ULONGLONG ElapsedMs(std::chrono::steady_clock::time_point start) {
    return static_cast<ULONGLONG>(std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now() - start).count());
}

std::mutex s_parserSessionMutex;
std::shared_ptr<PDBParser> s_parserSession;
}

void SetLazyParserSession(std::shared_ptr<PDBParser> parserSession) {
    std::lock_guard<std::mutex> lock(s_parserSessionMutex);
    s_parserSession = std::move(parserSession);
}

std::shared_ptr<PDBParser> GetLazyParserSession() {
    std::lock_guard<std::mutex> lock(s_parserSessionMutex);
    return s_parserSession;
}

void ClearLazyParserSession() {
    std::lock_guard<std::mutex> lock(s_parserSessionMutex);
    s_parserSession.reset();
}

PdbLoadResult PdbLoadService::Load(
    const std::wstring& pdbPath,
    const std::wstring& requestedCachePath,
    bool allowCache,
    bool saveCache,
    std::function<void(int, const std::wstring&)> progress,
    std::function<bool()> cancelled,
    bool reconstructNestedTypes,
    bool lazyTypeInventory) {
    PdbLoadResult result;
    result.pdbPath = pdbPath;
    if (cancelled && cancelled()) {
        result.cancelled = true;
        return result;
    }

    auto parser = std::make_shared<PDBParser>();
    parser->SetProgressCallback(std::move(progress));
    parser->SetCancellationCallback(std::move(cancelled));
    parser->SetReconstructNestedTypes(reconstructNestedTypes);

    const auto openStart = std::chrono::steady_clock::now();
    if (!parser->LoadPDB(pdbPath)) {
        result.openMs = ElapsedMs(openStart);
        result.cancelled = parser->WasCancelled();
        if (!result.cancelled) result.errorMessage = parser->GetLastError();
        return result;
    }
    result.openMs = ElapsedMs(openStart);

    const std::wstring key = parser->GetPdbSignature();
    result.pdbIdentity = key;
    result.cachePath = requestedCachePath.empty()
        ? PDBCache::GetDefaultCachePath(pdbPath) : requestedCachePath;
    // The inventory path intentionally bypasses the full-module cache: its
    // records carry names and sizes only, so reusing a complete cache entry
    // would silently turn a lazy load into a detailed load.
    if (lazyTypeInventory) {
        const auto parseStart = std::chrono::steady_clock::now();
        // The GUI consumes the inventory buckets directly, so classify the
        // same way ParseModule does; the CLI list path keeps its flat classes
        // bucket through the default argument.
        result.module = parser->ParseModuleInventory(!requestedCachePath.empty());
        result.parseMs = ElapsedMs(parseStart);
        result.cancelled = parser->WasCancelled();
        if (!result.cancelled && (!result.module.classes.empty() ||
                                  !result.module.structs.empty() ||
                                  !result.module.unions.empty() ||
                                  !result.module.enums.empty() ||
                                  !result.module.functions.empty())) {
            result.module.pdbFileName = pdbPath;
            result.success = true;
            result.parserSession = parser;
        }
        return result;
    }
    if (allowCache && !result.cachePath.empty() && PDBCache::IsEnabled()) {
        const auto cacheStart = std::chrono::steady_clock::now();
        if (PDBCache::Load(result.cachePath, key, result.module)) {
            result.fromCache = true;
            result.parseMs = ElapsedMs(cacheStart);
            result.success = true;
            result.module.pdbFileName = pdbPath;
            return result;
        }
    }

    const auto parseStart = std::chrono::steady_clock::now();
    result.module = parser->ParseModule();
    result.parseMs = ElapsedMs(parseStart);
    result.cancelled = parser->WasCancelled();
    if (!result.cancelled && (!result.module.functions.empty() ||
                              !result.module.classes.empty() ||
                              !result.module.structs.empty() ||
                              !result.module.unions.empty())) {
        result.module.pdbFileName = pdbPath;
        result.success = true;
        if (saveCache && !result.cachePath.empty() && PDBCache::IsEnabled()) {
            PDBCache::Save(result.cachePath, key, result.module);
        }
    }
    return result;
}
