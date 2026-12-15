#include "ExportManager.h"
#include "LayoutHeader.h"
#include "AbiDiffer.h"
#include "PDBCache.h"
#include "PdbLoadService.h"
#include "TemplateExporter.h"
#include "TreeNodeHelper.h"
#include "HeaderViewManager.h"
#include <cstdio>


namespace {
bool EnsureLoaded(HWND owner) {
    if (g_pdbLoaded) return true;
    MessageBoxW(owner, LANG_STR(L"msg_open_pdb_first").c_str(), LANG_STR(L"msg_info").c_str(),
        MB_OK | MB_ICONINFORMATION);
    return false;
}

void ShowResult(HWND owner, bool success, bool partial = false) {
    if (success) {
        MessageBoxW(owner, LANG_STR(L"msg_export_success").c_str(), LANG_STR(L"msg_success").c_str(),
            MB_OK | MB_ICONINFORMATION);
    } else {
        const std::wstring& text = partial ? LANG_STR(L"msg_export_partial") : LANG_STR(L"msg_export_fail");
        MessageBoxW(owner, text.c_str(), partial ? LANG_STR(L"msg_warning").c_str() : LANG_STR(L"msg_error").c_str(),
            MB_OK | (partial ? MB_ICONWARNING : MB_ICONERROR));
    }
}

void AppendFilter(std::wstring& filter, const std::wstring& label, const wchar_t* pattern) {
    filter += label;
    filter.push_back(L'\0');
    filter += pattern;
    filter.push_back(L'\0');
}

std::wstring MakeFilter(const std::wstring& label, const wchar_t* pattern) {
    std::wstring filter;
    AppendFilter(filter, label, pattern);
    AppendFilter(filter, LANG_STR(L"filter_all") + L" (*.*)", L"*.*");
    filter.push_back(L'\0');
    return filter;
}

bool PromptSaveFile(HWND owner, const std::wstring& filter, const std::wstring& defaultFile,
                    const wchar_t* extension, std::wstring& selectedPath) {
    std::vector<WCHAR> file(MAX_PATH);
    wcscpy_s(file.data(), file.size(), defaultFile.c_str());
    OPENFILENAMEW dialog{};
    dialog.lStructSize = sizeof(dialog);
    dialog.hwndOwner = owner;
    dialog.lpstrFilter = filter.c_str();
    dialog.lpstrFile = file.data();
    dialog.nMaxFile = static_cast<DWORD>(file.size());
    dialog.Flags = OFN_OVERWRITEPROMPT | OFN_PATHMUSTEXIST;
    dialog.lpstrDefExt = extension;
    if (!GetSaveFileNameW(&dialog)) return false;
    selectedPath = file.data();
    return true;
}

const ClassInfo* GetSelectedClass(size_t& index) {
    HTREEITEM selected = TreeView_GetSelection(hTreeView);
    if (!selected) return nullptr;
    TVITEM item{};
    item.mask = TVIF_PARAM;
    item.hItem = selected;
    if (!TreeView_GetItem(hTreeView, &item)) return nullptr;
    DWORD param = static_cast<DWORD>(item.lParam);
    if (!TreeNodeParamHelper::IsClassNode(param) &&
        !TreeNodeParamHelper::IsStructNode(param) &&
        !TreeNodeParamHelper::IsUnionNode(param)) return nullptr;

    index = TreeNodeParamHelper::GetIndex(param);
    if (TreeNodeParamHelper::IsClassNode(param) && index < g_moduleInfo.classes.size()) return &g_moduleInfo.classes[index];
    if (TreeNodeParamHelper::IsStructNode(param) && index < g_moduleInfo.structs.size()) return &g_moduleInfo.structs[index];
    if (TreeNodeParamHelper::IsUnionNode(param) && index < g_moduleInfo.unions.size()) return &g_moduleInfo.unions[index];
    return nullptr;
}
}

namespace {
std::wstring PreviewTempPath(const wchar_t* suffix) {
    wchar_t tempDir[MAX_PATH]{};
    wchar_t tempFile[MAX_PATH]{};
    GetTempPathW(_countof(tempDir), tempDir);
    GetTempFileNameW(tempDir, L"pdb", 0, tempFile);
    std::wstring path = tempFile;
    path += suffix;
    DeleteFileW(tempFile);
    return path;
}

std::wstring ReadUtf8Preview(const std::wstring& path) {
    HANDLE file = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ,
        nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) return {};
    LARGE_INTEGER size{};
    std::wstring result;
    if (GetFileSizeEx(file, &size) && size.QuadPart >= 0 && size.QuadPart <= INT_MAX) {
        std::string bytes(static_cast<size_t>(size.QuadPart), '\0');
        DWORD read = 0;
        if (bytes.empty() || ReadFile(file, bytes.data(), static_cast<DWORD>(bytes.size()), &read, nullptr)) {
            bytes.resize(read);
            if (!bytes.empty()) {
                int chars = MultiByteToWideChar(CP_UTF8, 0, bytes.data(),
                    static_cast<int>(bytes.size()), nullptr, 0);
                if (chars > 0) {
                    result.resize(static_cast<size_t>(chars));
                    MultiByteToWideChar(CP_UTF8, 0, bytes.data(),
                        static_cast<int>(bytes.size()), result.data(), chars);
                }
            }
        }
    }
    CloseHandle(file);
    DeleteFileW(path.c_str());
    return result;
}

void ShowPreviewText(const std::wstring& text, const std::wstring& title) {
    if (!hRichEdit) return;
    // Export previews can contain millions of characters and are not C++
    // source. Running the header lexer over CSV/XML/JSON/Rust/C# made the
    // window appear hung after the menu selection. Keep those previews as
    // plain text; the current-header option still uses the normal highlighter.
    SetWindowTextW(hRichEdit, text.c_str());
    if (hStatusBar) SetWindowTextW(hStatusBar, title.c_str());
}
}

void PreviewExport(HWND owner, int format) {
    if (!EnsureLoaded(owner)) return;

    // Header-view previews are type-scoped. Copy only the selected
    // class/struct/union into a temporary module so every exporter keeps its
    // normal format logic without traversing the entire loaded PDB.
    size_t selectedIndex = 0;
    const ClassInfo* selectedType = GetSelectedClass(selectedIndex);
    if (!selectedType) {
        MessageBoxW(owner, LANG_STR(L"msg_select_valid_class").c_str(),
            LANG_STR(L"msg_info").c_str(), MB_OK | MB_ICONINFORMATION);
        return;
    }
    ModuleInfo previewModule;
    previewModule.name = g_moduleInfo.name;
    previewModule.pdbFileName = g_moduleInfo.pdbFileName;
    if (selectedType->isUnion) previewModule.unions.push_back(*selectedType);
    else if (selectedType->isStruct) previewModule.structs.push_back(*selectedType);
    else previewModule.classes.push_back(*selectedType);

    std::wstring path;
    std::wstring text;
    std::wstring title;
    switch (format) {
    case ID_PREVIEW_CSV:
        path = PreviewTempPath(L".csv");
        PDBExporter::ExportToCSV(previewModule, path, g_expandBaseClasses, g_currentLanguage);
        title = LANG_STR(L"preview_csv");
        break;
    case ID_PREVIEW_XML:
        path = PreviewTempPath(L".xml");
        PDBExporter::ExportToXML(previewModule, path, g_expandBaseClasses);
        title = LANG_STR(L"preview_xml");
        break;
    case ID_PREVIEW_JSON:
        path = PreviewTempPath(L".json");
        PDBExporter::ExportToJson(previewModule, path, g_expandBaseClasses);
        title = LANG_STR(L"preview_json");
        break;
    case ID_PREVIEW_IDL:
        path = PreviewTempPath(L".idl");
        PDBExporter::ExportToIdl(previewModule, path, g_expandBaseClasses);
        title = LANG_STR(L"preview_idl");
        break;
    case ID_PREVIEW_RUST:
        path = PreviewTempPath(L".rs");
        PDBExporter::ExportToRust(previewModule, path, g_expandBaseClasses);
        title = LANG_STR(L"preview_rust");
        break;
    case ID_PREVIEW_CSHARP:
        path = PreviewTempPath(L".cs");
        PDBExporter::ExportToCSharp(previewModule, path, g_expandBaseClasses);
        title = LANG_STR(L"preview_csharp");
        break;
    case ID_PREVIEW_HEADER: {
        HTREEITEM selected = TreeView_GetSelection(hTreeView);
        if (!selected) return;
        ShowHeaderView(selected);
        if (hStatusBar) SetWindowTextW(hStatusBar, LANG_STR(L"preview_header").c_str());
        return;
    }
    default:
        return;
    }
    if (!path.empty()) text = ReadUtf8Preview(path);
    if (text.empty()) {
        MessageBoxW(owner, LANG_STR(L"msg_export_fail").c_str(), LANG_STR(L"msg_error").c_str(),
            MB_OK | MB_ICONERROR);
        return;
    }
    ShowPreviewText(text, title);
}

void ExportToCSV(HWND owner) {
    if (!EnsureLoaded(owner)) return;
    std::wstring path;
    std::wstring filter = MakeFilter(LANG_STR(L"filter_csv") + L" (*.csv)", L"*.csv");
    if (!PromptSaveFile(owner, filter, L"export.csv", L"csv", path)) return;
    ShowResult(owner, PDBExporter::ExportToCSV(g_moduleInfo, path, g_expandBaseClasses, g_currentLanguage));
}

void ExportToXML(HWND owner) {
    if (!EnsureLoaded(owner)) return;
    std::wstring path;
    std::wstring filter = MakeFilter(LANG_STR(L"filter_xml") + L" (*.xml)", L"*.xml");
    if (!PromptSaveFile(owner, filter, L"export.xml", L"xml", path)) return;
    ShowResult(owner, PDBExporter::ExportToXML(g_moduleInfo, path, g_expandBaseClasses));
}

void ExportToJson(HWND owner) {
    if (!EnsureLoaded(owner)) return;
    std::wstring path;
    std::wstring filter = MakeFilter(LANG_STR(L"filter_json") + L" (*.json)", L"*.json");
    if (!PromptSaveFile(owner, filter, L"export.json", L"json", path)) return;
    ShowResult(owner, PDBExporter::ExportToJson(g_moduleInfo, path, g_expandBaseClasses));
}

void ExportToIdl(HWND owner) {
    if (!EnsureLoaded(owner)) return;
    std::wstring path;
    std::wstring filter = MakeFilter(LANG_STR(L"filter_idl") + L" (*.idl)", L"*.idl");
    if (!PromptSaveFile(owner, filter, L"export.idl", L"idl", path)) return;
    ShowResult(owner, PDBExporter::ExportToIdl(g_moduleInfo, path, g_expandBaseClasses));
}

void ExportToRust(HWND owner) {
    if (!EnsureLoaded(owner)) return;
    std::wstring path;
    std::wstring filter = MakeFilter(LANG_STR(L"filter_rust") + L" (*.rs)", L"*.rs");
    if (!PromptSaveFile(owner, filter, L"layout.rs", L"rs", path)) return;
    ShowResult(owner, PDBExporter::ExportToRust(g_moduleInfo, path, g_expandBaseClasses));
}

void ExportToCSharp(HWND owner) {
    if (!EnsureLoaded(owner)) return;
    std::wstring path;
    std::wstring filter = MakeFilter(LANG_STR(L"filter_csharp") + L" (*.cs)", L"*.cs");
    if (!PromptSaveFile(owner, filter, L"layout.cs", L"cs", path)) return;
    ShowResult(owner, PDBExporter::ExportToCSharp(g_moduleInfo, path, g_expandBaseClasses));
}

void ExportTemplate(HWND owner) {
    if (!EnsureLoaded(owner)) return;
    std::wstring path;
    std::wstring filter = MakeFilter(LANG_STR(L"filter_text") + L" (*.txt)", L"*.txt");
    if (!PromptSaveFile(owner, filter, L"template-export.txt", L"txt", path)) return;

    std::wstring templatePath;
    std::wstring templateFilter = MakeFilter(LANG_STR(L"filter_template") + L" (*.tpl)", L"*.tpl");
    OPENFILENAMEW dialog{};
    std::vector<WCHAR> file(MAX_PATH);
    dialog.lStructSize = sizeof(dialog);
    dialog.hwndOwner = owner;
    dialog.lpstrFilter = templateFilter.c_str();
    dialog.lpstrFile = file.data();
    dialog.nMaxFile = static_cast<DWORD>(file.size());
    dialog.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST;
    dialog.lpstrDefExt = L"tpl";
    if (!GetOpenFileNameW(&dialog)) return;
    templatePath = file.data();
    ShowResult(owner, TemplateExporter::ExportFile(g_moduleInfo, templatePath,
        path, g_expandBaseClasses));
}
void ExportAbiDiff(HWND owner) {
    if (!EnsureLoaded(owner)) return;
    std::wstring baselinePath;
    std::wstring filter = MakeFilter(LANG_STR(L"filter_pdb") + L" (*.pdb)", L"*.pdb");
    OPENFILENAMEW dialog{};
    std::vector<WCHAR> file(MAX_PATH);
    dialog.lStructSize = sizeof(dialog);
    dialog.hwndOwner = owner;
    dialog.lpstrFilter = filter.c_str();
    dialog.lpstrFile = file.data();
    dialog.nMaxFile = static_cast<DWORD>(file.size());
    dialog.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST;
    dialog.lpstrDefExt = L"pdb";
    if (!GetOpenFileNameW(&dialog)) return;
    baselinePath = file.data();

    const std::wstring cachePath = PDBCache::GetDefaultCachePath(baselinePath);
    PdbLoadResult baseline = PdbLoadService::Load(
        baselinePath, cachePath, true, false, nullptr, nullptr, true, false);
    if (!baseline.success) {
        MessageBoxW(owner, LANG_STR(L"msg_open_pdb_first").c_str(), LANG_STR(L"msg_error").c_str(),
            MB_OK | MB_ICONERROR);
        return;
    }
    AbiDiffResult diff = AbiDiffer::Compare(baseline.module, g_moduleInfo);
    std::wstring outputPath = baselinePath + L".abi-diff.json";
    std::wstring outputFilter = MakeFilter(LANG_STR(L"filter_json") + L" (*.json)", L"*.json");
    if (!PromptSaveFile(owner, outputFilter, L"abi-diff.json", L"json", outputPath)) return;
    ShowResult(owner, AbiDiffer::WriteJson(diff, outputPath));
}
void ExportFunctionsToCSV(HWND owner) {
    if (!EnsureLoaded(owner)) return;
    std::wstring path;
    std::wstring filter = MakeFilter(LANG_STR(L"filter_csv") + L" (*.csv)", L"*.csv");
    if (!PromptSaveFile(owner, filter, L"functions.csv", L"csv", path)) return;
    ShowResult(owner, PDBExporter::ExportFunctionsToCSV(g_moduleInfo.functions, path, g_currentLanguage));
}

void ExportClassesToCSV(HWND owner) {
    if (!EnsureLoaded(owner)) return;
    std::wstring path;
    std::wstring filter = MakeFilter(LANG_STR(L"filter_csv") + L" (*.csv)", L"*.csv");
    if (!PromptSaveFile(owner, filter, L"classes.csv", L"csv", path)) return;

    std::vector<ClassInfo> classes;
    classes.insert(classes.end(), g_moduleInfo.classes.begin(), g_moduleInfo.classes.end());
    classes.insert(classes.end(), g_moduleInfo.structs.begin(), g_moduleInfo.structs.end());
    classes.insert(classes.end(), g_moduleInfo.unions.begin(), g_moduleInfo.unions.end());
    ShowResult(owner, PDBExporter::ExportClassesToCSV(classes, path, g_expandBaseClasses, g_currentLanguage, &g_moduleInfo));
}

void ExportHeader(HWND owner, HeaderMode mode) {
    if (!EnsureLoaded(owner)) return;
    size_t index = 0;
    const ClassInfo* selectedClass = GetSelectedClass(index);
    if (!selectedClass) {
        MessageBoxW(owner, LANG_STR(L"msg_select_valid_class").c_str(), LANG_STR(L"msg_info").c_str(),
            MB_OK | MB_ICONINFORMATION);
        return;
    }

    auto settings = ConfigManager::GetInstance().GetExportSettings();
    settings.idaCompatible = mode == HeaderMode::C;
    std::wstring defaultName = PDBHeaderGenerator::FlattenName(selectedClass->name).substr(0, 100);
    for (auto& ch : defaultName) if (wcschr(L"\\/?\"|", ch)) ch = L'_';
    defaultName += L".h";
    std::wstring path;
    std::wstring filter = MakeFilter(LANG_STR(L"filter_header") + L" (*.h)", L"*.h");
    if (!PromptSaveFile(owner, filter, defaultName, L"h", path)) return;
    ShowResult(owner, PDBHeaderGenerator::GenerateClassHeader(*selectedClass, path, settings,
        g_numberMode, g_expandBaseClasses, &g_moduleInfo));
}

void ExportFullHeader(HWND owner, HeaderMode mode) {
    if (!EnsureLoaded(owner)) return;
    auto settings = ConfigManager::GetInstance().GetExportSettings();
    settings.idaCompatible = mode == HeaderMode::C;
    std::wstring path;
    const auto filter = MakeFilter(LANG_STR(L"filter_header") + L" (*.h)", L"*.h");
    if (!PromptSaveFile(owner, filter, mode == HeaderMode::Compilable ?
                        L"Layouts.h" : L"Types.h", L"h", path)) return;
    ShowResult(owner, mode == HeaderMode::Compilable ?
        LayoutHeader::Write(g_moduleInfo, path) :
        PDBHeaderGenerator::GenerateFullHeader(g_moduleInfo, path, settings,
            g_numberMode, g_expandBaseClasses));
}

void ExportAllHeaders(HWND owner, HeaderMode mode) {
    if (!EnsureLoaded(owner)) return;
    BROWSEINFOW browse{};
    browse.hwndOwner = owner;
    const auto title = LANG_STR(L"dlg_save_header");
    browse.lpszTitle = title.c_str();
    browse.ulFlags = BIF_RETURNONLYFSDIRS | BIF_NEWDIALOGSTYLE;
    LPITEMIDLIST item = SHBrowseForFolderW(&browse);
    if (!item) return;

    WCHAR path[MAX_PATH] = L"";
    if (SHGetPathFromIDListW(item, path)) {
        auto settings = ConfigManager::GetInstance().GetExportSettings();
        settings.idaCompatible = mode == HeaderMode::C;
        bool success = PDBHeaderGenerator::GenerateAllHeaders(g_moduleInfo, path, settings,
                g_numberMode, g_expandBaseClasses);
        ShowResult(owner, success, !success);
    }
    CoTaskMemFree(item);
}

void ExportEnumsHeader(HWND owner) {
    if (!EnsureLoaded(owner)) return;
    std::wstring path;
    std::wstring filter = MakeFilter(LANG_STR(L"filter_header") + L" (*.h)", L"*.h");
    if (!PromptSaveFile(owner, filter, L"Enums.h", L"h", path)) return;
    ShowResult(owner, PDBHeaderGenerator::GenerateEnumsHeader(g_moduleInfo, path,
        ConfigManager::GetInstance().GetExportSettings(), g_numberMode, g_expandBaseClasses));
}
