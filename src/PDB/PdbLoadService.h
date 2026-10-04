#pragma once

#include "PDBData.h"
#include <functional>
#include <string>

struct PdbLoadResult {
    bool success = false;
    bool fromCache = false;
    bool cancelled = false;
    ULONGLONG openMs = 0;
    ULONGLONG parseMs = 0;
    std::wstring pdbPath;
    std::wstring cachePath;
    std::wstring errorMessage;
    ModuleInfo module;
};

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
