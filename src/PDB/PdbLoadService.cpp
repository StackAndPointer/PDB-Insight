#include "PdbLoadService.h"
#include "PDBCache.h"
#include "PDBParser.h"
#include <chrono>
#include <cwctype>
#include <mutex>
#include <algorithm>
#include <filesystem>

namespace {
ULONGLONG ElapsedMs(std::chrono::steady_clock::time_point start) {
    return static_cast<ULONGLONG>(std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now() - start).count());
}

std::wstring NormalizeTypeKey(const std::wstring& name) {
    std::wstring key = name;
    if (!key.empty() && key.back() == L'\x1f') key.pop_back();
    std::transform(key.begin(), key.end(), key.begin(),
        [](wchar_t ch) { return static_cast<wchar_t>(std::towlower(ch)); });
    return key;
}

bool ContainsClassName(const std::vector<std::wstring>& names,
                       const std::wstring& name) {
    const std::wstring key = NormalizeTypeKey(name);
    for (const auto& existing : names) {
        if (NormalizeTypeKey(existing) == key) return true;
    }
    return false;
}

void CollectNestedTypeNames(const ClassInfo& type,
                            std::vector<std::wstring>& names) {
    for (const auto& nested : type.nestedTypes) {
        if (!nested.name.empty()) names.push_back(nested.name);
        CollectNestedTypeNames(nested, names);
    }
}

bool NameMatchesFilter(const std::wstring& name, const std::wstring& filter) {
    if (filter.empty()) return false;
    const std::wstring normalizedName = NormalizeTypeKey(name);
    const std::wstring normalizedFilter = NormalizeTypeKey(filter);
    // Keep this in lockstep with CommandLineTypeMatches. A broad namespace or
    // template spelling may use substring matching; a short bare name must be
    // exact or match the last scope component, otherwise a targeted query on a
    // large PDB materializes half the inventory.
    if (normalizedName == normalizedFilter) return true;
    const bool filterHasScopeOrTemplate =
        filter.find(L"::") != std::wstring::npos ||
        filter.find(L'<') != std::wstring::npos ||
        filter.find(L'*') != std::wstring::npos ||
        filter.find(L'?') != std::wstring::npos;
    if (filterHasScopeOrTemplate || filter.size() >= 6) {
        if (normalizedName.find(normalizedFilter) != std::wstring::npos) return true;
        if (!filterHasScopeOrTemplate) return false;
    } else {
        const size_t scopePos = name.rfind(L"::");
        if (scopePos != std::wstring::npos &&
            _wcsicmp(name.c_str() + scopePos + 2, filter.c_str()) == 0) {
            return true;
        }
    }
    return false;
}

bool MaterializeInventoryType(const ModuleInfo& inventory,
                              const std::wstring& name,
                              std::shared_ptr<PDBParser> parser,
                              ClassInfo& resolved,
                              size_t& selectedCount) {
    auto materializeFrom = [&](const std::vector<ClassInfo>& group) -> bool {
        size_t occurrence = 0;
        for (const auto& item : group) {
            if (NormalizeTypeKey(item.name) != NormalizeTypeKey(name)) continue;
            if (parser->MaterializeType(item.name, resolved, occurrence, true)) {
                ++selectedCount;
                return true;
            }
            ++occurrence;
        }
        return false;
    };

    if (materializeFrom(inventory.classes)) return true;
    if (materializeFrom(inventory.structs)) return true;
    if (materializeFrom(inventory.unions)) return true;
    return false;
}

}  // namespace

PdbLoadResult LoadSelectedPdbTypes(
    const std::wstring& pdbPath,
    const std::wstring& requestedCachePath,
    bool allowCache,
    bool classifyByUdtKind,
    const std::vector<std::wstring>& requestedNames,
    std::function<void(int, const std::wstring&)> progress,
    std::function<bool()> cancelled,
    bool reconstructNestedTypes,
    bool includeBaseTypes) {
    PdbLoadResult result;
    result.pdbPath = pdbPath;
    if (cancelled && cancelled()) {
        result.cancelled = true;
        return result;
    }
    if (requestedNames.empty()) {
        result.errorMessage = L"No selected types were requested.";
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
    result.pdbIdentity = parser->GetPdbSignature();
    result.cachePath = requestedCachePath.empty()
        ? PDBCache::GetDefaultCachePath(pdbPath) : requestedCachePath;

    const auto inventoryStart = std::chrono::steady_clock::now();
    ModuleInfo inventory = parser->ParseModuleInventory(classifyByUdtKind);
    result.parseMs = ElapsedMs(inventoryStart);
    result.cancelled = parser->WasCancelled();
    if (result.cancelled) return result;

    ModuleInfo module;
    module.name = inventory.name;
    module.functions = inventory.functions;
    module.globalVariables = inventory.globalVariables;
    module.enums = inventory.enums;

    auto selectedName = [&](const std::wstring& name) {
        for (const auto& filter : requestedNames) {
            if (NameMatchesFilter(name, filter)) return true;
        }
        return false;
    };

    std::vector<std::wstring> queue;
    std::vector<std::wstring> selectedNames;
    for (const auto& item : inventory.classes) {
        if (selectedName(item.name)) {
            queue.push_back(item.name);
            selectedNames.push_back(item.name);
        }
    }
    for (const auto& item : inventory.structs) {
        if (selectedName(item.name)) {
            queue.push_back(item.name);
            selectedNames.push_back(item.name);
        }
    }
    for (const auto& item : inventory.unions) {
        if (selectedName(item.name)) {
            queue.push_back(item.name);
            selectedNames.push_back(item.name);
        }
    }

    std::vector<std::wstring> resolvedNames;
    size_t selectedCount = 0;
    for (size_t index = 0; index < queue.size(); ++index) {
        const std::wstring name = queue[index];
        if (ContainsClassName(resolvedNames, name)) continue;
        ClassInfo resolved;
        if (!MaterializeInventoryType(inventory, name, parser, resolved, selectedCount)) {
            continue;
        }
        resolvedNames.push_back(name);
        CollectNestedTypeNames(resolved, queue);
        if (includeBaseTypes) {
            for (const auto& base : resolved.baseClasses) {
                if (base.name.empty()) continue;
                if (!ContainsClassName(selectedNames, base.name) &&
                    !ContainsClassName(queue, base.name)) {
                    queue.push_back(base.name);
                }
            }
        }
        if (resolved.isUnion) {
            module.unions.push_back(std::move(resolved));
        } else if (resolved.isStruct) {
            module.structs.push_back(std::move(resolved));
        } else {
            module.classes.push_back(std::move(resolved));
        }
    }

    if (selectedCount == 0) {
        result.errorMessage = L"None of the requested types could be materialized.";
        result.module = std::move(module);
        return result;
    }

    result.module = std::move(module);
    result.module.pdbFileName = pdbPath;
    result.success = true;
    if (allowCache) {
        // Targeted loads intentionally do not write the full-module cache. A
        // partial module would be silently reused by a later bulk export.
        UNREFERENCED_PARAMETER(requestedCachePath);
    }
    return result;
}

PdbLoadResult PdbLoadService::Load(
    const std::wstring& pdbPath,
    const std::wstring& requestedCachePath,
    bool allowCache,
    bool saveCache,
    std::function<void(int, const std::wstring&)> progress,
    std::function<bool()> cancelled,
    bool reconstructNestedTypes,
    bool lazyTypeInventory,
    bool measureTiming) {
    PdbLoadResult result;
    result.pdbPath = pdbPath;
    const bool isCacheInput = PDBCache::IsCacheFilePath(pdbPath);
    if (isCacheInput) {
        ModuleInfo cached;
        std::wstring cachedKey;
        if (!PdbJournal::Open(pdbPath, cachedKey, cached, cancelled) &&
            !PDBCache::Load(pdbPath, L"", cached, &cachedKey)) {
            result.cancelled = cancelled && cancelled();
            result.errorMessage = L"Invalid or incompatible PDB cache file.";
            return result;
        }
        result.pdbIdentity = cachedKey;
        result.module = std::move(cached);
        result.module.pdbFileName = pdbPath;
        result.success = true;
        result.fromCache = true;
        return result;
    }
    if (cancelled && cancelled()) {
        result.cancelled = true;
        return result;
    }

    auto parser = std::make_shared<PDBParser>();
    parser->SetProgressCallback(progress);
    parser->SetCancellationCallback(cancelled);
    std::mutex timingMutex;
    if (measureTiming) {
        parser->SetStageTimingCallback([&](const std::wstring& timing) {
            std::lock_guard<std::mutex> guard(timingMutex);
            result.stageTimings.push_back(timing);
        });
    }
    parser->SetReconstructNestedTypes(reconstructNestedTypes);

    const auto openStart = std::chrono::steady_clock::now();
    if (!parser->LoadPDB(pdbPath)) {
        result.openMs = ElapsedMs(openStart);
        result.cancelled = parser->WasCancelled();
        if (!result.cancelled) result.errorMessage = parser->GetLastError();
        return result;
    }
    result.openMs = ElapsedMs(openStart);

    std::wstring key = parser->GetPdbSignature() + (reconstructNestedTypes ? L":nested" : L":flat");
    result.pdbIdentity = key;
    result.cachePath = requestedCachePath.empty()
        ? PDBCache::GetDefaultCachePath(pdbPath) : requestedCachePath;
    if (lazyTypeInventory) {
        const auto parseStart = std::chrono::steady_clock::now();
        result.module = parser->ParseModuleInventory(false);
        result.parseMs = ElapsedMs(parseStart);
        result.cancelled = parser->WasCancelled();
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
    const auto start = std::chrono::steady_clock::now();
    std::shared_ptr<PdbJournal> journal;
    if (allowCache && PDBCache::IsEnabled() && !result.cachePath.empty()) {
        std::error_code ec;
        if (std::filesystem::equivalent(pdbPath, result.cachePath, ec) ||
            std::filesystem::equivalent(pdbPath, result.cachePath + L".part", ec)) {
            result.errorMessage = L"Cache and input must be different files.";
            return result;
        }
        if (progress) progress(0, L"Reading cache...");
        if (PdbJournal::Open(result.cachePath, key, result.module, cancelled)) {
            result.fromCache = true;
        } else if (saveCache && !(cancelled && cancelled())) {
            journal = std::make_shared<PdbJournal>();
            if (!journal->Begin(result.cachePath, key, result.module, cancelled)) {
                journal = std::make_shared<PdbJournal>();
                if ((cancelled && cancelled()) || !journal->BeginTemporary(key, result.module, cancelled)) {
                    result.cancelled = cancelled && cancelled();
                    result.errorMessage = L"Cannot create a disk cache: " + result.cachePath;
                    return result;
                }
                result.cachePath.clear();
                if (progress) progress(0, L"Using temporary cache...");
            } else {
                const auto& m = result.module;
                result.resumedRecords = m.functions.size() + m.classes.size() +
                    m.structs.size() + m.unions.size();
                if (progress && result.resumedRecords) progress(0, L"Resuming cache...");
            }
        }
    }
    if (!result.fromCache)
        result.module = parser->ParseModule(journal.get(), std::move(result.module));
    result.parseMs = ElapsedMs(start);
    result.cancelled = parser->WasCancelled() || (cancelled && cancelled());
    if (result.cancelled) return result;
    const auto& m = result.module;
    if (m.functions.empty() && m.classes.empty() && m.structs.empty() &&
        m.unions.empty() && m.enums.empty() && m.globalVariables.empty()) {
        result.errorMessage = parser->GetLastError().empty()
            ? L"No supported symbols found." : parser->GetLastError();
        return result;
    }
    if (journal && !journal->Finish(result.module, cancelled)) {
        result.cancelled = cancelled && cancelled();
        result.errorMessage = L"Cannot finalize the parser cache: " + result.cachePath;
        return result;
    }
    result.module.pdbFileName = pdbPath;
    result.success = true;
    return result;
}
