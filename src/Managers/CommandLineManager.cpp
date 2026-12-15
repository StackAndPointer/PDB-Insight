#include "CommandLineManager.h"
#include "ConfigManager.h"
#include "PDBDownloader.h"
#include "PDBExporter.h"
#include "PDBHeaderGenerator.h"
#include "LayoutHeader.h"
#include "PDBParser.h"
#include "PDBCache.h"
#include "PdbLoadService.h"
#include "AbiDiffer.h"
#include "TemplateExporter.h"
#include "TypeOverrideStore.h"
#include "LanguageManager.h"
#include <sstream>
#include <algorithm>
#include <set>
#include <shellapi.h>
#include <chrono>
#include <filesystem>

#pragma comment(lib, "shell32.lib")

CommandLineManager& CommandLineManager::GetInstance() {
    static CommandLineManager instance;
    return instance;
}

bool CommandLineManager::ParseCommandLine(LPWSTR lpCmdLine) {
    UNREFERENCED_PARAMETER(lpCmdLine);
    m_options = CommandLineOptions{};
    m_args.clear();

    int argc = 0;
    LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    if (!argv) return false;

    std::wstring arg;
    
    for (int i = 1; i < argc; ++i) {
        auto takeValue = [&](std::wstring& target) -> bool {
            if (i + 1 >= argc) return false;
            target = argv[++i];
            return true;
        };
        arg = argv[i];
        
        std::wstring lowerArg = ToLower(arg);
        
        if (lowerArg == L"-h" || lowerArg == L"--help" || lowerArg == L"/?") {
            m_options.showHelp = true;
        }
        else if (lowerArg == L"-q" || lowerArg == L"--quiet") {
            m_options.quietMode = true;
        }
        else if (lowerArg == L"-d" || lowerArg == L"--download" ||
                 lowerArg == L"--download-pdb") {
            m_options.autoDownloadPdb = true;
        }
        else if (lowerArg == L"-e" || lowerArg == L"--export") {
            std::wstring value;
            if (takeValue(value)) m_options.exportFormat = ToLower(value);
        }
        else if (lowerArg == L"-o" || lowerArg == L"--output") {
            std::wstring value;
            if (takeValue(value)) m_options.exportPath = ExtractFilePath(value);
        }
        else if (lowerArg == L"-c" || lowerArg == L"--class") {
            takeValue(m_options.className);
        }
        else if (lowerArg == L"--header-mode") {
            std::wstring value;
            m_options.headerMode = takeValue(value) && !value.empty() ? ToLower(value) : L"invalid";
        }
        else if (lowerArg == L"-a" || lowerArg == L"--all") {
            m_options.exportAll = true;
        }
        else if (lowerArg == L"-l" || lowerArg == L"--list") {
            m_options.listClasses = true;
        }
        else if (lowerArg == L"--timing") {
            m_options.measureTiming = true;
        }
        else if (lowerArg == L"--lazy-types") {
            m_options.lazyTypeInventory = true;
        }
        else if (lowerArg == L"--cache-status") {
            m_options.showCacheStatus = true;
        }
        else if (lowerArg == L"--cache") {
            std::wstring value;
            if (takeValue(value)) { m_options.cachePath = ExtractFilePath(value); m_options.useCache = true; }
        }
        else if (lowerArg == L"--no-cache") {
            m_options.useCache = false;
        }
        else if (lowerArg == L"--diff") {
            std::wstring value;
            if (takeValue(value)) m_options.diffPdbPath = ExtractFilePath(value);
        }
        else if (lowerArg == L"--diff-output") {
            std::wstring value;
            if (takeValue(value)) m_options.diffOutputPath = ExtractFilePath(value);
        }
        else if (lowerArg == L"--template") {
            std::wstring value;
            if (takeValue(value)) m_options.templatePath = ExtractFilePath(value);
        }
        else if (lowerArg == L"--template-placeholder") {
            std::wstring value;
            if (takeValue(value)) m_options.templatePlaceholder = value;
        }
        else if (lowerArg == L"--overrides") {
            std::wstring value;
            if (takeValue(value)) m_options.overrideProfilePath = ExtractFilePath(value);
        }
        else if (lowerArg == L"--rename") {
            std::wstring value;
            if (takeValue(value) && !value.empty()) m_options.renameSpecs.push_back(value);
        }
        else if (lowerArg == L"--declaration") {
            std::wstring value;
            if (takeValue(value) && !value.empty()) m_options.declarationSpecs.push_back(value);
        }
        else if (lowerArg == L"--type" || lowerArg == L"--type-filter") {
            std::wstring value;
            if (takeValue(value) && !value.empty()) {
                m_options.typeFilters.push_back(value);
            }
        }
        else if (lowerArg == L"--no-base-types") {
            m_options.includeBaseTypes = false;
        }
        else if (lowerArg == L"--expand-base-classes") {
            m_options.expandBaseClasses = true;
            m_options.expandBaseClassesSpecified = true;
        }
        else if (lowerArg == L"--no-expand-base-classes") {
            m_options.expandBaseClasses = false;
            m_options.expandBaseClassesSpecified = true;
        }
        else if (IsPdbFile(arg)) {
            m_options.pdbPath = ExtractFilePath(arg);
        }
        else if (IsDllFile(arg)) {
            m_options.dllPath = ExtractFilePath(arg);
            m_options.autoDownloadPdb = true;
        }
        
        m_args.push_back(arg);
    }

    LocalFree(argv);

    return true;
}

std::wstring CommandLineManager::GetHelpText() const {
    std::wstring help = L"PDB Insight - PDB File Viewer\n\n";
    help += L"Usage: PDBInsight.exe [options] [file]\n\n";
    help += L"Options:\n";
    help += L"  -h, --help, /?     Show this help message\n";
    help += L"  -q, --quiet        Quiet mode (no UI, for batch processing)\n";
    help += L"      --cache <path> Use a specific parser cache file\n";
    help += L"      --no-cache     Disable parser cache for this run\n";
    help += L"      --cache-status Print whether the run loaded from cache and its PDB identity key\n";
    help += L"      --lazy-types   Enumerate types only; skip member layout reconstruction\n";
    help += L"      --header-mode direct|compilable  Compilable requires unfiltered fullheader\n";
    help += L"      --diff <pdb>   Compare another PDB and report ABI changes\n";
    help += L"      --diff-output <path> Write ABI diff JSON to a file\n";
    help += L"  -d, --download     Auto-download PDB for DLL/EXE files\n";
    help += L"  -e, --export <format> Export format: csv, classes-csv, xml, json, schema, enums, idl, rust, csharp, header, fullheader, allheaders, cheader, cheaders, fullcheader, template\n";
    help += L"      --template <path>  Template file for -e template\n";
    help += L"      --template-placeholder <text> Placeholder for unresolved/template positions\n";
    help += L"      --overrides <path> Type override profile (Original=Renamed per line)\n";
    help += L"      --rename <old=new>  Rename a recovered type (repeatable)\n";
    help += L"      --declaration <old=text> Override a reconstructed declaration (repeatable)\n";
    help += L"  -o, --output <path> Output file/directory path\n";
    help += L"  -c, --class <name> Export specific class/struct\n";
    help += L"      --type <name>  Restrict bulk exports to a type (repeatable)\n";
    help += L"      --no-base-types  Do not pull in base classes for --type filters\n";
    help += L"      --expand-base-classes     Flatten base-class members into derived types\n";
    help += L"      --no-expand-base-classes  Keep inheritance and do not duplicate base members\n";
    help += L"  -a, --all          Export all classes/structs\n";
    help += L"  -l, --list         List all classes in PDB\n\n";
    help += L"File:\n";
    help += L"  <pdb_file>         PDB file to open\n";
    help += L"  <dll/exe_file>     DLL/EXE file (will auto-download PDB)\n\n";
    help += L"Examples:\n";
    help += L"  PDBInsight.exe mylib.pdb\n";
    help += L"  PDBInsight.exe -d kernel32.dll\n";
    help += L"  PDBInsight.exe -e csv -o output.csv mylib.pdb\n";
    help += L"  PDBInsight.exe -e header -c MyClass -o MyClass.h mylib.pdb\n";
    help += L"  PDBInsight.exe -e allheaders -o ./headers mylib.pdb\n";
    help += L"  PDBInsight.exe -l mylib.pdb\n";
    return help;
}

void CommandLineManager::ShowHelp(HWND hWnd) const {
    std::wstring help = GetHelpText();
    if (hWnd) {
        MessageBoxW(hWnd, help.c_str(), L"PDB Insight Help", MB_OK | MB_ICONINFORMATION);
    }
    else {
        wprintf(L"%s\n", help.c_str());
    }
}

bool CommandLineManager::HasValidPdbPath() const {
    return !m_options.pdbPath.empty();
}

bool CommandLineManager::HasValidDllPath() const {
    return !m_options.dllPath.empty();
}

bool CommandLineManager::ShouldAutoDownloadPdb() const {
    return m_options.autoDownloadPdb && HasValidDllPath();
}

bool CommandLineManager::ShouldExport() const {
    return !m_options.exportFormat.empty() &&
        (HasValidPdbPath() || ShouldAutoDownloadPdb());
}

bool CommandLineManager::ShouldExportClass() const {
    return ShouldExport() && !m_options.className.empty();
}

bool CommandLineManager::ShouldListClasses() const {
    return m_options.listClasses && HasValidPdbPath();
}

namespace {
void WriteCommandLineText(HANDLE handle, const std::wstring& text) {
    if (!handle || handle == INVALID_HANDLE_VALUE || text.empty()) return;

    DWORD consoleMode = 0;
    if (GetConsoleMode(handle, &consoleMode)) {
        DWORD written = 0;
        WriteConsoleW(handle, text.c_str(), static_cast<DWORD>(text.size()), &written, nullptr);
        return;
    }

    const int utf8Size = WideCharToMultiByte(CP_UTF8, 0, text.c_str(),
        static_cast<int>(text.size()), nullptr, 0, nullptr, nullptr);
    if (utf8Size <= 0) return;
    std::string utf8(static_cast<size_t>(utf8Size), '\0');
    WideCharToMultiByte(CP_UTF8, 0, text.c_str(), static_cast<int>(text.size()),
        utf8.data(), utf8Size, nullptr, nullptr);
    DWORD written = 0;
    WriteFile(handle, utf8.data(), static_cast<DWORD>(utf8.size()), &written, nullptr);
}

void WriteCommandLineLine(HANDLE handle, const std::wstring& text) {
    WriteCommandLineText(handle, text + L"\r\n");
}

const ClassInfo* FindCommandLineType(const ModuleInfo& module, const std::wstring& name) {
    if (name.empty()) return nullptr;

    auto search = [&](const std::vector<ClassInfo>& types) -> const ClassInfo* {
        for (const auto& type : types) {
            if (_wcsicmp(type.name.c_str(), name.c_str()) == 0) return &type;
        }
        const std::wstring flattened = PDBHeaderGenerator::FlattenName(name);
        for (const auto& type : types) {
            if (_wcsicmp(PDBHeaderGenerator::FlattenName(type.name).c_str(),
                         flattened.c_str()) == 0) return &type;
        }
        return nullptr;
    };

    if (const ClassInfo* type = search(module.classes)) return type;
    if (const ClassInfo* type = search(module.structs)) return type;
    return search(module.unions);
}

bool CommandLineTypeMatches(const ClassInfo& type, const std::wstring& filter) {
    if (filter.empty()) return false;
    if (_wcsicmp(type.name.c_str(), filter.c_str()) == 0) return true;
    // Filters are also accepted as plain substrings, because real PDBs spell
    // types with namespace and template qualifiers that users rarely type in
    // full. Keep the exact and flattened comparisons first so a precise filter
    // cannot accidentally pull in unrelated records.
    const bool filterHasScopeOrTemplate =
        filter.find(L"::") != std::wstring::npos ||
        filter.find(L'<') != std::wstring::npos ||
        filter.find(L'*') != std::wstring::npos ||
        filter.find(L'?') != std::wstring::npos;
    if (filterHasScopeOrTemplate ||
        filter.size() >= static_cast<size_t>(6)) {
        // Substring matching is safe when the filter has enough identity to be
        // useful (qualified/template spellings or a reasonably long bare name).
        if (type.name.find(filter) != std::wstring::npos) return true;
        if (!filterHasScopeOrTemplate) return false;
    } else {
        // A bare filter is exact-only. Substring matching on a short name such
        // as "Board" or "RenderItem" is too broad and can pull tens of
        // thousands of records into a targeted export on a large PDB.
        const size_t scopePos = type.name.rfind(L"::");
        if (scopePos != std::wstring::npos &&
            type.name.compare(scopePos + 2, std::wstring::npos, filter) == 0) {
            return true;
        }
        const size_t templatePos = type.name.find(L'<');
        if (templatePos != std::wstring::npos &&
            type.name.compare(0, templatePos, filter) == 0) {
            return true;
        }
    }
    const std::wstring flattenedFilter = PDBHeaderGenerator::FlattenName(filter);
    return _wcsicmp(PDBHeaderGenerator::FlattenName(type.name).c_str(),
                    flattenedFilter.c_str()) == 0;
}

// Drop every type that is not selected by --type. Nested types are always kept
// because the enclosing declaration cannot compile without them; base classes
// are kept unless the caller explicitly opts out. This avoids materializing
// layouts for unrelated records on very large PDBs.
void FilterCommandLineTypes(ModuleInfo& module,
                            const std::vector<std::wstring>& filters,
                            bool includeBaseTypes) {
    if (filters.empty()) return;

    std::set<std::wstring> keep;
    auto select = [&](const std::vector<ClassInfo>& types) {
        for (const auto& type : types) {
            for (const auto& filter : filters) {
                if (CommandLineTypeMatches(type, filter)) {
                    keep.insert(type.name);
                    break;
                }
            }
        }
    };
    select(module.classes);
    select(module.structs);
    select(module.unions);

    if (includeBaseTypes && !keep.empty()) {
        bool changed = true;
        while (changed) {
            changed = false;
            auto addBases = [&](const std::vector<ClassInfo>& types) {
                for (const auto& type : types) {
                    if (keep.find(type.name) == keep.end()) continue;
                    for (const auto& base : type.baseClasses) {
                        if (keep.insert(base.name).second) changed = true;
                    }
                }
            };
            addBases(module.classes);
            addBases(module.structs);
            addBases(module.unions);
        }
    }

    auto filterGroup = [&](std::vector<ClassInfo>& types) {
        std::vector<ClassInfo> filtered;
        filtered.reserve(types.size());
        for (auto& type : types) {
            if (keep.find(type.name) != keep.end()) {
                filtered.push_back(std::move(type));
            }
        }
        types = std::move(filtered);
    };
    filterGroup(module.classes);
    filterGroup(module.structs);
    filterGroup(module.unions);
}

bool EnsureCommandLineDirectory(const std::wstring& path) {
    if (path.empty()) return false;
    if (CreateDirectoryW(path.c_str(), nullptr)) return true;
    return GetLastError() == ERROR_ALREADY_EXISTS &&
        (GetFileAttributesW(path.c_str()) & FILE_ATTRIBUTE_DIRECTORY) != 0;
}

std::wstring ResolveCommandLineFile(const std::wstring& requested,
                                    const std::wstring& defaultName) {
    if (requested.empty()) return defaultName;
    const DWORD attributes = GetFileAttributesW(requested.c_str());
    const bool isDirectory = attributes != INVALID_FILE_ATTRIBUTES &&
        (attributes & FILE_ATTRIBUTE_DIRECTORY) != 0;
    if (!isDirectory) return requested;
    return requested + L"\\" + defaultName;
}
}

bool CommandLineManager::ShouldRunCommandLine() const {
    return m_options.showHelp || m_options.quietMode ||
        ShouldExport() || ShouldListClasses() || !m_options.diffPdbPath.empty() ||
        (m_options.lazyTypeInventory && m_options.listClasses && HasValidPdbPath());
}

int CommandLineManager::RunCommandLine() const {
    const HANDLE output = GetStdHandle(STD_OUTPUT_HANDLE);
    const HANDLE errorOutput = GetStdHandle(STD_ERROR_HANDLE);

    if (m_options.showHelp) {
        WriteCommandLineLine(output, GetHelpText());
        return 0;
    }
    const bool compilable = m_options.headerMode == L"compilable";
    if ((!m_options.headerMode.empty() && !compilable && m_options.headerMode != L"direct") ||
        (compilable && (m_options.exportFormat != L"fullheader" ||
                        !m_options.typeFilters.empty() || !m_options.className.empty() ||
                        m_options.listClasses || !m_options.diffPdbPath.empty()))) {
        WriteCommandLineLine(errorOutput, L"Use -e fullheader --header-mode compilable without type filters.");
        return 2;
    }

    ConfigManager::GetInstance().Load();
    if (!m_options.templatePlaceholder.empty()) {
        ExportSettings cliSettings =
            ConfigManager::GetInstance().GetExportSettings();
        cliSettings.templatePlaceholder = m_options.templatePlaceholder;
        ConfigManager::GetInstance().SetExportSettings(cliSettings);
    }
    const bool configCacheEnabled = ConfigManager::GetInstance().GetParseCacheEnabled();
    const std::wstring configuredLanguage = ConfigManager::GetInstance().GetLanguage();
    if (!LanguageManager::GetInstance().LoadLanguageByCode(configuredLanguage)) {
        LanguageManager::GetInstance().DetectAndLoadSystemLanguage();
    }
    // Type-recovery overrides (--overrides profile plus repeatable --rename
    // old=new specs) feed the shared header/export pipeline, so a corrected
    // name appears in headers, JSON, CSV, XML, and cross-language output.
    TypeOverrideStore::GetInstance().Clear();
    if (!m_options.overrideProfilePath.empty()) {
        if (!TypeOverrideStore::GetInstance().Load(m_options.overrideProfilePath)) {
            WriteCommandLineLine(errorOutput, L"Failed to load override profile: " + m_options.overrideProfilePath);
            return 2;
        }
    }
    for (const auto& spec : m_options.renameSpecs) {
        if (!TypeOverrideStore::GetInstance().ApplyRenameSpec(spec)) {
            WriteCommandLineLine(errorOutput, L"Invalid --rename spec (expected old=new): " + spec);
            return 2;
        }
    }
    for (const auto& spec : m_options.declarationSpecs) {
        if (!TypeOverrideStore::GetInstance().ApplyDeclarationSpec(spec)) {
            WriteCommandLineLine(errorOutput,
                L"Invalid --declaration spec (expected old=declaration): " + spec);
            return 2;
        }
    }
    HRESULT comResult = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    if (FAILED(comResult) && comResult != RPC_E_CHANGED_MODE) {
        WriteCommandLineLine(errorOutput, L"Failed to initialize COM");
        return 3;
    }

    std::wstring pdbPath = m_options.pdbPath;
    if (pdbPath.empty() && ShouldAutoDownloadPdb()) {
        PDBDownloadResult download = PDBDownloader::GetInstance().DownloadPDBForDll(m_options.dllPath);
        if (!download.success) {
            WriteCommandLineLine(errorOutput, L"PDB download failed: " + download.errorMessage);
            return 3;
        }
        pdbPath = download.pdbPath;
    }

    if (pdbPath.empty()) {
        WriteCommandLineLine(errorOutput, L"A PDB or DLL/EXE input is required.");
        return 2;
    }

    for (const auto& path : {m_options.exportPath, m_options.diffOutputPath}) {
        std::error_code ec;
        if (!path.empty() && (std::filesystem::equivalent(path, pdbPath, ec) ||
            std::filesystem::equivalent(path, m_options.diffPdbPath, ec))) {
            WriteCommandLineLine(errorOutput, L"Output and input must be different files.");
            return 2;
        }
    }

    int lastReportedProgress = -1;
    PdbLoadResult loadResult;
    const bool targeted = !m_options.typeFilters.empty() && !m_options.lazyTypeInventory &&
        !PDBCache::IsCacheFilePath(pdbPath) && m_options.diffPdbPath.empty();
    if (targeted) {
        loadResult = LoadSelectedPdbTypes(
            pdbPath,
            m_options.cachePath,
            m_options.useCache && configCacheEnabled,
            true,
            m_options.typeFilters,
            [&](int percent, const std::wstring& status) {
                if (m_options.quietMode) return;
                if (percent < 100 && percent - lastReportedProgress < 5) return;
                lastReportedProgress = percent;
                WriteCommandLineLine(errorOutput, L"Progress " + std::to_wstring(percent) + L"%: " + status);
            },
            nullptr,
            ConfigManager::GetInstance().GetExportSettings().reconstructNestedTypes,
            m_options.includeBaseTypes);
    } else {
        loadResult = PdbLoadService::Load(
            pdbPath,
            m_options.cachePath,
            m_options.useCache && configCacheEnabled,
            m_options.useCache && configCacheEnabled,
            [&](int percent, const std::wstring& status) {
                if (m_options.quietMode) return;
                if (percent < 100 && percent - lastReportedProgress < 5) return;
                lastReportedProgress = percent;
                WriteCommandLineLine(errorOutput, L"Progress " + std::to_wstring(percent) + L"%: " + status);
            },
            nullptr,
            ConfigManager::GetInstance().GetExportSettings().reconstructNestedTypes,
            m_options.lazyTypeInventory && m_options.listClasses, m_options.measureTiming);
    }
    if (!loadResult.success) {
        WriteCommandLineLine(errorOutput, L"Failed to open PDB: " + loadResult.errorMessage);
        return 3;
    }
    ModuleInfo module = std::move(loadResult.module);
    module.pdbFileName = pdbPath;
    if (!targeted) {
        FilterCommandLineTypes(module, m_options.typeFilters, m_options.includeBaseTypes);
    }
    if (m_options.showCacheStatus) {
        WriteCommandLineLine(output, loadResult.fromCache
            ? L"Cache: hit" : L"Cache: miss");
        WriteCommandLineLine(output, L"Cache key: " + loadResult.pdbIdentity);
        if (loadResult.resumedRecords)
            WriteCommandLineLine(output, L"Cache resumed: " + std::to_wstring(loadResult.resumedRecords));
    }


    if (!m_options.diffPdbPath.empty()) {
        if (m_options.diffPdbPath == pdbPath) {
            WriteCommandLineLine(errorOutput, L"The baseline PDB must be different from the current PDB.");
            if (SUCCEEDED(comResult)) CoUninitialize();
            return 2;
        }
        PdbLoadResult baseline = PdbLoadService::Load(
            m_options.diffPdbPath,
            L"",
            m_options.useCache && configCacheEnabled,
            m_options.useCache && configCacheEnabled,
            nullptr,
            nullptr,
            ConfigManager::GetInstance().GetExportSettings().reconstructNestedTypes);
        if (!baseline.success) {
            WriteCommandLineLine(errorOutput,
                L"Failed to open baseline PDB: " + baseline.errorMessage);
            if (SUCCEEDED(comResult)) CoUninitialize();
            return 3;
        }
        baseline.module.pdbFileName = m_options.diffPdbPath;
        FilterCommandLineTypes(baseline.module, m_options.typeFilters, m_options.includeBaseTypes);

        AbiDiffResult diff = AbiDiffer::Compare(baseline.module, module);
        std::wstring diffOutput = m_options.diffOutputPath;
        if (diffOutput.empty()) {
            diffOutput = m_options.exportPath.empty() ? L"abi-diff.json" : m_options.exportPath;
            diffOutput = ResolveCommandLineFile(diffOutput, L"abi-diff.json");
        }
        if (!AbiDiffer::WriteJson(diff, diffOutput)) {
            WriteCommandLineLine(errorOutput, L"Failed to write ABI diff: " + diffOutput);
            if (SUCCEEDED(comResult)) CoUninitialize();
            return 4;
        }
        WriteCommandLineLine(output,
            L"ABI diff: " + std::to_wstring(diff.breakingChanges) + L" breaking change(s), " +
            std::to_wstring(diff.changes.size()) + L" total change(s)");
        WriteCommandLineLine(output, L"Exported: " + diffOutput);
        if (SUCCEEDED(comResult)) CoUninitialize();
        return 0;
    }

    if (m_options.measureTiming) {
        const auto parseMs = loadResult.parseMs;
        std::wstring stageText;
        for (const auto& fragment : loadResult.stageTimings) {
            if (!stageText.empty()) stageText += L" ";
            stageText += fragment;
        }
        WriteCommandLineLine(errorOutput,
            L"Timing: parse " + std::to_wstring(parseMs) + L" ms | classes " +
            std::to_wstring(module.classes.size()) + L" structs " +
            std::to_wstring(module.structs.size()) + L" unions " +
            std::to_wstring(module.unions.size()));
        if (!stageText.empty()) {
            WriteCommandLineLine(errorOutput, L"Timing: stages " + stageText);
        }
    }

    if (m_options.listClasses) {
        auto writeGroup = [&](const wchar_t* label, const std::vector<ClassInfo>& types) {
            WriteCommandLineLine(output, label);
            for (const auto& type : types) WriteCommandLineLine(output, L"  " + type.name);
        };
        writeGroup(L"Classes:", module.classes);
        writeGroup(L"Structs:", module.structs);
        writeGroup(L"Unions:", module.unions);
        return 0;
    }

    if (m_options.exportFormat.empty()) return 0;

    const ExportSettings& settings = ConfigManager::GetInstance().GetExportSettings();
    const bool expandBaseClasses = m_options.expandBaseClassesSpecified ? m_options.expandBaseClasses : ConfigManager::GetInstance().GetExpandBaseClasses();
    const NumberDisplayMode numberMode = ConfigManager::GetInstance().GetNumberMode();
    const std::wstring language = ConfigManager::GetInstance().GetLanguage();
    std::wstring outputPath = m_options.exportPath;
    bool success = false;

    if (m_options.exportFormat == L"csv") {
        outputPath = ResolveCommandLineFile(outputPath, L"export.csv");
        success = PDBExporter::ExportToCSV(module, outputPath, expandBaseClasses, language);
    } else if (m_options.exportFormat == L"classes-csv") {
        outputPath = ResolveCommandLineFile(outputPath, L"classes.csv");
        // The separate class/struct/union lists must share one export so the
        // later groups do not overwrite the earlier ones. This also matches the
        // GUI path, which merges the three groups before writing the file.
        std::vector<ClassInfo> orderedTypes;
        orderedTypes.reserve(module.classes.size() + module.structs.size() +
                             module.unions.size());
        orderedTypes.insert(orderedTypes.end(), module.classes.begin(), module.classes.end());
        orderedTypes.insert(orderedTypes.end(), module.structs.begin(), module.structs.end());
        orderedTypes.insert(orderedTypes.end(), module.unions.begin(), module.unions.end());
        success = PDBExporter::ExportClassesToCSV(orderedTypes, outputPath,
            expandBaseClasses, language, &module);
    } else if (m_options.exportFormat == L"xml") {
        outputPath = ResolveCommandLineFile(outputPath, L"export.xml");
        success = PDBExporter::ExportToXML(module, outputPath, expandBaseClasses);
    } else if (m_options.exportFormat == L"json") {
        outputPath = ResolveCommandLineFile(outputPath, L"layout.json");
        success = PDBExporter::ExportToJson(module, outputPath, expandBaseClasses);
    } else if (m_options.exportFormat == L"schema" ||
               m_options.exportFormat == L"json-schema") {
        outputPath = ResolveCommandLineFile(outputPath, L"layout.schema.json");
        success = PDBExporter::ExportSymbolJsonSchema(outputPath);
    } else if (m_options.exportFormat == L"enums") {
        outputPath = ResolveCommandLineFile(outputPath, L"enums.h");
        success = PDBHeaderGenerator::GenerateExplicitEnumsHeader(module, outputPath, settings,
            numberMode, expandBaseClasses);
    } else if (m_options.exportFormat == L"idl") {
        outputPath = ResolveCommandLineFile(outputPath, L"export.idl");
        success = PDBExporter::ExportToIdl(module, outputPath, expandBaseClasses);
    } else if (m_options.exportFormat == L"rust") {
        outputPath = ResolveCommandLineFile(outputPath, L"layout.rs");
        success = PDBExporter::ExportToRust(module, outputPath, expandBaseClasses);
    } else if (m_options.exportFormat == L"csharp" || m_options.exportFormat == L"cs") {
        outputPath = ResolveCommandLineFile(outputPath, L"layout.cs");
        success = PDBExporter::ExportToCSharp(module, outputPath, expandBaseClasses);
    } else if (m_options.exportFormat == L"template" || m_options.exportFormat == L"scripted") {
        if (m_options.templatePath.empty()) {
            WriteCommandLineLine(errorOutput, L"--template is required for template export.");
            if (SUCCEEDED(comResult)) CoUninitialize();
            return 2;
        }
        outputPath = ResolveCommandLineFile(outputPath, L"template-export.txt");
        success = TemplateExporter::ExportFile(module, m_options.templatePath,
            outputPath, expandBaseClasses);
    } else if (m_options.exportFormat == L"fullcheader") {
        ExportSettings cSettings = settings;
        cSettings.idaCompatible = true;
        outputPath = ResolveCommandLineFile(outputPath, L"full.h");
        success = PDBHeaderGenerator::GenerateFullHeader(module, outputPath, cSettings,
            numberMode, expandBaseClasses);
    } else if (m_options.exportFormat == L"fullheader") {
        ExportSettings cppSettings = settings;
        cppSettings.idaCompatible = false;
        outputPath = ResolveCommandLineFile(outputPath, compilable ? L"Layouts.h" : L"full.hpp");
        success = compilable ? LayoutHeader::Write(module, outputPath) :
            PDBHeaderGenerator::GenerateFullHeader(module, outputPath, cppSettings,
            numberMode, expandBaseClasses);
    } else if (m_options.exportFormat == L"cheader" ||
               m_options.exportFormat == L"cheaders") {
        ExportSettings cSettings = settings;
        cSettings.idaCompatible = true;
        const bool exportAll = m_options.exportAll || m_options.exportFormat == L"cheaders";
        if (exportAll) {
            outputPath = outputPath.empty() ? L"c-headers" : outputPath;
            if (!EnsureCommandLineDirectory(outputPath)) {
                WriteCommandLineLine(errorOutput, L"Cannot create output directory: " + outputPath);
                return 4;
            }
            success = PDBHeaderGenerator::GenerateAllHeaders(module, outputPath, cSettings,
                numberMode, expandBaseClasses);
        } else {
            const ClassInfo* type = FindCommandLineType(module, m_options.className);
            if (!type) {
                WriteCommandLineLine(errorOutput, L"Class/struct not found: " + m_options.className);
                if (SUCCEEDED(comResult)) CoUninitialize();
                return 4;
            }
            const std::wstring baseName = cSettings.flattenNamespaces
                ? PDBHeaderGenerator::FlattenName(type->name) : type->name;
            outputPath = ResolveCommandLineFile(outputPath, baseName + L".h");
            success = PDBHeaderGenerator::GenerateClassHeader(*type, outputPath, cSettings,
                numberMode, expandBaseClasses, &module);
        }
    } else if (m_options.exportFormat == L"header" ||
               m_options.exportFormat == L"allheaders") {
        ExportSettings cppSettings = settings;
        if (m_options.headerMode == L"direct") cppSettings.idaCompatible = false;
        const bool exportAll = m_options.exportAll ||
            m_options.exportFormat == L"allheaders";
        if (exportAll) {
            outputPath = outputPath.empty() ? L"headers" : outputPath;
            if (!EnsureCommandLineDirectory(outputPath)) {
                WriteCommandLineLine(errorOutput, L"Cannot create output directory: " + outputPath);
                return 4;
            }
            success = PDBHeaderGenerator::GenerateAllHeaders(module, outputPath, cppSettings,
                numberMode, expandBaseClasses);
        } else {
            const ClassInfo* type = FindCommandLineType(module, m_options.className);
            if (!type) {
                WriteCommandLineLine(errorOutput, L"Class/struct not found: " + m_options.className);
                if (SUCCEEDED(comResult)) CoUninitialize();
                return 4;
            }
            const std::wstring baseName = settings.flattenNamespaces
                ? PDBHeaderGenerator::FlattenName(type->name) : type->name;
            outputPath = ResolveCommandLineFile(outputPath, baseName + L".h");
            if (!m_options.exportPath.empty()) {
                const DWORD attributes = GetFileAttributesW(m_options.exportPath.c_str());
                const bool exportPathIsDirectory = attributes != INVALID_FILE_ATTRIBUTES &&
                    (attributes & FILE_ATTRIBUTE_DIRECTORY) != 0;
                if (!exportPathIsDirectory) {
                    const size_t separator = outputPath.find_last_of(L"\\/");
                    if (separator != std::wstring::npos) {
                        const std::wstring parent = outputPath.substr(0, separator);
                        if (!EnsureCommandLineDirectory(parent)) {
                            WriteCommandLineLine(errorOutput,
                                L"Cannot create output directory: " + parent);
                            if (SUCCEEDED(comResult)) CoUninitialize();
                            return 4;
                        }
                    }
                }
            }
            success = PDBHeaderGenerator::GenerateClassHeader(*type, outputPath, cppSettings,
                numberMode, expandBaseClasses, &module);
        }
    } else {
        WriteCommandLineLine(errorOutput, L"Unsupported export format: " + m_options.exportFormat);
        if (SUCCEEDED(comResult)) CoUninitialize();
        return 2;
    }

    if (!success) {
        WriteCommandLineLine(errorOutput, L"Export failed: " + outputPath);
        if (SUCCEEDED(comResult)) CoUninitialize();
        return 4;
    }

    if (m_options.showCacheStatus) {
        WriteCommandLineLine(output, L"Exported: " + outputPath);
    }
    if (SUCCEEDED(comResult)) CoUninitialize();
    return 0;
}

std::wstring CommandLineManager::ExtractFilePath(const std::wstring& arg) {
    if (arg.empty()) return L"";
    
    std::wstring path = arg;
    if (path[0] == L'"') {
        size_t endPos = path.find(L'"', 1);
        if (endPos != std::wstring::npos) {
            path = path.substr(1, endPos - 1);
        }
    }
    return path;
}

bool CommandLineManager::IsPdbFile(const std::wstring& path) {
    std::wstring lower = ToLower(path);
    constexpr size_t suffixLength = 4;
    return (lower.size() >= suffixLength &&
        lower.compare(lower.size() - suffixLength, suffixLength, L".pdb") == 0) ||
        PDBCache::IsCacheFilePath(lower);
}

bool CommandLineManager::IsDllFile(const std::wstring& path) {
    std::wstring lower = ToLower(path);
    auto hasSuffix = [&](const wchar_t* suffix) {
        const size_t length = wcslen(suffix);
        return lower.size() >= length &&
            lower.compare(lower.size() - length, length, suffix) == 0;
    };
    return hasSuffix(L".dll") || hasSuffix(L".exe");
}

std::wstring CommandLineManager::ToLower(const std::wstring& str) {
    std::wstring result = str;
    std::transform(result.begin(), result.end(), result.begin(), ::towlower);
    return result;
}
