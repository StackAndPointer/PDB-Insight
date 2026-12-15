#pragma once

#include "PDBData.h"
#include <functional>
#include <memory>
#include <string>

class PDBParser;

struct PdbLoadResult {
    bool success = false;
    bool fromCache = false;
    bool cancelled = false;
    ULONGLONG openMs = 0;
    ULONGLONG parseMs = 0;
    std::wstring pdbPath;
    std::wstring cachePath;
    // PDB70 GUID+Age identity the cache key is derived from, so operators and
    // automation can confirm which binary a cache belongs to.
    std::wstring pdbIdentity;
    std::wstring errorMessage;
    ModuleInfo module;
    size_t resumedRecords = 0;
    std::vector<std::wstring> stageTimings;
};
// Resolve selected UDTs from an inventory session without walking every record
// in the PDB. The requested names use the same spelling as ModuleInfo entries;
// callers are responsible for deriving any dependent names (for example base
// classes) they need.
PdbLoadResult LoadSelectedPdbTypes(
    const std::wstring& pdbPath,
    const std::wstring& requestedCachePath,
    bool allowCache,
    bool classifyByUdtKind,
    const std::vector<std::wstring>& requestedNames,
    std::function<void(int, const std::wstring&)> progress = nullptr,
    std::function<bool()> cancelled = nullptr,
    bool reconstructNestedTypes = true,
    bool includeBaseTypes = true);

class PdbLoadService {
public:
    static PdbLoadResult Load(
        const std::wstring& pdbPath,
        const std::wstring& cachePath,
        bool allowCache,
        bool saveCache,
        std::function<void(int, const std::wstring&)> progress = nullptr,
        std::function<bool()> cancelled = nullptr,
        bool reconstructNestedTypes = true,
        bool lazyTypeInventory = false,
        bool measureTiming = false);
};
