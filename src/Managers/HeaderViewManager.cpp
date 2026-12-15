#include "HeaderViewManager.h"
#include "HeaderRenderPlan.h"
#include "FontManager.h"
#include "TreeNodeHelper.h"
#include <set>

namespace {
std::wstring T(const wchar_t* key, const wchar_t* fallback) {
    return LanguageManager::GetInstance().GetString(key, fallback);
}
}

void ShowHeaderView(HTREEITEM hItem)
{
    if (!hRichEdit || !hItem || !g_pdbLoaded) return;
    
    g_headerViewTypeName.clear();
    std::wstring content;
    TVITEM tvi;
    tvi.hItem = hItem;
    tvi.mask = TVIF_PARAM;
    TreeView_GetItem(hTreeView, &tvi);
    DWORD param = (DWORD)tvi.lParam;
    std::vector<PDBHeaderGenerator::EmittedSpan> declarationSpans;

    if (param == 0)
    {
        std::wostringstream ss;
        ss << T(L"comment_module_information", L"// Module Information") + L"\r\n\r\n";
        ss << T(L"comment_pdb_file", L"// PDB File: ") << g_moduleInfo.pdbFileName << L"\r\n";
        if (!g_moduleInfo.name.empty())
        {
            ss << T(L"comment_module_name", L"// Module Name: ") << g_moduleInfo.name << L"\r\n";
        }
        ss << L"\r\n" + T(L"comment_statistics", L"// Statistics:") + L"\r\n";
        ss << T(L"tree_functions", L"Functions") + L": " << g_moduleInfo.functions.size() << L"\r\n";
        ss << T(L"tree_classes", L"Classes") + L": " << g_moduleInfo.classes.size() << L"\r\n";
        ss << T(L"tree_structs", L"Structs") + L": " << g_moduleInfo.structs.size() << L"\r\n";
        ss << T(L"tree_unions", L"Unions") + L": " << g_moduleInfo.unions.size() << L"\r\n";
        ss << T(L"tree_enums", L"Enum") + L": " << g_moduleInfo.enums.size() << L"\r\n";
        ss << T(L"tree_global_variables", L"Global Variables") + L": " << g_moduleInfo.globalVariables.size() << L"\r\n";
        content = ss.str();
    }
    else if (param == 1)
    {
        std::wostringstream ss;
        ss << T(L"comment_functions_list", L"// Functions List") + L"\r\n\r\n";
        ss << T(L"comment_total_functions", L"// Total Functions: ") << g_moduleInfo.functions.size() << L"\r\n\r\n";
        
        size_t staticCount = 0, virtualCount = 0, memberCount = 0;
        for (const auto& func : g_moduleInfo.functions)
        {
            if (func.isStatic) staticCount++;
            if (func.isVirtual) virtualCount++;
            if (func.isMemberFunction) memberCount++;
        }
        ss << T(L"comment_static_functions", L"// Static Functions: ") << staticCount << L"\r\n";
        ss << T(L"comment_virtual_functions", L"// Virtual Functions: ") << virtualCount << L"\r\n";
        ss << T(L"comment_member_functions", L"// Member Functions: ") << memberCount << L"\r\n";
        ss << T(L"comment_global_functions", L"// Global Functions: ") << (g_moduleInfo.functions.size() - memberCount) << L"\r\n";
        content = ss.str();
    }
    else if (param == 2)
    {
        std::wostringstream ss;
        ss << T(L"comment_classes_list", L"// Classes List") + L"\r\n\r\n";
        ss << T(L"comment_total_classes", L"// Total Classes: ") << g_moduleInfo.classes.size() << L"\r\n\r\n";
        
        size_t totalMembers = 0, totalVirtuals = 0;
        for (const auto& cls : g_moduleInfo.classes)
        {
            totalMembers += cls.MemberCount();
            totalVirtuals += cls.virtualFunctions.size();
        }
        ss << T(L"comment_total_members", L"// Total Members: ") << totalMembers << L"\r\n";
        ss << T(L"comment_total_virtual_functions", L"// Total Virtual Functions: ") << totalVirtuals << L"\r\n";
        content = ss.str();
    }
    else if (param == 3)
    {
        std::wostringstream ss;
        ss << T(L"comment_structs_list", L"// Structs List") + L"\r\n\r\n";
        ss << T(L"comment_total_structs", L"// Total Structs: ") << g_moduleInfo.structs.size() << L"\r\n\r\n";
        
        size_t totalMembers = 0;
        size_t totalSize = 0;
        for (const auto& str : g_moduleInfo.structs)
        {
            totalMembers += str.MemberCount();
            totalSize += str.size;
        }
        ss << T(L"comment_total_members", L"// Total Members: ") << totalMembers << L"\r\n";
        ss << T(L"comment_total_size", L"// Total Size: ") << totalSize << T(L"comment_bytes", L" bytes") + L"\r\n";
        content = ss.str();
    }
    else if (param == 4)
    {
        std::wostringstream ss;
        ss << T(L"comment_unions_list", L"// Unions List") + L"\r\n\r\n";
        ss << T(L"tree_unions", L"Unions") + L": " << g_moduleInfo.unions.size() << L"\r\n\r\n";
        
        size_t totalMembers = 0;
        size_t totalSize = 0;
        for (const auto& uni : g_moduleInfo.unions)
        {
            totalMembers += uni.MemberCount();
            totalSize += uni.size;
        }
        ss << T(L"comment_total_members", L"// Total Members: ") << totalMembers << L"\r\n";
        ss << T(L"comment_total_size", L"// Total Size: ") << totalSize << T(L"comment_bytes", L" bytes") + L"\r\n";
        content = ss.str();
    }
    else if (param == 5)
    {
        std::wostringstream ss;
        ss << T(L"comment_enums_list", L"// Enums List") + L"\r\n\r\n";
        ss << T(L"comment_total_enums", L"// Total Enums: ") << g_moduleInfo.enums.size() << L"\r\n\r\n";
        
        size_t totalValues = 0;
        for (const auto& enm : g_moduleInfo.enums)
        {
            totalValues += enm.values.size();
        }
        ss << T(L"comment_total_enum_values", L"// Total Enum Values: ") << totalValues << L"\r\n";
        content = ss.str();
    }
    else if (param == 6)
    {
        std::wostringstream ss;
        ss << T(L"comment_global_variables_list", L"// Global Variables List") + L"\r\n\r\n";
        ss << T(L"comment_total_global_variables", L"// Total Global Variables: ") << g_moduleInfo.globalVariables.size() << L"\r\n\r\n";
        
        size_t totalSize = 0;
        for (const auto& var : g_moduleInfo.globalVariables)
        {
            totalSize += var.size;
        }
        ss << T(L"comment_total_size", L"// Total Size: ") << totalSize << T(L"comment_bytes", L" bytes") + L"\r\n";
        content = ss.str();
    }
    else if (TreeNodeParamHelper::IsFunctionNode(param))
    {
        size_t idx = TreeNodeParamHelper::GetIndex(param);
        if (idx < g_moduleInfo.functions.size())
        {
            RecordView detail(g_moduleInfo.functions[idx]);
            const auto& func = detail.get();
            content = PDBHeaderGenerator::GenerateFunctionHeaderViewDocument(
                func, g_numberMode, declarationSpans);
        }
    }
    else if (TreeNodeParamHelper::IsClassNode(param) || TreeNodeParamHelper::IsStructNode(param) || TreeNodeParamHelper::IsUnionNode(param))
    {
        const ClassInfo* pClass = nullptr;
        
        if (TreeNodeParamHelper::IsClassNode(param))
        {
            size_t idx = TreeNodeParamHelper::GetIndex(param);
            if (idx < g_moduleInfo.classes.size())
            {
                pClass = &g_moduleInfo.classes[idx];
            }
        }
        else if (TreeNodeParamHelper::IsStructNode(param))
        {
            size_t idx = TreeNodeParamHelper::GetIndex(param);
            if (idx < g_moduleInfo.structs.size())
            {
                pClass = &g_moduleInfo.structs[idx];
            }
        }
        else if (TreeNodeParamHelper::IsUnionNode(param))
        {
            size_t idx = TreeNodeParamHelper::GetIndex(param);
            if (idx < g_moduleInfo.unions.size())
            {
                pClass = &g_moduleInfo.unions[idx];
            }
        }

        if (pClass) {
            g_headerViewTypeName = pClass->name;
            ExportSettings settings = ConfigManager::GetInstance().GetExportSettings();
            settings.flattenNamespaces = false;
            settings.idaCompatible = false;
            // The generator owns the full header-view document, including the
            // virtual-function table and additional-information block, so
            // every section shares one model-anchored span set.
            RecordView detail(*pClass);
            content = PDBHeaderGenerator::GenerateClassHeaderViewDocument(
                detail.get(), settings, g_numberMode, g_expandBaseClasses,
                &g_moduleInfo, declarationSpans);
        }
    }
    else if (TreeNodeParamHelper::IsEnumNode(param))
    {
        size_t idx = TreeNodeParamHelper::GetIndex(param);
        if (idx < g_moduleInfo.enums.size())
        {
            const auto& enm = g_moduleInfo.enums[idx];
            ExportSettings enumSettings = ConfigManager::GetInstance().GetExportSettings();
            enumSettings.flattenNamespaces = false;
            enumSettings.idaCompatible = false;
            content = PDBHeaderGenerator::GenerateEnumHeaderViewDocument(
                enm, enumSettings, g_numberMode, declarationSpans);
        }
    }
    else if (TreeNodeParamHelper::IsGlobalVarNode(param))
    {
        size_t idx = TreeNodeParamHelper::GetIndex(param);
        if (idx < g_moduleInfo.globalVariables.size())
        {
            const auto& var = g_moduleInfo.globalVariables[idx];
            content = PDBHeaderGenerator::GenerateGlobalVariableHeaderViewDocument(
                var, g_numberMode, declarationSpans);
        }
    }

    // Only touch the control when the text actually changed. Re-applying the
    // render plan on every refresh resets EM_EXSETSEL and wipes out the range
    // the user just drag-selected.
    const std::wstring currentText = ReadRichEditText(hRichEdit);
    if (currentText != content) {
        SetWindowTextW(hRichEdit, content.c_str());

        std::vector<std::wstring> knownTypeNames;
        std::vector<std::wstring> knownFunctionNames;
        if (TreeNodeParamHelper::IsClassNode(param) ||
            TreeNodeParamHelper::IsStructNode(param) ||
            TreeNodeParamHelper::IsUnionNode(param)) {
            // Rebuild the same record pointer used to render the text, then let
            // the render plan classify names from parsed data instead of
            // re-deriving them from the rendered characters.
            const ClassInfo* pClass = nullptr;
            if (TreeNodeParamHelper::IsClassNode(param)) {
                const size_t idx = TreeNodeParamHelper::GetIndex(param);
                if (idx < g_moduleInfo.classes.size()) pClass = &g_moduleInfo.classes[idx];
            } else if (TreeNodeParamHelper::IsStructNode(param)) {
                const size_t idx = TreeNodeParamHelper::GetIndex(param);
                if (idx < g_moduleInfo.structs.size()) pClass = &g_moduleInfo.structs[idx];
            } else {
                const size_t idx = TreeNodeParamHelper::GetIndex(param);
                if (idx < g_moduleInfo.unions.size()) pClass = &g_moduleInfo.unions[idx];
            }
            if (pClass) {
                CollectHeaderSyntaxHints(*pClass, &g_moduleInfo, knownTypeNames,
                                         knownFunctionNames);
            }
        } else if (TreeNodeParamHelper::IsEnumNode(param)) {
            const size_t idx = TreeNodeParamHelper::GetIndex(param);
            if (idx < g_moduleInfo.enums.size()) {
                CollectEnumSyntaxHints(g_moduleInfo.enums[idx], knownTypeNames,
                                       knownFunctionNames);
            }
        } else if (TreeNodeParamHelper::IsFunctionNode(param)) {
            const size_t idx = TreeNodeParamHelper::GetIndex(param);
            if (idx < g_moduleInfo.functions.size()) {
                CollectFunctionSyntaxHints(g_moduleInfo.functions[idx],
                                           knownTypeNames, knownFunctionNames);
            }
        } else if (TreeNodeParamHelper::IsGlobalVarNode(param)) {
            const size_t idx = TreeNodeParamHelper::GetIndex(param);
            if (idx < g_moduleInfo.globalVariables.size()) {
                CollectGlobalSyntaxHints(g_moduleInfo.globalVariables[idx],
                                         knownTypeNames, knownFunctionNames);
            }
        }
        // Keep model-derived spans for precise type/function ranges, then add
        // lexical spans for tokens the model does not emit explicitly: comments,
        // keywords, literals, and punctuation around member declarations. The
        // renderer resolves overlaps by priority, so comments and literals stay
        // intact even when a known name appears inside them.
        HeaderRenderPlan plan = BuildHeaderRenderPlan(
            content, knownTypeNames, knownFunctionNames);
        for (const auto& emitted : declarationSpans) {
            if (emitted.begin < emitted.end && emitted.end <= content.size()) {
                plan.spans.push_back({ emitted.begin, emitted.end, emitted.kind });
            }
        }
        ApplyHeaderRenderPlan(hRichEdit, plan);
    }
}

void SetRichEditRangeBold(HWND hRichEdit, LONG start, LONG end)
{
    CHARFORMAT2 cf;
    ZeroMemory(&cf, sizeof(cf));
    cf.cbSize = sizeof(cf);
    cf.dwMask = CFM_BOLD;
    cf.dwEffects = CFE_BOLD;

    SendMessageW(hRichEdit, EM_SETSEL, start, end);
    SendMessageW(hRichEdit, EM_SETCHARFORMAT, SCF_SELECTION, (LPARAM)&cf);
}

void ApplySyntaxHighlighting(HWND hRichEdit) {
    if (!hRichEdit) return;
    GETTEXTLENGTHEX gtle{};
    gtle.flags = GTL_NUMCHARS;
    gtle.codepage = 1200;
    LONG textLen = (LONG)SendMessageW(hRichEdit, EM_GETTEXTLENGTHEX, (WPARAM)&gtle, 0);
    if (textLen <= 0) return;

    std::vector<WCHAR> buffer(static_cast<size_t>(textLen) + 1);
    GETTEXTEX gt{};
    gt.cb = static_cast<DWORD>(buffer.size() * sizeof(WCHAR));
    gt.flags = GT_DEFAULT;
    gt.codepage = 1200;
    SendMessageW(hRichEdit, EM_GETTEXTEX, (WPARAM)&gt, (LPARAM)buffer.data());
    ApplySyntaxHighlighting(hRichEdit, std::wstring(buffer.data()));
}

void ApplySyntaxHighlighting(HWND hRichEdit, const std::wstring& sourceText)
{
    if (!hRichEdit) return;
    if (sourceText.empty())
    {
        SendMessageW(hRichEdit, WM_SETREDRAW, FALSE, 0);
        CHARFORMAT2 cf{};
        cf.cbSize = sizeof(cf);
        cf.dwMask = CFM_COLOR | CFM_BOLD;
        cf.crTextColor = RGB(0, 0, 0);
        cf.dwEffects = 0;
        SendMessageW(hRichEdit, EM_SETCHARFORMAT, SCF_ALL, reinterpret_cast<LPARAM>(&cf));
        SendMessageW(hRichEdit, WM_SETREDRAW, TRUE, 0);
        InvalidateRect(hRichEdit, nullptr, TRUE);
        return;
    }
    ApplyHeaderRenderPlan(hRichEdit, BuildHeaderRenderPlan(sourceText));
}
