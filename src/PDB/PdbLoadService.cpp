#include "PdbLoadService.h"
#include "PDBCache.h"
#include "PDBParser.h"
#include <chrono>

namespace {
ULONGLONG ElapsedMs(std::chrono::steady_clock::time_point start) {
    return static_cast<ULONGLONG>(std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now() - start).count());
}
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

    PDBParser parser;
    parser.SetProgressCallback(std::move(progress));
    parser.SetCancellationCallback(std::move(cancelled));
    parser.SetReconstructNestedTypes(reconstructNestedTypes);

    const auto openStart = std::chrono::steady_clock::now();
    if (!parser.LoadPDB(pdbPath)) {
        result.openMs = ElapsedMs(openStart);
        result.cancelled = parser.WasCancelled();
        if (!result.cancelled) result.errorMessage = parser.GetLastError();
        return result;
    }
    result.openMs = ElapsedMs(openStart);

    const std::wstring key = parser.GetPdbSignature();
    result.cachePath = requestedCachePath.empty()
        ? PDBCache::GetDefaultCachePath(pdbPath) : requestedCachePath;
    // The inventory path intentionally bypasses the full-module cache: its
    // records carry names and sizes only, so reusing a complete cache entry
    // would silently turn a lazy load into a detailed load.
    if (lazyTypeInventory) {
        const auto parseStart = std::chrono::steady_clock::now();
        result.module = parser.ParseModuleInventory();
        result.parseMs = ElapsedMs(parseStart);
        result.cancelled = parser.WasCancelled();
        if (!result.cancelled && (!result.module.classes.empty() ||
                                  !result.module.structs.empty() ||
                                  !result.module.unions.empty() ||
                                  !result.module.enums.empty() ||
                                  !result.module.functions.empty())) {
            result.module.pdbFileName = pdbPath;
            result.success = true;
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
    result.module = parser.ParseModule();
    result.parseMs = ElapsedMs(parseStart);
    result.cancelled = parser.WasCancelled();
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
