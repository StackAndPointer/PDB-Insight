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
    // Present when the caller requested lazy inventory loading. The session
    // remains open so selected records can be materialized without reopening
    // the PDB.
    std::shared_ptr<PDBParser> parserSession;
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
    static constexpr unsigned int kDefaultCacheVersion = 1;

    static PdbLoadResult Load(
        const std::wstring& pdbPath,
        const std::wstring& cachePath,
        bool allowCache,
        bool saveCache,
        std::function<void(int, const std::wstring&)> progress = nullptr,
        std::function<bool()> cancelled = nullptr,
        bool reconstructNestedTypes = true,
        bool lazyTypeInventory = false);
};

// Keeps the parser session that produced an inventory alive. On-demand UI
// materialization uses this session instead of reopening the PDB.
void SetLazyParserSession(std::shared_ptr<PDBParser> parserSession);
std::shared_ptr<PDBParser> GetLazyParserSession();
void ClearLazyParserSession();
